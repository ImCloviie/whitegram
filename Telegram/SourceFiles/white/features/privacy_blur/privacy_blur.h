// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

namespace Ui {
class RpWidget;
} // namespace Ui

namespace WhiteFeatures::PrivacyBlur {

// Bits of the `privacyBlurParts` setting.
enum class Part {
	Messages = 0x01,
	ChatList = 0x02,
	ChatTitle = 0x04,
	Pinned = 0x08,
	Compose = 0x10,
	Notifications = 0x20,
	Profile = 0x40,
	ProfilePanel = 0x80,
};

[[nodiscard]] bool PartEnabled(Part part);
void SetPartEnabled(Part part, bool enabled);

// Blurs what `widget` paints while `part` is on; button children stay sharp, with `ownOnly` every child does.
void Watch(not_null<Ui::RpWidget*> widget, Part part, bool ownOnly = false);

// Same, but every child is blurred too, buttons included.
void WatchAll(not_null<Ui::RpWidget*> widget, Part part);

} // namespace WhiteFeatures::PrivacyBlur
