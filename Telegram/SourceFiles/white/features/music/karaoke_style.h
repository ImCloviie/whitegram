/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtGui/QColor>

namespace Whitegram::Music {

// Look of the karaoke screen and of the music island, kept as one settings value.
struct KaraokeStyle {
	// 0 cover and lyrics mood, 1 cover only, 2 lyrics mood only, 3 own colour.
	int theme = 0;
	QColor color = QColor(110, 80, 220);
	// Percent of black over the background.
	int dim = 0;
	// Percent of the background's own saturation.
	int saturation = 100;
	// 0 cards on the left, 1 cards on the right, 2 lyrics only.
	int layout = 0;
	bool cover = true;
	// The "now playing" card as glass instead of the cover art.
	bool coverGlass = false;
	bool player = true;
	bool widgets = true;
	bool pill = true;
	bool statusBar = true;
	bool toasts = true;
	bool particles = true;
	bool centered = false;
	// The video card composes the background layers; off until it is proven on testers' machines.
	bool gpu = false;

	bool refraction = true;
	bool rim = true;
	// Percent of white over the glass.
	int glassTint = 6;
	int glassBlur = 3;
	int glassRadius = 30;

	// Bits of widget groups the user switched off.
	int hiddenGroups = 0;
	// Widget ids pinned to a slot, 0 lets the lyrics choose.
	int leftWidget = 0;
	int rightWidget = 0;
	// Seconds a widget stays while the lyrics ask for nothing.
	int rotation = 5;

	// Percent of the island's designed size.
	int islandScale = 100;
	bool islandGlass = false;
	// Percent of the cover colour over the island glass.
	int islandGlassTint = 45;

	friend bool operator==(const KaraokeStyle &, const KaraokeStyle &) = default;
};

[[nodiscard]] const KaraokeStyle &Style();
void SetStyle(const KaraokeStyle &style);
[[nodiscard]] rpl::producer<> StyleChanges();

template <typename Change>
void UpdateStyle(Change &&change) {
	auto style = Style();
	change(style);
	SetStyle(style);
}

} // namespace Whitegram::Music
