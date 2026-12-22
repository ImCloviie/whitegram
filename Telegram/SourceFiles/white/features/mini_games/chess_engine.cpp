// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/chess_engine.h"

#include <algorithm>
#include <cmath>

namespace WhiteFeatures::MiniGames::Chess {
namespace {

constexpr auto kInfinity = kMateScore + 1;
constexpr auto kQuietDepth = 4;
constexpr int kValue[] = { 0, 100, 320, 330, 500, 900, 0 };

// Tables are written as the board looks from White: the rank 8 is first.
constexpr int kPawn[64] = {
	0, 0, 0, 0, 0, 0, 0, 0,
	50, 50, 50, 50, 50, 50, 50, 50,
	10, 10, 20, 30, 30, 20, 10, 10,
	5, 5, 10, 25, 25, 10, 5, 5,
	0, 0, 0, 20, 20, 0, 0, 0,
	5, -5, -10, 0, 0, -10, -5, 5,
	5, 10, 10, -20, -20, 10, 10, 5,
	0, 0, 0, 0, 0, 0, 0, 0,
};
constexpr int kKnight[64] = {
	-50, -40, -30, -30, -30, -30, -40, -50,
	-40, -20, 0, 0, 0, 0, -20, -40,
	-30, 0, 10, 15, 15, 10, 0, -30,
	-30, 5, 15, 20, 20, 15, 5, -30,
	-30, 0, 15, 20, 20, 15, 0, -30,
	-30, 5, 10, 15, 15, 10, 5, -30,
	-40, -20, 0, 5, 5, 0, -20, -40,
	-50, -40, -30, -30, -30, -30, -40, -50,
};
constexpr int kBishop[64] = {
	-20, -10, -10, -10, -10, -10, -10, -20,
	-10, 0, 0, 0, 0, 0, 0, -10,
	-10, 0, 5, 10, 10, 5, 0, -10,
	-10, 5, 5, 10, 10, 5, 5, -10,
	-10, 0, 10, 10, 10, 10, 0, -10,
	-10, 10, 10, 10, 10, 10, 10, -10,
	-10, 5, 0, 0, 0, 0, 5, -10,
	-20, -10, -10, -10, -10, -10, -10, -20,
};
constexpr int kRook[64] = {
	0, 0, 0, 0, 0, 0, 0, 0,
	5, 10, 10, 10, 10, 10, 10, 5,
	-5, 0, 0, 0, 0, 0, 0, -5,
	-5, 0, 0, 0, 0, 0, 0, -5,
	-5, 0, 0, 0, 0, 0, 0, -5,
	-5, 0, 0, 0, 0, 0, 0, -5,
	-5, 0, 0, 0, 0, 0, 0, -5,
	0, 0, 0, 5, 5, 0, 0, 0,
};
constexpr int kQueen[64] = {
	-20, -10, -10, -5, -5, -10, -10, -20,
	-10, 0, 0, 0, 0, 0, 0, -10,
	-10, 0, 5, 5, 5, 5, 0, -10,
	-5, 0, 5, 5, 5, 5, 0, -5,
	0, 0, 5, 5, 5, 5, 0, -5,
	-10, 5, 5, 5, 5, 5, 0, -10,
	-10, 0, 5, 0, 0, 0, 0, -10,
	-20, -10, -10, -5, -5, -10, -10, -20,
};
constexpr int kKingEarly[64] = {
	-30, -40, -40, -50, -50, -40, -40, -30,
	-30, -40, -40, -50, -50, -40, -40, -30,
	-30, -40, -40, -50, -50, -40, -40, -30,
	-30, -40, -40, -50, -50, -40, -40, -30,
	-20, -30, -30, -40, -40, -30, -30, -20,
	-10, -20, -20, -20, -20, -20, -20, -10,
	20, 20, 0, 0, 0, 0, 20, 20,
	20, 30, 10, 0, 0, 10, 30, 20,
};
constexpr int kKingLate[64] = {
	-50, -40, -30, -20, -20, -30, -40, -50,
	-30, -20, -10, 0, 0, -10, -20, -30,
	-30, -10, 20, 30, 30, 20, -10, -30,
	-30, -10, 30, 40, 40, 30, -10, -30,
	-30, -10, 30, 40, 40, 30, -10, -30,
	-30, -10, 20, 30, 30, 20, -10, -30,
	-30, -30, 0, 0, 0, 0, -30, -30,
	-50, -30, -30, -30, -30, -30, -30, -50,
};

[[nodiscard]] const int *Table(Piece piece, bool late) {
	switch (piece) {
	case Piece::Pawn: return kPawn;
	case Piece::Knight: return kKnight;
	case Piece::Bishop: return kBishop;
	case Piece::Rook: return kRook;
	case Piece::Queen: return kQueen;
	case Piece::King: return late ? kKingLate : kKingEarly;
	case Piece::None: break;
	}
	return nullptr;
}

[[nodiscard]] bool Capture(const Position &position, Move move) {
	const auto pawn = (position.at(move.from).piece == Piece::Pawn);
	return (position.at(move.to).piece != Piece::None)
		|| (pawn && (move.from % 8 != move.to % 8));
}

// Captures of a big piece by a small one go first.
[[nodiscard]] int Promise(const Position &position, Move move) {
	const auto victim = kValue[int(position.at(move.to).piece)];
	const auto mover = kValue[int(position.at(move.from).piece)];
	const auto taking = Capture(position, move)
		? (10 * std::max(victim, 100) - mover / 10 + 10000)
		: 0;
	return taking + kValue[int(move.promo)];
}

void Sort(const Position &position, std::vector<Move> &moves, Move first) {
	const auto weight = [&](Move move) {
		return (move == first) ? kInfinity : Promise(position, move);
	};
	const auto better = [&](Move a, Move b) {
		return weight(a) > weight(b);
	};
	std::stable_sort(moves.begin(), moves.end(), better);
}

struct Searcher {
	const Limits &limits;
	int nodes = 0;
	bool dropped = false;

