// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_state.h"

#include "data/data_session.h"
#include "data/data_user.h"
#include "main/main_session.h"
#include "settings.h"
#include "white/features/mini_games/chess_notation.h"
#include "window/window_session_controller.h"

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QRandomGenerator>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>

namespace WhiteFeatures::MiniGames {
namespace {

constexpr auto kInviteLink = "https://t.me/whitegrambeta?mg=";
constexpr auto kRefreshEvery = crl::time(8000);
// A card that was not painted for this long stops asking the server.
constexpr auto kTouchedFor = crl::time(20000);
constexpr auto kRefreshAtOnce = 8;
constexpr auto kSavedGames = 50;
constexpr auto kLocalPrefix = "local:";
constexpr auto kPracticeId = "local:self";
// Qt keeps six connections to a host: the game needs most of them.
constexpr auto kLiveLimit = 2;

// A long poll of an own invitation: its acceptance is seen at once.
struct Live {
	Live(not_null<Main::Session*> session, const QString &id)
	: poller(session, id) {
	}

	Poller poller;
	rpl::lifetime lifetime;
};

struct Watched {
	Room room;
	std::shared_ptr<Live> live;
	base::weak_ptr<Main::Session> session;
	crl::time touched = 0;
	bool known = false;
	bool requested = false;
};

struct Summaries {
	base::flat_map<QString, Watched> list;
	rpl::event_stream<QString> updates;
	base::Timer timer;
};

[[nodiscard]] Summaries &All() {
	static auto result = Summaries();
	return result;
}

[[nodiscard]] QString PrefsPath() {
	return cWorkingDir() + u"tdata/mini_games.json"_q;
}

[[nodiscard]] QString SavedGamesPath() {
	return cWorkingDir() + u"tdata/mini_games_chess.json"_q;
}

[[nodiscard]] Prefs ReadPrefs() {
	auto file = QFile(PrefsPath());
	return file.open(QIODevice::ReadOnly)
		? PrefsFromJson(file.readAll())
		: Prefs();
}

// The host is told when the game is not on the screen.
void ToastAccepted(not_null<Main::Session*> session, const Room &room) {
	const auto window = session->tryResolveWindow();
	if (!window || room.host != session->userId().bare || !room.guest) {
		return;
	}
	const auto guest = session->data().user(UserId(room.guest));
	const auto text = Tr(
		"%1 принял приглашение: игра началась.",
		"%1 accepted the invitation: the game is on.");
	window->showToast(text.arg(guest->shortName()));
}

void Refresh(const QString &id) {
	auto &all = All();
	const auto i = all.list.find(id);
	if (i == end(all.list) || i->second.requested) {
		return;
	}
	const auto session = i->second.session.get();
	if (!session) {
		return;
	}
	i->second.requested = true;
	FetchRoom(
		session,
		id,
		[=](Room room, Error error) {
			auto &list = All().list;
			const auto j = list.find(id);
			if (j == end(list)) {
				return;
			}
			j->second.requested = false;
			if (error.code == u"not_found"_q) {
				j->second.known = true;
				j->second.room.id = id;
				j->second.room.status = u"expired"_q;
			} else if (!error) {
				ApplySummary(room);
				return;
			} else {
				return;
			}
			All().updates.fire_copy(id);
		});
}

void RefreshLive() {
	const auto now = crl::now();
	auto left = kRefreshAtOnce;
	auto ids = std::vector<QString>();
	for (const auto &[id, watched] : All().list) {
		const auto live = !watched.known || !watched.room.over();
		if (live && (now - watched.touched < kTouchedFor)) {
			ids.push_back(id);
			if (!--left) {
				break;
			}
		}
	}
	for (const auto &id : ids) {
		Refresh(id);
	}
}

[[nodiscard]] QString ReasonText(const QString &reason) {
	if (reason == u"checkmate"_q) {
		return Tr("мат", "checkmate");
	} else if (reason == u"stalemate"_q) {
		return Tr("пат", "stalemate");
	} else if (reason == u"repetition"_q) {
		return Tr("повторение позиции", "repetition");
	} else if (reason == u"fifty"_q) {
		return Tr("правило 50 ходов", "fifty-move rule");
	} else if (reason == u"material"_q) {
		return Tr("мало фигур", "not enough pieces");
	} else if (reason == u"resign"_q) {
		return Tr("сдача", "resignation");
	} else if (reason == u"timeout"_q) {
		return Tr("время вышло", "time is out");
	} else if (reason == u"draw"_q) {
		return Tr("по согласию", "by agreement");
	}
	return QString();
}

[[nodiscard]] QString ResultText(const Room &room, const QString &role) {
	if (room.reason == u"abandoned"_q) {
		return Tr("Игра прервана", "The game was abandoned");
	}
	const auto coop = (room.game == u"mines"_q)
		&& (room.params.value(u"mode"_q).toString() == u"coop"_q);
	auto result = QString();
	if (coop) {
		result = (room.reason == u"cleared"_q)
			? Tr("Поле расчищено вместе", "Cleared together")
			: Tr("Подорвались", "Blown up");
		return result;
	} else if (room.winner.isEmpty()) {
		result = Tr("Ничья", "Draw");
	} else if (role.isEmpty()) {
		result = Tr("Игра окончена", "The game is over");
	} else {
		result = (room.winner == role)
			? Tr("Вы выиграли", "You won")
			: Tr("Вы проиграли", "You lost");
	}
	const auto reason = ReasonText(room.reason);
	return reason.isEmpty() ? result : (result + u" · "_q + reason);
}

} // namespace

Prefs &PrefsRef() {
	static auto result = ReadPrefs();
	return result;
}

void SavePrefs() {
	auto file = QSaveFile(PrefsPath());
	if (file.open(QIODevice::WriteOnly)) {
		file.write(PrefsToJson(PrefsRef()));
		file.commit();
	}
}

bool LocalRoom(const Room &room) {
	return room.id.startsWith(QString::fromLatin1(kLocalPrefix));
}

bool PracticeRoom(const Room &room) {
	return room.id == QString::fromLatin1(kPracticeId);
}

// The state of the practice board as the server would describe it.
void SetPracticeMoves(const QJsonArray &moves) {
	auto uci = std::vector<std::string>();
	for (const auto &value : moves) {
		uci.push_back(value.toString().toStdString());
	}
	const auto record = Chess::Replay(uci);
	const auto &last = record.positions.back();
	auto played = QJsonArray();
	for (const auto &move : record.moves) {
		played.push_back(QString::fromStdString(Chess::ToUci(move)));
	}
	const auto white = (last.turn() == Chess::Color::White);
	const auto over = last.legalMoves().empty();
	const auto mate = over && last.inCheck();
	const auto newest = played.isEmpty()
		? QString()
		: played.last().toString();
	auto &game = Game();
	auto &room = game.room;
	room.state = QJsonObject{
		{ u"fen"_q, QString::fromStdString(last.fen()) },
		{ u"moves"_q, played },
		{ u"white"_q, u"host"_q },
		{ u"turn"_q, white ? u"w"_q : u"b"_q },
		{ u"last"_q, newest },
		{ u"check"_q, last.inCheck() },
	};
	room.status = over ? u"finished"_q : u"active"_q;
	room.winner = !mate ? QString() : white ? u"guest"_q : u"host"_q;
	room.reason = mate
		? u"checkmate"_q
		: over
		? u"stalemate"_q
		: QString();
	room.received = crl::now();
	++room.version;
	game.changes.fire({});
}

void StartPractice(not_null<Main::Session*> session) {
	auto &game = Game();
	game.pollerLifetime.destroy();
	game.poller = nullptr;
	game.offline = false;
	game.screen = Screen::Online;
	game.session = session;
	game.room = Room();
	game.room.id = QString::fromLatin1(kPracticeId);
	game.room.game = u"chess"_q;
	game.room.host = session->userId().bare;
	SetPracticeMoves({});
}

void PracticeMove(const QString &uci) {
	auto moves = Game().room.state.value(u"moves"_q).toArray();
	moves.push_back(uci);
	SetPracticeMoves(moves);
}

void PracticeUndo() {
	auto moves = Game().room.state.value(u"moves"_q).toArray();
	if (!moves.isEmpty()) {
		moves.removeLast();
		SetPracticeMoves(moves);
	}
}

std::vector<Room> SavedChessGames() {
	auto file = QFile(SavedGamesPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}
	auto result = std::vector<Room>();
	const auto list = QJsonDocument::fromJson(file.readAll()).array();
	for (const auto &value : list) {
		const auto data = value.toObject();
		auto room = Room();
		room.id = data.value(u"id"_q).toString();
		room.game = u"chess"_q;
		room.status = u"finished"_q;
		room.host = data.value(u"host"_q).toString().toULongLong();
		room.guest = data.value(u"guest"_q).toString().toULongLong();
		room.winner = data.value(u"winner"_q).toString();
		room.reason = data.value(u"reason"_q).toString();
		room.params = data.value(u"params"_q).toObject();
		room.state = data.value(u"state"_q).toObject();
		room.serverNow = qint64(data.value(u"date"_q).toDouble());
		room.received = crl::now();
		const auto kept = LocalRoom(room) && !PracticeRoom(room);
		if (kept && !room.state.isEmpty()) {
			result.push_back(std::move(room));
		}
	}
	return result;
}

void SaveChessGame(const Room &room) {
	const auto id = QString::fromLatin1(kLocalPrefix) + room.id;
	const auto finished = (room.status == u"finished"_q)
		&& (room.game == u"chess"_q)
		&& !room.state.value(u"moves"_q).toArray().isEmpty();
	if (!finished || LocalRoom(room)) {
		return;
	}
	auto list = QJsonArray();
	auto file = QFile(SavedGamesPath());
	if (file.open(QIODevice::ReadOnly)) {
		list = QJsonDocument::fromJson(file.readAll()).array();
		file.close();
	}
	for (const auto &value : list) {
		if (value.toObject().value(u"id"_q).toString() == id) {
			return;
		}
	}
	auto state = room.state;
	state.remove(u"clock"_q);
	list.prepend(QJsonObject{
		{ u"id"_q, id },
		{ u"host"_q, QString::number(room.host) },
		{ u"guest"_q, QString::number(room.guest) },
		{ u"winner"_q, room.winner },
		{ u"reason"_q, room.reason },
		{ u"params"_q, room.params },
		{ u"state"_q, state },
		{ u"date"_q, double(QDateTime::currentMSecsSinceEpoch()) },
	});
	while (list.size() > kSavedGames) {
		list.removeLast();
	}
	auto save = QSaveFile(SavedGamesPath());
	if (save.open(QIODevice::WriteOnly)) {
		const auto document = QJsonDocument(list);
		save.write(document.toJson(QJsonDocument::Compact));
		save.commit();
	}
}

Mines::Level LevelByName(const QString &name) {
	return (name == u"hard"_q)
		? Mines::kHard
		: (name == u"medium"_q)
		? Mines::kMedium
		: Mines::kEasy;
}

QString GameName(const QString &game) {
	return (game == u"chess"_q)
		? Tr("Шахматы", "Chess")
		: Tr("Сапёр", "Minesweeper");
}

QString ParamsText(const QString &game, const QJsonObject &params) {
	if (game == u"chess"_q) {
		const auto clock = params.value(u"clock"_q).toObject();
		if (clock.isEmpty()) {
			return Tr("без часов", "no clock");
		}
		return u"%1+%2"_q.arg(
			clock.value(u"base"_q).toInt() / 60
		).arg(clock.value(u"inc"_q).toInt());
	}
	const auto mode = params.value(u"mode"_q).toString();
	const auto level = params.value(u"level"_q).toString();
	const auto modeText = (mode == u"race"_q)
		? Tr("гонка", "race")
		: (mode == u"coop"_q)
		? Tr("вместе", "together")
		: Tr("дуэль", "duel");
	const auto levelText = (level == u"hard"_q)
		? Tr("сложный", "hard")
		: (level == u"medium"_q)
		? Tr("средний", "medium")
		: Tr("лёгкий", "easy");
	return modeText + u", "_q + levelText;
}

QString InviteText(const Room &room) {
	const auto title = Tr(
		"\xF0\x9F\x8E\xAE Приглашение в игру «%1» (%2) в Whitegram",
		"\xF0\x9F\x8E\xAE Invitation to play %1 (%2) in Whitegram");
	const auto text = title.arg(
		GameName(room.game),
		ParamsText(room.game, room.params));
	return text + u"\n"_q + QString::fromLatin1(kInviteLink) + room.id;
}

QString InviteRoomId(const QString &text) {
	static const auto expression = QRegularExpression(
		u"t\\.me/whitegrambeta\\?mg=([A-Za-z0-9_-]{22})"_q
		+ u"(?![A-Za-z0-9_-])"_q);
	const auto match = expression.match(text);
	return match.hasMatch() ? match.captured(1) : QString();
}

QString RoleOf(const Room &room, uint64 userId) {
	return !userId
		? QString()
		: (room.host == userId)
		? u"host"_q
		: (room.guest == userId)
		? u"guest"_q
		: QString();
}

QString StatusText(const Room &room, uint64 userId) {
	const auto role = RoleOf(room, userId);
	if (room.waiting()) {
		return (role == u"host"_q)
			? Tr(
				"Ждём ответа соперника",
				"Waiting for the opponent")
			: (!room.peer || room.peer == userId)
			? Tr("Ждёт вашего ответа", "Waiting for your answer")
			: Tr("Приглашение для другого", "For someone else");
	} else if (room.active()) {
		return Tr("Игра идёт", "The game is on");
	} else if (room.status == u"declined"_q) {
		return Tr("Приглашение отклонено", "Declined");
	} else if (room.status == u"cancelled"_q) {
		return Tr("Приглашение отменено", "Cancelled");
	} else if (room.status == u"finished"_q) {
		return ResultText(room, role);
	}
	return Tr("Приглашение истекло", "The invitation has expired");
}

const Room *Summary(const QString &id) {
	auto &all = All();
	const auto i = all.list.find(id);
	if (i == end(all.list)) {
		return nullptr;
	}
	i->second.touched = crl::now();
	return i->second.known ? &i->second.room : nullptr;
}

void WatchSummary(not_null<Main::Session*> session, const QString &id) {
	auto &all = All();
	auto &watched = all.list[id];
	watched.session = session;
	watched.touched = crl::now();
	if (!watched.known) {
		Refresh(id);
	}
	if (!all.timer.isActive()) {
		all.timer.setCallback(RefreshLive);
		all.timer.callEach(kRefreshEvery);
	}
}

void ApplySummary(const Room &room) {
	auto &all = All();
	const auto i = all.list.find(room.id);
	if (i == end(all.list) || room.game.isEmpty()) {
		return;
	}
	const auto accepted = i->second.known
		&& i->second.room.waiting()
		&& room.active();
	const auto session = i->second.session.get();
	const auto shown = Game().poller && (Game().room.id == room.id);
	if (accepted && session && !shown) {
		ToastAccepted(session, room);
	}
	const auto mine = session
		&& room.waiting()
		&& (room.host == session->userId().bare);
	auto &live = i->second.live;
	const auto busy = ranges::count_if(all.list, [](const auto &pair) {
		return pair.second.live != nullptr;
	});
	if (mine && !shown && !live && busy < kLiveLimit) {
		const auto id = room.id;
		live = std::make_shared<Live>(session, id);
		live->poller.updates(
		) | rpl::on_next([=](const Room &now) {
			if (now.game.isEmpty()) {
				// The invitation is gone: the card asks why.
				Refresh(id);
			} else {
				ApplySummary(now);
			}
		}, live->lifetime);
	} else if (live && (!mine || shown)) {
		// The poller may be the one that brought this answer.
		crl::on_main([old = std::move(live)] {});
		live = nullptr;
	}
	i->second.known = true;
	i->second.room = room;
	i->second.room.you = QString();
	i->second.room.state = QJsonObject();
	all.updates.fire_copy(room.id);
}

rpl::producer<QString> SummaryUpdates() {
	return All().updates.events();
}

Current &Game() {
	static auto result = Current();
	return result;
}

void ShowLobby() {
	auto &game = Game();
	game.screen = Screen::Lobby;
	game.changes.fire({});
}

void ShowSetup(const QString &what) {
	auto &game = Game();
	game.screen = Screen::Setup;
	game.setup = what;
	game.changes.fire({});
}

void StartSolo(const QString &level) {
	auto &game = Game();
	game.solo = std::make_unique<Mines::Board>(
		LevelByName(level),
		QRandomGenerator::global()->generate());
	game.soloLevel = level;
	game.soloStarted = 0;
	game.soloFinished = -1;
	game.soloRecord = false;
	game.screen = Screen::SoloMines;
	auto &prefs = PrefsRef();
	if (prefs.minesLevel != level) {
		prefs.minesLevel = level;
		SavePrefs();
	}
	game.changes.fire({});
}

void ShowLeaders() {
	auto &game = Game();
	game.screen = Screen::Leaders;
	game.changes.fire({});
}

void SyncLeaderProfile(
		not_null<Main::Session*> session,
		Fn<void()> done) {
	// What the server knows from this launch, by account.
	struct Told {
		bool visible = false;
		QString name;
	};
	static auto AllTold = std::map<uint64, Told>();
	const auto self = session->userId().bare;
	const auto visible = PrefsRef().leaderboard;
	const auto name = session->user()->name();
	const auto i = AllTold.find(self);
	const auto known = (i != end(AllTold));
	if (known && i->second.visible == visible && i->second.name == name) {
		if (done) {
			done();
		}
		return;
	}
	// A changed name alone does not send the records again.
	const auto records = visible && (!known || !i->second.visible);
	const auto weak = base::make_weak(session);
	const auto sent = [=](Error error) {
		const auto strong = weak.get();
		if (strong && !error) {
			AllTold[self] = Told{ visible, name };
		}
		if (strong && !error && records) {
			const auto &best = PrefsRef().best;
			for (auto i = best.begin(); i != best.end(); ++i) {
				const auto seconds = i.value().toInt();
				SubmitMinesTime(strong, i.key(), seconds);
			}
		}
		if (done) {
			done();
		}
	};
	SendLeaderProfile(session, visible, name, sent);
}

void SetLeaderVisible(
		not_null<Main::Session*> session,
		bool visible,
		Fn<void()> done) {
	auto &prefs = PrefsRef();
	if (prefs.leaderboard != visible) {
		prefs.leaderboard = visible;
		SavePrefs();
	}
	SyncLeaderProfile(session, std::move(done));
}

void ShowLook() {
	auto &game = Game();
	if (game.screen != Screen::Look) {
		game.back = game.screen;
		game.screen = Screen::Look;
		game.changes.fire({});
	}
}

void LeaveLook() {
	auto &game = Game();
	game.screen = game.back;
	game.back = Screen::Lobby;
	game.changes.fire({});
}

void LookChanged() {
	SavePrefs();
	Game().changes.fire({});
}

void CloseRoom(const QString &id, const QString &notice) {
	auto &game = Game();
	if (game.room.id != id) {
		return;
	}
	game.pollerLifetime.destroy();
	game.poller = nullptr;
	game.room = Room();
	game.offline = false;
	game.notice = notice;
	if (game.screen == Screen::Online) {
		game.screen = Screen::Lobby;
	} else if (game.back == Screen::Online) {
		game.back = Screen::Lobby;
	}
	game.changes.fire({});
}

void ApplyRoom(const Room &room) {
	auto &game = Game();
	if (room.id != game.room.id || room.version < game.room.version) {
		return;
	}
	const auto known = !room.game.isEmpty();
	if (!DeadRoom(room.status, known)) {
		game.room = room;
		ApplySummary(game.room);
		game.changes.fire({});
		return;
	}
	const auto lost = !known && game.room.active();
	game.room.status = room.status;
	game.room.version = room.version;
	ApplySummary(game.room);
	const auto session = game.session.get();
	const auto self = session ? session->userId().bare : 0;
	const auto notice = lost
		? Tr(
			"Игра прервана: сервер её больше не хранит.",
			"The game is lost: the server keeps it no more.")
		: StatusText(game.room, self);
	// The poller that brought the news is still on the stack.
	crl::on_main([id = room.id, notice] { CloseRoom(id, notice); });
}

bool RoomFailed(const QString &id, const Error &error) {
	const auto fate = FateOfError(error.code);
	auto &game = Game();
	if (fate == Fate::Keep || id != game.room.id) {
		return false;
	} else if (fate == Fate::Gone) {
		auto gone = Room();
		gone.id = id;
		gone.status = u"expired"_q;
		gone.version = game.room.version;
		ApplyRoom(gone);
		return true;
	}
	const auto session = game.session.get();
	if (!session) {
		return false;
	}
	// A summary has no position: only a closed room is taken from it.
	const auto done = [=](Room room, Error error) {
		if (FateOfError(error.code) == Fate::Gone) {
			RoomFailed(id, error);
		} else if (!error && DeadRoom(room.status, true)) {
			ApplyRoom(room);
		}
	};
	FetchRoom(session, id, done);
	return true;
}

void ResumeRoom() {
	auto &game = Game();
	const auto session = game.session.get();
	const auto local = LocalRoom(game.room);
	if (!session || !game.room.valid() || game.room.over() || local) {
		return;
	} else if (game.poller) {
		return;
	}
	game.pollerLifetime.destroy();
	game.offline = false;
	game.poller = std::make_unique<Poller>(session, game.room.id);
	game.poller->updates(
	) | rpl::on_next(ApplyRoom, game.pollerLifetime);
	game.poller->offlineValue(
	) | rpl::on_next([](bool offline) {
		Game().offline = offline;
		Game().changes.fire({});
	}, game.pollerLifetime);
}

void OpenRoom(not_null<Main::Session*> session, const Room &room) {
	auto &game = Game();
	game.screen = Screen::Online;
	game.session = session;
	if (game.room.id != room.id) {
		game.pollerLifetime.destroy();
		game.poller = nullptr;
		game.room = room;
	}
	ResumeRoom();
	ApplySummary(game.room);
	game.changes.fire({});
}

} // namespace WhiteFeatures::MiniGames
