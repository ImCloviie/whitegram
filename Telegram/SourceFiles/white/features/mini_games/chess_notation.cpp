// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @ImCloviie, 2026
#include "white/features/mini_games/chess_notation.h"

#include <algorithm>
#include <cstdlib>

namespace WhiteFeatures::MiniGames::Chess {
namespace {

[[nodiscard]] char Letter(Piece piece) {
	switch (piece) {
	case Piece::Knight: return 'N';
	case Piece::Bishop: return 'B';
	case Piece::Rook: return 'R';
	case Piece::Queen: return 'Q';
	case Piece::King: return 'K';
	case Piece::Pawn:
	case Piece::None: break;
	}
	return 0;
}

[[nodiscard]] char FileOf(int square) {
	return char('a' + (square % 8));
}

[[nodiscard]] char RankOf(int square) {
	return char('1' + (square / 8));
}

// Which of the same pieces moves, when several can reach the square.
[[nodiscard]] std::string Origin(const Position &before, Move move) {
	const auto piece = before.at(move.from).piece;
	auto others = false;
	auto sameFile = false;
	auto sameRank = false;
	for (const auto &other : before.legalMoves()) {
		const auto rival = (other.to == move.to)
			&& (other.from != move.from)
			&& (before.at(other.from).piece == piece);
		if (!rival) {
			continue;
		}
		others = true;
		sameFile = sameFile || (other.from % 8 == move.from % 8);
		sameRank = sameRank || (other.from / 8 == move.from / 8);
	}
	auto result = std::string();
	if (others && (!sameFile || sameRank)) {
		result += FileOf(move.from);
	}
	if (others && sameFile) {
		result += RankOf(move.from);
	}
	return result;
}

} // namespace

std::string ToSan(const Position &before, Move move) {
	auto after = before;
	if (!after.apply(move)) {
		return std::string();
	}
	const auto piece = before.at(move.from).piece;
	const auto pawn = (piece == Piece::Pawn);
	const auto taken = (before.at(move.to).piece != Piece::None)
		|| (pawn && (move.from % 8 != move.to % 8));
	auto result = std::string();
	if (piece == Piece::King && std::abs(move.to - move.from) == 2) {
		result = (move.to > move.from) ? "O-O" : "O-O-O";
	} else {
		if (pawn && taken) {
			result += FileOf(move.from);
		} else if (!pawn) {
			result += Letter(piece);
			result += Origin(before, move);
		}
		if (taken) {
			result += 'x';
		}
		result += FileOf(move.to);
		result += RankOf(move.to);
		if (move.promo != Piece::None) {
			result += '=';
			result += Letter(move.promo);
		}
	}
	if (after.inCheck()) {
		result += after.legalMoves().empty() ? '#' : '+';
	}
	return result;
}

Record Replay(const std::vector<std::string> &uci) {
	auto result = Record();
	auto position = Position();
	result.positions.push_back(position);
	for (const auto &text : uci) {
		const auto move = FromUci(text);
		const auto san = move
			? ToSan(position, *move)
			: std::string();
		if (san.empty()) {
			break;
		}
		const auto target = position.at(move->to).piece;
		const auto passing = (target == Piece::None)
			&& (position.at(move->from).piece == Piece::Pawn)
			&& (move->from % 8 != move->to % 8);
		position.apply(*move);
		result.moves.push_back(*move);
		result.san.push_back(san);
		result.taken.push_back(passing ? Piece::Pawn : target);
		result.positions.push_back(position);
	}
	return result;
}

std::string ToPgn(const Record &record, const PgnTags &tags) {
	const auto tag = [](const char *name, const std::string &value) {
		auto clean = std::string();
		for (const auto ch : value) {
			// A quote or a backslash would end the tag value.
			const auto line = (ch == '\n') || (ch == '\r');
			if (ch != '"' && ch != '\\' && !line) {
				clean += ch;
			}
		}
		return std::string("[") + name + " \"" + clean + "\"]\n";
	};
	auto result = tag("Event", "Whitegram")
		+ tag("Date", tags.date)
		+ tag("White", tags.white)
		+ tag("Black", tags.black)
		+ tag("Result", tags.result)
		+ '\n';
	for (auto i = 0; i != int(record.san.size()); ++i) {
		if (i % 2 == 0) {
			result += std::to_string(i / 2 + 1) + ". ";
		}
		result += record.san[i] + ' ';
	}
	return result + tags.result + '\n';
}

int StepPly(int ply, int count, int by) {
	return std::clamp(ply + by, 0, std::max(count, 0));
}

Move Premove(const Position &position, int from, int to) {
	const auto cell = position.at(from);
	const auto last = (cell.color == Color::White) ? 7 : 0;
	const auto queen = (cell.piece == Piece::Pawn) && (to / 8 == last);
	return Move{ from, to, queen ? Piece::Queen : Piece::None };
}

std::optional<Move> DuePremove(
		const Position &position,
		const std::optional<Move> &premove) {
	const auto due = premove && position.isLegal(*premove);
	return due ? premove : std::nullopt;
}

} // namespace WhiteFeatures::MiniGames::Chess