	[[nodiscard]] bool over() {
		const auto stop = limits.stop;
		dropped = dropped
			|| (nodes >= limits.nodes)
			|| (stop && stop->load(std::memory_order_relaxed));
		return dropped;
	}

	// Only captures: a piece that hangs at the horizon is not counted.
	[[nodiscard]] int quiet(
			const Position &position,
			int alpha,
			int beta,
			int ply,
			int depth) {
		++nodes;
		auto moves = position.legalMoves();
		if (moves.empty()) {
			return position.inCheck() ? (ply - kMateScore) : 0;
		}
		const auto stand = Evaluate(position);
		if (stand >= beta || depth <= 0) {
			return stand;
		}
		alpha = std::max(alpha, stand);
		Sort(position, moves, Move());
		for (const auto move : moves) {
			if (!Capture(position, move)) {
				break;
			} else if (over()) {
				return alpha;
			}
			auto next = position;
			next.applyLegal(move);
			const auto score = -quiet(
				next,
				-beta,
				-alpha,
				ply + 1,
				depth - 1);
			if (score >= beta) {
				return score;
			}
			alpha = std::max(alpha, score);
		}
		return alpha;
	}

	[[nodiscard]] int search(
			const Position &position,
			int depth,
			int alpha,
			int beta,
			int ply) {
		if (depth <= 0) {
			return quiet(position, alpha, beta, ply, kQuietDepth);
		}
		++nodes;
		auto moves = position.legalMoves();
		if (moves.empty()) {
			return position.inCheck() ? (ply - kMateScore) : 0;
		}
		Sort(position, moves, Move());
		for (const auto move : moves) {
			if (over()) {
				return alpha;
			}
			auto next = position;
			next.applyLegal(move);
			const auto score = -search(
				next,
				depth - 1,
				-beta,
				-alpha,
				ply + 1);
			if (score >= beta) {
				return score;
			}
			alpha = std::max(alpha, score);
		}
		return alpha;
	}
};

} // namespace

int Evaluate(const Position &position) {
	auto heavy = 0;
	for (auto square = 0; square != 64; ++square) {
		const auto piece = position.at(square).piece;
		if (piece != Piece::None && piece != Piece::Pawn) {
			heavy += kValue[int(piece)];
		}
	}
	// With a rook and a minor piece each or less the kings go to fight.
	const auto late = (heavy <= 2 * (500 + 330));
	auto result = 0;
	for (auto square = 0; square != 64; ++square) {
		const auto cell = position.at(square);
		if (cell.piece == Piece::None) {
			continue;
		}
		const auto white = (cell.color == Color::White);
		const auto rank = square / 8;
		const auto row = white ? (7 - rank) : rank;
		const auto index = row * 8 + (square % 8);
		const auto value = kValue[int(cell.piece)]
			+ Table(cell.piece, late)[index];
		result += white ? value : -value;
	}
	return (position.turn() == Color::White) ? result : -result;
}

Line Search(const Position &position, const Limits &limits) {
	auto moves = position.legalMoves();
	if (moves.empty()) {
		return { position.inCheck() ? -kMateScore : 0, Move() };
	}
	auto searcher = Searcher{ limits };
	auto result = Line{ Evaluate(position), moves.front() };
	for (auto depth = 1; depth <= std::max(limits.depth, 1); ++depth) {
		Sort(position, moves, (depth > 1) ? result.best : Move());
		auto best = Line{ -kInfinity, moves.front() };
		for (const auto move : moves) {
			auto next = position;
			next.applyLegal(move);
			const auto score = -searcher.search(
				next,
				depth - 1,
				-kInfinity,
				-best.score,
				1);
			if (searcher.dropped) {
				break;
			} else if (score > best.score) {
				best = { score, move };
			}
		}
		if (searcher.dropped) {
			// A cut depth is not trusted: the full one stays.
			break;
		}
		result = best;
		if (std::abs(result.score) >= kMateBound) {
			break;
		}
	}
	return result;
}

double WinChance(int score) {
	const auto bound = std::clamp(score, -1500, 1500);
	return 50. + 50. * (2. / (1. + std::exp(-0.00368208 * bound)) - 1.);
}

double LossOf(int best, int played) {
	return std::max(WinChance(best) - WinChance(played), 0.);
}

Grade GradeOf(double loss, bool engineMove) {
	if (engineMove) {
		return Grade::Best;
	}
	for (auto i = 0; i != kGrades - 1; ++i) {
		if (loss <= kGradeLoss[i]) {
			return Grade(i);
		}
	}
	return Grade::Blunder;
}

double AccuracyOf(double loss) {
	const auto raw = 103.1668 * std::exp(-0.04354 * loss) - 3.1669;
	return std::clamp(raw, 0., 100.);
}

} // namespace WhiteFeatures::MiniGames::Chess
