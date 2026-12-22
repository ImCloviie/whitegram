// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/mini_games/chess_engine.h"
#include "white/features/mini_games/chess_notation.h"

namespace WhiteFeatures::MiniGames::Chess {

// What the badge of a move says.
enum class Mark : uint8_t {
	Opening,
	Best,
	Excellent,
	Good,
	Inaccuracy,
	Mistake,
	Blunder,
	// The best answer to a mistake.
	Great,
	// A sound sacrifice.
	Brilliant,
	// The only legal move.
	Forced,
};

// lines: the engine line of every position of the record.
[[nodiscard]] std::vector<Mark> MarksOf(
	const Record &record,
	const std::vector<Line> &lines);

// Times are in beats of the music, from the start of the video.
struct EditShot {
	double start = 0.; // The piece leaves its square.
	double land = 0.;
	bool accent = false; // Slow, with a somersault.
};

struct EditPlan {
	std::vector<EditShot> shots; // One for every move of the record.
	int hero = -1; // The best move of the game, the title goes before it.
	double title = 0.;
	double drop = 0.; // The first accent, the music opens up here.
	double finale = 0.;
	double card = 0.;
	double end = 0.;
	bool mate = false;
};

// How the last scene looks: chains and a blast, a night sky, or a card only.
enum class Finish {
	Quiet,
	Blast,
	Sky,
};
// The night and the blows of the piece in it, in beats after the finale.
inline constexpr auto kSkyAt = 3.5;
inline constexpr auto kBlows = std::array{ 5., 7., 9., 10., 11., 12. };

// All moves in their order, the quiet ones of a long game go faster.
[[nodiscard]] EditPlan PlanEdit(
	const Record &record,
	const std::vector<Mark> &marks,
	Finish finish,
	double limit);

// How long the title is shown, in beats.
inline constexpr auto kTitleBeats = 4.;

// What the best move is praised for, the first one that fits.
enum class Feat {
	Mate,
	Sacrifice,
	Promotion,
	EnPassant,
	QueenTaken,
	Fork,
	Castling,
	Check,
	Great,
	Best,
};
[[nodiscard]] Feat FeatOf(
	const Record &record,
	const std::vector<Mark> &marks,
	int index);
struct FeatName {
	std::string ru;
	std::string en;
};
[[nodiscard]] FeatName NameOf(Feat feat, Piece piece);

// Where the pieces go in a move: two for a castling, one for any other.
struct Step {
	int from = -1;
	int to = -1;
};
[[nodiscard]] std::vector<Step> StepsOf(const Position &before, Move move);
// The square of the taken piece, -1 for a quiet move.
[[nodiscard]] int TakenSquare(const Position &before, Move move);

// Pieces the one on this square threatens to win, the checked king too.
[[nodiscard]] std::vector<int> Threats(const Position &position, int square);
// Free squares around the king that are closed for it.
[[nodiscard]] std::vector<int> ClosedAround(
	const Position &position,
	Color king);

} // namespace WhiteFeatures::MiniGames::Chess
