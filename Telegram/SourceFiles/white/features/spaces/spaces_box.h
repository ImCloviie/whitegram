// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

namespace Window {
class SessionController;
} // namespace Window

namespace WhiteFeatures::Spaces {

// The passcode of the open profile must be checked before showing it.
void ShowBox(not_null<Window::SessionController*> controller);

} // namespace WhiteFeatures::Spaces
