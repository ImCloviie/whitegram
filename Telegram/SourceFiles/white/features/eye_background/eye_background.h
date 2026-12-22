// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

class QPainter;
class QString;
class QRect;
class QSize;
class QWidget;

namespace WhiteFeatures::EyeBackground {

[[nodiscard]] bool Enabled();

// Paints the eye over `fill`, shifted `fromy` in `widget`; false if off.
[[nodiscard]] bool Paint(
	QPainter &p,
	not_null<QWidget*> widget,
	QSize fill,
	int fromy,
	QRect clip);

// The window eye under `area`; a `live` (opaque) widget follows its changes.
bool PaintBehind(
	QPainter &p,
	not_null<QWidget*> widget,
	QRect area,
	bool live = false);

// `widget` paints all of itself: no eye under it, and none runs behind it.
void KeepOut(not_null<QWidget*> widget);

// Layout name of a Windows virtual key; empty when there is none.
[[nodiscard]] QString KeyName(int key);

// Applies the changed setting to every open window.
void Sync();

} // namespace WhiteFeatures::EyeBackground
