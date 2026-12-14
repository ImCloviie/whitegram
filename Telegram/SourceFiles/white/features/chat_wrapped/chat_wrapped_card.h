// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/chat_wrapped/chat_wrapped_stats.h"

#include <QtGui/QImage>

#include <functional>

class QPainter;

namespace WhiteFeatures::ChatWrapped {

enum class Slide {
	Cover,
	Talk,
	Rhythm,
	Speed,
	Words,
	Media,
};

enum class Format {
	Story,
	Square,
};

inline constexpr auto kCardWidth = 1080;

enum class Backdrop {
	Eye,
	Noise,
	Solid,
	Picture,
};

enum class Align {
	Center,
	Left,
	Right,
};

// Parts of the slides that can be turned off, as bits of Look::blocksOff.
enum class Block : uint32 {
	CoverNames = 0x0001,
	CoverMessages = 0x0002,
	TalkFirst = 0x0004,
	TalkPerDay = 0x0008,
	RhythmPeak = 0x0010,
	RhythmDay = 0x0020,
	RhythmStreak = 0x0040,
	SpeedReplies = 0x0080,
	SpeedLongest = 0x0100,
	SpeedNight = 0x0200,
	Words = 0x0400,
	Emoji = 0x0800,
	Laughs = 0x1000,
	MediaSticker = 0x2000,
};

struct Palette {
	uint32 ink = 0x050407U;
	uint32 accent = 0x9669E1U;
	uint32 bright = 0xC8A8FFU;
	uint32 text = 0xF4F0FFU;
	uint32 muted = 0x9A90B4U;
	uint32 dim = 0x4A4163U;

	friend inline bool operator==(
		const Palette &,
		const Palette &) = default;
};

// How the card looks; changing it never needs the stats counted again.
struct Look {
	Palette palette;
	Backdrop backdrop = Backdrop::Eye;
	QImage picture;
	// Percent of the background color laid over the picture.
	int dim = 60;
	bool sansNumbers = false;
	// Percent size of the big numbers.
	int scale = 100;
	QString sans;
	Align mark = Align::Center;
	int markScale = 100;
	std::vector<Slide> slides = {
		Slide::Cover,
		Slide::Talk,
		Slide::Rhythm,
		Slide::Speed,
		Slide::Words,
		Slide::Media,
	};
	uint32 blocksOff = 0;
};

// A participant as the card shows them; no userpic when names are hidden.
struct Face {
	QString name;
	QImage userpic;
};

// Texts from the language system; "**...**" marks the part drawn big.
struct Phrases {
	QString brand;
	QString tagline;
	QString coverLabel;
	std::function<QString(int)> days;
	std::function<QString(QDate)> since;
	std::function<QString(int)> messages;
	QString period;
	QString talkTitle;
	QString firstLabel;
	std::function<QString(int)> firstShare;
	std::function<QString(int)> others;
	QString perDay;
	QString rhythmTitle;
	QString peak;
	std::function<QString(QDate, int)> busiestDay;
	std::function<QString(int)> streak;
	QString speedTitle;
	QString repliesIn;
	QString longestTitle;
	std::function<QString(qint64)> duration;
	std::function<QString(qint64, qint64)> span;
	std::function<QString(int)> longestMessages;
	QString nightTitle;
	std::function<QString(int)> nightShare;
	QString wordsTitle;
	QString emojiTitle;
	std::function<QString(int)> laughs;
	QString mediaTitle;
	std::function<QString(int)> voices;
	std::function<QString(int)> rounds;
	std::function<QString(int)> photos;
	std::function<QString(int)> videos;
	std::function<QString(int)> stickers;
	QString topSticker;
};

struct Card {
	Result stats;
	std::vector<Face> faces;
	bool group = false;
	QString title;
	Phrases phrases;
	Look look;
	std::function<void(QPainter&, const QString&, QRect)> drawEmoji;
};

[[nodiscard]] bool On(const Card &card, Block block);
[[nodiscard]] int CardHeight(Format format);
// The slides of look.slides, in its order, that have something to show.
[[nodiscard]] std::vector<Slide> Slides(const Card &card);

// Layout tests: collects the rect of every text, face and emoji painted.
void SetProbe(std::vector<QRect> *rects);
// Layout tests: how many blocks under the title the last slide had.
[[nodiscard]] int LastBlocks();

// Paints at kCardWidth x CardHeight; scale the painter for a preview.
void Paint(
	QPainter &p,
	const Card &card,
	Slide slide,
	Format format,
	float progress);

[[nodiscard]] QImage Render(const Card &card, Slide slide, Format format);

inline constexpr auto kWaitingHeight = 640;

// The still part of the reading screen, kCardWidth x kWaitingHeight.
void PaintWaitingBack(QPainter &p, const Look &look);

// Scanning band and progress over the still part; no bar if fraction < 0.
void PaintWaitingFront(
	QPainter &p,
	const Look &look,
	float scan,
	float fraction,
	const QString &status,
	const QString &detail);

} // namespace WhiteFeatures::ChatWrapped
