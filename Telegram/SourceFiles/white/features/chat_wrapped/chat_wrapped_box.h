// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "window/window_peer_menu.h"

class PeerData;

namespace Window {
class SessionController;
} // namespace Window

namespace WhiteFeatures::ChatWrapped {

void AddAction(
	PeerData *peer,
	not_null<Window::SessionController*> controller,
	const Window::PeerMenuCallback &addAction);

void Show(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);

} // namespace WhiteFeatures::ChatWrapped
