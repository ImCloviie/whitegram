// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_api.h"

#include "lang/lang_instance.h"
#include "main/main_session.h"
#include "white/features/mini_games/mini_games_prefs.h"
#include "white/features/whitegram_backend/whitegram_backend.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>

namespace WhiteFeatures::MiniGames {
namespace {

constexpr auto kRequestTimeout = 15 * 1000;
// The server holds a poll for 25 seconds.
constexpr auto kPollTimeout = 40 * 1000;
constexpr auto kRetryMin = crl::time(2000);
constexpr auto kRetryMax = crl::time(15000);

[[nodiscard]] QNetworkAccessManager &Manager() {
	static auto result = QNetworkAccessManager();
	return result;
}

[[nodiscard]] uint64 ParseId(const QJsonValue &value) {
	return value.toString().toULongLong();
}

[[nodiscard]] Room ParseRoom(const QJsonObject &data) {
	auto result = Room();
	result.id = data.value(u"id"_q).toString();
	result.game = data.value(u"game"_q).toString();
	result.params = data.value(u"params"_q).toObject();
	result.host = ParseId(data.value(u"host"_q));
	result.guest = ParseId(data.value(u"guest"_q));
	result.peer = ParseId(data.value(u"peer"_q));
	result.status = data.value(u"status"_q).toString();
	const auto outcome = data.value(u"result"_q).toObject();
	result.winner = outcome.value(u"winner"_q).toString();
	result.reason = outcome.value(u"reason"_q).toString();
	result.version = data.value(u"version"_q).toInt();
	result.you = data.value(u"you"_q).toString();
	result.state = data.value(u"state"_q).toObject();
	result.serverNow = qint64(data.value(u"now"_q).toDouble());
	result.received = crl::now();
	return result;
}

[[nodiscard]] Error ParseError(
		not_null<QNetworkReply*> reply,
		const QJsonObject &data) {
	const auto status = reply->attribute(
		QNetworkRequest::HttpStatusCodeAttribute).toInt();
	if (status >= 200 && status < 300) {
		return {};
	} else if (status == 401) {
		return { u"auth"_q, data.value(u"error"_q).toString() };
	} else if (!status || !data.contains(u"error"_q)) {
		return { u"network"_q, reply->errorString() };
	}
	const auto code = data.value(u"code"_q).toString();
	return {
		code.isEmpty() ? u"server"_q : code,
		data.value(u"error"_q).toString(),
	};
}

struct Prepared {
	QNetworkRequest request;
	bool ready = false;
};

[[nodiscard]] Prepared Prepare(
		not_null<Main::Session*> session,
		const QString &path,
		int timeout) {
	const auto url = Whitegram::Backend::BaseUrl()
		+ u"/api/v1/games"_q
		+ path;
	auto result = Prepared{ QNetworkRequest(QUrl(url)) };
	result.request.setTransferTimeout(timeout);
	result.request.setHeader(
		QNetworkRequest::ContentTypeHeader,
		u"application/json"_q);
	Whitegram::Backend::ApplyTlsPinning(result.request);
	Whitegram::Backend::ApplyOwnerToken(
		result.request,
		session->userId().bare);
	result.ready = result.request.hasRawHeader("Authorization");
	if (!result.ready) {
		Whitegram::Backend::EnsureOwnerToken(session);
	}
	return result;
}

void Send(
		not_null<Main::Session*> session,
		const QString &path,
		std::optional<QJsonObject> body,
		Fn<void(QJsonObject data, Error error)> done) {
	const auto prepared = Prepare(session, path, kRequestTimeout);
	if (!prepared.ready) {
		done({}, { u"auth"_q, QString() });
		return;
	}
	const auto reply = body
		? Manager().post(
			prepared.request,
			QJsonDocument(*body).toJson(QJsonDocument::Compact))
		: Manager().get(prepared.request);
	QObject::connect(
		reply,
		&QNetworkReply::finished,
		reply,
		[=] {
			reply->deleteLater();
			const auto data = QJsonDocument::fromJson(
				reply->readAll()
			).object();
			done(data, ParseError(reply, data));
		});
}

[[nodiscard]] auto RoomHandler(Done done) {
	return [=](QJsonObject data, Error error) {
		done(error ? Room() : ParseRoom(data), error);
	};
}

} // namespace

QString Tr(const char *ru, const char *en) {
	const auto &lang = Lang::GetInstance();
	const auto russian = lang.id().startsWith(u"ru"_q)
		|| lang.baseId().startsWith(u"ru"_q);
	return QString::fromUtf8(russian ? ru : en);
}

void CreateRoom(
		not_null<Main::Session*> session,
		const QString &game,
		uint64 peer,
		const QJsonObject &params,
		Done done) {
	const auto invited = peer
		? QJsonValue(QString::number(peer))
		: QJsonValue();
	const auto body = QJsonObject{
		{ u"game"_q, game },
		{ u"peer"_q, invited },
		{ u"params"_q, params },
	};
	Send(session, u"/rooms"_q, body, RoomHandler(std::move(done)));
}

void FetchRoom(
		not_null<Main::Session*> session,
		const QString &id,
		Done done) {
	Send(
		session,
		u"/rooms/"_q + id,
		std::nullopt,
		RoomHandler(std::move(done)));
}

void ChangeRoom(
		not_null<Main::Session*> session,
		const QString &id,
		const QString &action,
		Done done) {
	Send(
		session,
		u"/rooms/"_q + id + '/' + action,
		QJsonObject(),
		RoomHandler(std::move(done)));
}

void Act(
		not_null<Main::Session*> session,
		const QString &id,
		const QJsonObject &action,
		Done done) {
	Send(
		session,
		u"/rooms/"_q + id + u"/act"_q,
		action,
		RoomHandler(std::move(done)));
}

void FetchMyRooms(
		not_null<Main::Session*> session,
		Fn<void(std::vector<Room> rooms, Error error)> done) {
	const auto handler = [=](QJsonObject data, Error error) {
		auto rooms = std::vector<Room>();
		for (const auto &value : data.value(u"rooms"_q).toArray()) {
			rooms.push_back(ParseRoom(value.toObject()));
		}
		done(std::move(rooms), error);
	};
	Send(session, u"/rooms"_q, std::nullopt, handler);
}

void FetchLeaders(
		not_null<Main::Session*> session,
		const QString &board,
		int limit,
		Fn<void(Leaders leaders, Error error)> done) {
	const auto path = u"/leaderboard?board=%1&limit=%2"_q.arg(board).arg(
		limit);
	const auto handler = [=](QJsonObject data, Error error) {
		done(error ? Leaders() : ParseLeaders(data), error);
	};
	Send(session, path, std::nullopt, handler);
}

void SendLeaderProfile(
		not_null<Main::Session*> session,
		bool visible,
		const QString &name,
		Fn<void(Error error)> done) {
	const auto body = QJsonObject{
		{ u"visible"_q, visible },
		{ u"name"_q, visible ? name : QString() },
	};
	const auto handler = [=](QJsonObject data, Error error) {
		if (done) {
			done(error);
		}
	};
	Send(session, u"/leaderboard/me"_q, body, handler);
}

void SubmitMinesTime(
		not_null<Main::Session*> session,
		const QString &level,
		int seconds) {
	const auto body = QJsonObject{
		{ u"level"_q, level },
		{ u"seconds"_q, seconds },
	};
	// A lost record is sent again when the table is opened.
	const auto handler = [](QJsonObject data, Error error) {
	};
	Send(session, u"/leaderboard/mines"_q, body, handler);
}

QString ErrorText(const Error &error) {
	if (error.code == u"network"_q) {
		return Tr(
			"Сервер игр недоступен. Проверьте соединение.",
			"The game server is unavailable. "
			"Check the connection.");
	} else if (error.code == u"auth"_q) {
		return Tr(
			"Whitegram ещё не подтвердил аккаунт. "
			"Попробуйте чуть позже.",
			"Whitegram has not confirmed the account yet. "
			"Try again soon.");
	} else if (error.code == u"not_found"_q) {
		return Tr(
			"Игра не найдена или истекла.",
			"The game is gone.");
	} else if (error.code == u"forbidden"_q) {
		return Tr(
			"Это приглашение для другого человека.",
			"This invitation is for someone else.");
	} else if (error.code == u"limit"_q) {
		return Tr(
			"Слишком много игр или действий. Подождите немного.",
			"Too many games or actions. Wait a little.");
	} else if (error.code == u"not_your_turn"_q) {
		return Tr("Сейчас не ваш ход.", "It is not your turn.");
	} else if (error.code == u"illegal"_q) {
		return Tr("Так ходить нельзя.", "This move is not allowed.");
	} else if (error.code == u"not_active"_q
		|| error.code == u"finished"_q) {
		return Tr("Игра уже не идёт.", "The game is not running.");
	}
	return error.text.isEmpty()
		? Tr(
			"Не получилось. Попробуйте ещё раз.",
			"It failed. Try again.")
		: error.text;
}

Poller::Poller(not_null<Main::Session*> session, const QString &id)
: _session(session)
, _id(id)
, _retry([=] { request(); }) {
	request();
}

Poller::~Poller() {
	_stopped = true;
	if (const auto reply = _reply.data()) {
		reply->abort();
	}
}

rpl::producer<Room> Poller::updates() const {
	return _updates.events();
}

rpl::producer<bool> Poller::offlineValue() const {
	return _offline.value();
}

void Poller::apply(const Room &room) {
	if (room.valid() && room.version > _version) {
		_version = room.version;
		_updates.fire_copy(room);
	}
}

void Poller::request() {
	const auto session = _session.get();
	if (!session || _stopped || _reply) {
		return;
	}
	const auto path = u"/rooms/"_q
		+ _id
		+ u"/state"_q
		+ PollQuery(_version);
	const auto prepared = Prepare(session, path, kPollTimeout);
	if (!prepared.ready) {
		_retry.callOnce(kRetryMin);
		return;
	}
	const auto reply = Manager().get(prepared.request);
	_reply = reply;
	const auto weak = base::make_weak(this);
	QObject::connect(
		reply,
		&QNetworkReply::finished,
		reply,
		[=] {
			reply->deleteLater();
			if (const auto strong = weak.get()) {
				strong->finished(reply);
			}
		});
}

void Poller::finished(QNetworkReply *reply) {
	_reply = nullptr;
	if (_stopped) {
		return;
	}
	const auto data = QJsonDocument::fromJson(reply->readAll()).object();
	const auto error = ParseError(reply, data);
	const auto gone = (FateOfError(error.code) == Fate::Gone);
	if (error && !gone) {
		// A busy or failing server is asked again: the room may live.
		const auto network = (error.code == u"network"_q)
			|| (error.code == u"auth"_q);
		_offline = network;
		const auto wait = kRetryMin << std::min(_failures++, 3);
		_retry.callOnce(std::min(wait, kRetryMax));
		return;
	}
	_failures = 0;
	_offline = false;
	if (gone) {
		// The room is gone: the last snapshot stays, the poll ends.
		_stopped = true;
		auto gone = Room();
		gone.id = _id;
		gone.status = u"expired"_q;
		gone.version = _version + 1;
		_updates.fire(std::move(gone));
		return;
	}
	const auto room = ParseRoom(data);
	apply(room);
	if (room.over()) {
		_stopped = true;
	} else {
		request();
	}
}

} // namespace WhiteFeatures::MiniGames
