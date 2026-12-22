// This is the source code of Whitegram for Desktop.
//
// Copyright @Whitegram, 2026
#pragma once

#include "white/features/music/karaoke_effects.h"

#include <QtCore/QHash>
#include <QtGui/QFont>
#include <QtGui/QPixmap>

#include <vector>

class QPainter;

namespace WhiteUi {

// Stack blur that never leaves a channel above alpha.
[[nodiscard]] QImage SafeBlur(QImage &&image, int radius);

// One word of the lyrics with a look of its own, in the coordinates of the painter.
struct KaraokeWord {
	::Whitegram::Music::Words::Effect effect = {};
	QString text;
	QFont font;
	QPointF baseline;
	double width = 0.;
	double rowHeight = 0.;
	// Seconds since the word began and since it was sung to the end, the last one is negative before that.
	double age = 0.;
	double after = 0.;
	// The part that is sung, 0..1.
	double progress = 1.;
	// The switches of the editor.
	double strength = 1.;
	double glow = 1.;
	QColor ink;
	bool paper = false;
	int number = 0;
	int seed = 0;
	// The clock of endless motions, seconds.
	double time = 0.;
};

// WHY: everything is drawn once into small pictures, a frame only moves and fades them:
// it costs the same on the processor and on the video card and looks the same on both.
class KaraokeWordPainter final {
public:
	void clear();

	void paintWord(QPainter &p, const KaraokeWord &word) const;
	// The small sign and the sparks, they live in the free strip above the word and never on letters.
	void paintSign(QPainter &p, const KaraokeWord &word) const;
	// The word at rest, for the pictures of the lines around; not sung words keep the colour of the text.
	void paintStill(QPainter &p, const KaraokeWord &word, bool sung) const;

	// The colours of a word from the left to the right, for lettering that is drawn elsewhere.
	[[nodiscard]] static QBrush Gradient(::Whitegram::Music::Words::Effect effect, QPointF baseline, double width, double em, bool paper);
	// Shows the sung part of a word with a soft edge.
	static void Reveal(QPainter &p, QPointF baseline, double width, double em, double progress, Fn<void()> draw);

private:
	enum class Kind {
		Ink,
		Color,
		White,
		Glow,
		Brackets,
		Loop,
		Line,
		Squiggle,
		Drift,
	};
	struct Sprite {
		QPixmap pixmap;
		// The beginning of the baseline inside the picture.
		QPointF offset;
		// How far the letters go above and below the baseline, for every point along the word.
		std::vector<float> above;
		std::vector<float> below;
	};

	[[nodiscard]] const Sprite &sprite(const KaraokeWord &word, Kind kind, int phase = 0) const;
	[[nodiscard]] Sprite makeText(const KaraokeWord &word, Kind kind, int phase) const;
	[[nodiscard]] Sprite makeLine(const KaraokeWord &word, Kind kind) const;
	void draw(QPainter &p, const KaraokeWord &word, Kind kind, double opacity, int phase = 0) const;
	void drawColor(QPainter &p, const KaraokeWord &word, Kind kind, double opacity) const;
	void drawLetters(QPainter &p, const KaraokeWord &word) const;

	mutable QHash<QString, Sprite> _sprites;

};

} // namespace WhiteUi
