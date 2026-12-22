/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "white/ui/utils/lyrics_engine.h"
#include "white/ui/utils/track_analysis.h"
#include "white/ui/utils/weather_engine.h"

#include <QtGui/QPixmap>

#include <memory>

namespace WhiteUi {

// A made-up track for the karaoke editor: nothing has to play and nothing is loaded.
struct KaraokeDemo {
	QString artist;
	QString title;
	QPixmap cover;
	QPixmap blurred;
	QColor accent;
	White::Ui::Lyrics::Data lyrics;
	std::shared_ptr<const White::Ui::Analysis::Result> analysis;
	White::Ui::Weather::Data weather;
	std::int64_t duration = 0;
};

[[nodiscard]] KaraokeDemo MakeKaraokeDemo();

} // namespace WhiteUi
