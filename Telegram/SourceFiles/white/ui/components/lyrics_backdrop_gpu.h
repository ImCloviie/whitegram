/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"

#include <QtGui/QColor>

#include <memory>

class QWidget;

namespace Ui {
class RpWidgetWrap;
} // namespace Ui

namespace WhiteUi {

class LyricsBackdropRenderer;
struct KaraokeFrame;

// Layers over the karaoke background in one frame; zero opacity or alpha means the layer is not drawn.
struct LyricsBackdropState {
	double light = 0.;
	double arches = 0.;
	double glow = 0.;
	QColor tint = QColor(0, 0, 0, 0);
};

// A widget that shows recorded karaoke frames, drawn by the video card.
class LyricsBackdrop final {
public:
	// Null when this build or this machine cannot compose widgets on the video card.
	[[nodiscard]] static std::unique_ptr<LyricsBackdrop> Create(
		QWidget *parent,
		Fn<KaraokeFrame*()> record,
		bool anyAdapter);
	~LyricsBackdrop();

	[[nodiscard]] QWidget *widget() const;
	// True after a failure, a lost device or on a software adapter; the caller goes back to the painter.
	[[nodiscard]] bool failed() const;

private:
	LyricsBackdrop();

	std::unique_ptr<Ui::RpWidgetWrap> _surface;
	LyricsBackdropRenderer *_renderer = nullptr;

};

} // namespace WhiteUi
