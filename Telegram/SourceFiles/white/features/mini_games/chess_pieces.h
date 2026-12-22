// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/mini_games/chess_rules.h"

#include <QtCore/QRectF>

class QPainter;

namespace WhiteFeatures::MiniGames::Chess {

enum class Outline {
	None,
	Board,
	// For tiny pieces in the lists: black ones get a light line.
	Icon,
};

// The colors are fixed: the outline keeps the pieces readable on any board.
void PaintFigure(
	QPainter &p,
	QRectF square,
	Piece piece,
	Color color,
	Outline outline);

} // namespace WhiteFeatures::MiniGames::Chess
