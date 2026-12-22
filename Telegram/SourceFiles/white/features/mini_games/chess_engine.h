// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/mini_games/chess_rules.h"

#include <atomic>

namespace WhiteFeatures::MiniGames::Chess {

// A small alpha-beta engine for the review of a game, not for a strong play.
inline constexpr auto kMateScore = 30000;
// Scores beyond this are a forced mate, the nearer the bigger.
inline constexpr auto kMateBound = kMateScore - 1000;

struct Line {
	// Centipawns for the side to move.
	int score = 0;
	// from is -1 when the side to move has no moves.
	Move best;
};

struct Limits {
	int depth = 4;
	// The search stops at this count and keeps the last finished depth.
	int nodes = 120000;
	// Set from another thread to drop the search.
	const std::atomic<bool> *stop = nullptr;
};

// Material and piece squares, for the side to move.
[[nodiscard]] int Evaluate(const Position &position);
[[nodiscard]] Line Search(const Position &position, const Limits &limits);

enum class Grade {
	Best,
	Excellent,
	Good,
	Inaccuracy,
	Mistake,
	Blunder,
};
inline constexpr auto kGrades = 6;

// The biggest loss of winning chances, in percent points, for a grade.
inline constexpr double kGradeLoss[kGrades - 1] = {
	0.5, // Best: as good as the move of the engine.
	2.5, // Excellent.
	6., // Good.
	12., // Inaccuracy.
	22., // Mistake; anything above is a blunder.
};

// Chances of the side with this score to win, 0 to 100.
[[nodiscard]] double WinChance(int score);
// What a move lost: both scores are for the side that moved.
[[nodiscard]] double LossOf(int best, int played);
[[nodiscard]] Grade GradeOf(double loss, bool engineMove);
// How exact a move with this loss is, 0 to 100.
[[nodiscard]] double AccuracyOf(double loss);

} // namespace WhiteFeatures::MiniGames::Chess
