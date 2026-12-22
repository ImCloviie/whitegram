// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "base/timer.h"
#include "base/weak_ptr.h"
#include "white/features/mini_games/mini_games_prefs.h"

#include <QtCore/QJsonObject>
#include <QtCore/QPointer>

class QNetworkReply;

namespace Main {
class Session;
} // namespace Main

namespace WhiteFeatures::MiniGames {

// Russian or English text, by the language of the client.
[[nodiscard]] QString Tr(const char *ru, const char *en);

// A game room as the backend describes it (backend/src/routes/games.js).
struct Room {
	QString id;
	QString game; // "chess" or "mines"
	QJsonObject params;
	uint64 host = 0;
	uint64 guest = 0;
	// The invited account, zero for an open room of a group.
	uint64 peer = 0;
	QString status;
	// "host", "guest" or empty: a draw, a shared result or no result yet.
	QString winner;
	QString reason;
	int version = 0;
	// "host" or "guest" in a snapshot, empty in a summary.
	QString you;
	QJsonObject state;
	qint64 serverNow = 0;
	crl::time received = 0;

	[[nodiscard]] bool valid() const {
		return !id.isEmpty();
	}
	[[nodiscard]] bool waiting() const {
		return status == u"waiting"_q;
	}
	[[nodiscard]] bool active() const {
		return status == u"active"_q;
	}
	[[nodiscard]] bool over() const {
		return valid() && !waiting() && !active();
	}
	// The server clock now, from the clock of the last answer.
	[[nodiscard]] qint64 serverTime() const {
		return serverNow + (crl::now() - received);
	}
};

struct Error {
	// A code of the backend, "network" or "auth".
	QString code;
	QString text;

	explicit operator bool() const {
		return !code.isEmpty();
	}
};

using Done = Fn<void(Room room, Error error)>;

void CreateRoom(
	not_null<Main::Session*> session,
	const QString &game,
	uint64 peer,
	const QJsonObject &params,
	Done done);
void FetchRoom(
	not_null<Main::Session*> session,
	const QString &id,
	Done done);
// action: "join", "decline" or "cancel".
void ChangeRoom(
	not_null<Main::Session*> session,
	const QString &id,
	const QString &action,
	Done done);
void Act(
	not_null<Main::Session*> session,
	const QString &id,
	const QJsonObject &action,
	Done done);
void FetchMyRooms(
	not_null<Main::Session*> session,
	Fn<void(std::vector<Room> rooms, Error error)> done);

// board: "chess", "mines_online", "mines_easy", "mines_medium", "mines_hard".
void FetchLeaders(
	not_null<Main::Session*> session,
	const QString &board,
	int limit,
	Fn<void(Leaders leaders, Error error)> done);
// A hidden account is in nobody's table and its name is not stored.
void SendLeaderProfile(
	not_null<Main::Session*> session,
	bool visible,
	const QString &name,
	Fn<void(Error error)> done);
// The best time of a single minesweeper game, the server only bounds it.
void SubmitMinesTime(
	not_null<Main::Session*> session,
	const QString &level,
	int seconds);

// Text of an error for the user.
[[nodiscard]] QString ErrorText(const Error &error);

// Keeps one long poll of a room open and reports every newer snapshot.
class Poller final : public base::has_weak_ptr {
public:
	Poller(not_null<Main::Session*> session, const QString &id);
	~Poller();

	[[nodiscard]] rpl::producer<Room> updates() const;
	// The server does not answer: the game is shown as disconnected.
	[[nodiscard]] rpl::producer<bool> offlineValue() const;
	// A snapshot from an own request: the poll continues after it.
	void apply(const Room &room);

private:
	void request();
	void finished(QNetworkReply *reply);

	const base::weak_ptr<Main::Session> _session;
	const QString _id;
	QPointer<QNetworkReply> _reply;
	base::Timer _retry;
	int _version = -1;
	int _failures = 0;
	bool _stopped = false;
	rpl::event_stream<Room> _updates;
	rpl::variable<bool> _offline = false;

};

} // namespace WhiteFeatures::MiniGames
