// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

class PeerData;
class QWidget;

namespace Window {
class SessionController;
} // namespace Window

namespace WhiteFeatures::MiniGames {

struct Room;

// Opens the games panel in the view the user chose last.
void Show(not_null<Window::SessionController*> controller);

// Opens the choice of a game to invite this chat to.
void ShowInvite(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);

// Opens the panel on a game of the server.
void ShowRoom(
	not_null<Window::SessionController*> controller,
	const Room &room);

// Opens the panel on the appearance settings of the games.
void ShowAppearance(not_null<Window::SessionController*> controller);

// The width the panel takes beside the chat; places the panel there.
[[nodiscard]] int DockWidth(
	not_null<QWidget*> content,
	int right,
	int available);

// Keeps the panel above the sections that the main widget reorders.
void Raise(not_null<QWidget*> content);

} // namespace WhiteFeatures::MiniGames
