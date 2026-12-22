// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @ImCloviie, 2026
#pragma once

#include "white/features/mini_games/chess_rules.h"

namespace WhiteFeatures::MiniGames::Chess {

// Algebraic notation, "Nbd7" or "e8=Q+"; empty for an illegal move.
[[nodiscard]] std::string ToSan(const Position &before, Move move);

// A game replayed from its moves, one position more than moves.
struct Record {
	std::vector<Move> moves;
	std::vector<std::string> san;
	std::vector<Position> positions;
	// What each move took, None for a quiet one.
	std::vector<Piece> taken;
};

// Stops at the first move that cannot be played.
[[nodiscard]] Record Replay(const std::vector<std::string> &uci);

struct PgnTags {
	std::string white;
	std::string black;
	// "2026.12.18".
	std::string date;
	// "1-0", "0-1", "1/2-1/2" or "*".
	std::string result;
};

[[nodiscard]] std::string ToPgn(const Record &record, const PgnTags &tags);

// A step through the positions of a record: 0 is the start position.
[[nodiscard]] int StepPly(int ply, int count, int by);

// A move set in advance: a pawn that reaches the last rank is a queen.
[[nodiscard]] Move Premove(const Position &position, int from, int to);

// The premove to play at the own turn, if it is set and still legal.
[[nodiscard]] std::optional<Move> DuePremove(
	const Position &position,
	const std::optional<Move> &premove);

} // namespace WhiteFeatures::MiniGames::Chess
