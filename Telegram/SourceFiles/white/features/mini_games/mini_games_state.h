// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "data/data_peer_id.h"
#include "white/features/mini_games/mines_rules.h"
#include "white/features/mini_games/mini_games_api.h"
#include "white/features/mini_games/mini_games_prefs.h"

namespace WhiteFeatures::MiniGames {

[[nodiscard]] Prefs &PrefsRef();
void SavePrefs();

[[nodiscard]] Mines::Level LevelByName(const QString &name);

[[nodiscard]] QString GameName(const QString &game);
[[nodiscard]] QString ParamsText(
	const QString &game,
	const QJsonObject &params);
[[nodiscard]] QString InviteText(const Room &room);
// The room id of an invitation message, empty for any other text.
[[nodiscard]] QString InviteRoomId(const QString &text);
// "host", "guest" or empty.
[[nodiscard]] QString RoleOf(const Room &room, uint64 userId);
[[nodiscard]] QString StatusText(const Room &room, uint64 userId);

// Summaries of the rooms that the invitation cards show.
[[nodiscard]] const Room *Summary(const QString &id);
// Asks for the summary and keeps it fresh while a card touches it.
void WatchSummary(not_null<Main::Session*> session, const QString &id);
void ApplySummary(const Room &room);
[[nodiscard]] rpl::producer<QString> SummaryUpdates();

enum class Screen {
	Lobby,
	Setup,
	SoloMines,
	Online,
	Look,
	Leaders,
};

// The game that is opened now, one for the whole application.
struct Current {
	Screen screen = Screen::Lobby;
	// Where the appearance screen returns to.
	Screen back = Screen::Lobby;
	// Shown once as a toast by the panel.
	QString notice;
	// What the setup screen prepares: "chess", "mines" or "mines_online".
	QString setup;
	base::weak_ptr<Main::Session> session;
	// The chat that gets the invitation, zero until one is chosen.
	PeerId targetPeer = 0;

	std::unique_ptr<Mines::Board> solo;
	QString soloLevel;
	crl::time soloStarted = 0;
	// Milliseconds of the finished single game, -1 while it runs.
	crl::time soloFinished = -1;
	bool soloRecord = false;

	Room room;
	std::unique_ptr<Poller> poller;
	bool offline = false;
	rpl::lifetime pollerLifetime;

	rpl::event_stream<> changes;
};

[[nodiscard]] Current &Game();
void ShowLobby();
void ShowSetup(const QString &what);
void ShowLook();
void ShowLeaders();
// Tells the server the choice and the name, once until one of them changes.
void SyncLeaderProfile(
	not_null<Main::Session*> session,
	Fn<void()> done = nullptr);
// Saves the choice and tells the server; done is called after its answer.
void SetLeaderVisible(
	not_null<Main::Session*> session,
	bool visible,
	Fn<void()> done = nullptr);
void LeaveLook();
// Saves the appearance and repaints every screen.
void LookChanged();
void StartSolo(const QString &level);
// Finished chess games of this computer, the newest first.
void SaveChessGame(const Room &room);
[[nodiscard]] std::vector<Room> SavedChessGames();
[[nodiscard]] bool LocalRoom(const Room &room);
// A board without a server: both sides are moved by hand.
[[nodiscard]] bool PracticeRoom(const Room &room);
void StartPractice(not_null<Main::Session*> session);
void PracticeMove(const QString &uci);
void PracticeUndo();
// Asks the server about the open room again after the panel was closed.
void ResumeRoom();
// Opens the room as the current game and follows it.
void OpenRoom(not_null<Main::Session*> session, const Room &room);
// A snapshot answered to an own action.
void ApplyRoom(const Room &room);
// An action failed: true if the error was about the room being closed.
bool RoomFailed(const QString &id, const Error &error);

} // namespace WhiteFeatures::MiniGames
