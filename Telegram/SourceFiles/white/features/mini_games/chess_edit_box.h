// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/mini_games/chess_edit_painter.h"

namespace Ui {
class Show;
} // namespace Ui

namespace WhiteFeatures::MiniGames::Chess {

// A finished game to make a video of.
struct EditGame {
	Record record;
	// Lines of the engine that are known already, by positions.
	std::vector<std::optional<Line>> lines;
	bool flipped = false;
	Ending ending = Ending::Stopped;
	Color winner = Color::White;
	QString title;
	QString score;
};

void ShowEdit(std::shared_ptr<Ui::Show> show, EditGame game);

} // namespace WhiteFeatures::MiniGames::Chess
