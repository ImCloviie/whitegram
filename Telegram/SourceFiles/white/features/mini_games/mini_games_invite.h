// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "window/window_peer_menu.h"

class PeerData;

namespace HistoryView {
class Element;
class Media;
} // namespace HistoryView

namespace Window {
class SessionController;
} // namespace Window

namespace WhiteFeatures::MiniGames {

struct Room;

// A person or a group that can get an invitation to a game.
[[nodiscard]] bool CanInvite(not_null<PeerData*> peer);

// Sends the invitation of the room as a plain message of the user.
void SendInvite(not_null<PeerData*> peer, const Room &room);

// The card of an invitation message, null for any other message.
[[nodiscard]] std::unique_ptr<HistoryView::Media> TryCreateInviteMedia(
	not_null<HistoryView::Element*> view);

void AddAction(
	PeerData *peer,
	not_null<Window::SessionController*> controller,
	const Window::PeerMenuCallback &addAction);

[[nodiscard]] QString InviteActionText();

} // namespace WhiteFeatures::MiniGames
