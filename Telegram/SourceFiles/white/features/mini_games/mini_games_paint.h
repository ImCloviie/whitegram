// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/mini_games/chess_rules.h"

#include <QtGui/QColor>
#include <QtGui/QFont>

class QPainter;

namespace WhiteFeatures::MiniGames {

// Everything is drawn with the colors of the current theme.
struct Palette {
	QColor bg;
	QColor bgOver;
	QColor fg;
	QColor subFg;
	QColor accent;
	QColor accentFg;
	QColor danger;
	QColor good;
	QColor lightSquare;
	QColor darkSquare;
	QColor pieceLight;
	QColor pieceDark;
	QColor tile;
	// An opened cell of the minesweeper and what is drawn on the cells.
	QColor open;
	QColor ink;
	QColor numbers[8];
	// Rounding step from the appearance settings, 0 is square.
	int radius = 2;
	bool flatPieces = false;
};

[[nodiscard]] Palette Colors();
[[nodiscard]] QFont Font(int pixelSize, bool semibold = false);
[[nodiscard]] int Scaled(int value);
// Corner radius of a button or a cell of this size.
[[nodiscard]] int Rounding(const Palette &palette, int side);

void PaintPiece(
	QPainter &p,
	QRectF rect,
	Chess::Piece piece,
	Chess::Color color,
	const Palette &palette);
void PaintFlag(QPainter &p, QRectF rect, const Palette &palette);
void PaintMine(QPainter &p, QRectF rect, const Palette &palette);

enum class Glyph {
	None,
	Back,
	Close,
	Full,
	Side,
	Float,
	Gear,
};

void PaintGlyph(QPainter &p, QRectF rect, Glyph glyph, QColor color);

struct Button {
	QRect rect;
	QString text;
	Fn<void()> click;
	Glyph glyph = Glyph::None;
	bool primary = false;
	bool selected = false;
	bool danger = false;
	bool disabled = false;
};

// Buttons drawn by hand: the games paint all of their surface themselves.
class Buttons final {
public:
	void clear();
	void add(Button button);
	void paint(QPainter &p, QPoint cursor, const Palette &palette) const;
	[[nodiscard]] bool has(QPoint point) const;
	bool click(QPoint point) const;

private:
	[[nodiscard]] const Button *find(QPoint point) const;

	std::vector<Button> _list;

};

} // namespace WhiteFeatures::MiniGames
