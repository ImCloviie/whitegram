// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @ImCloviie, 2026
#include "white/features/mini_games/chess_rules.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <iterator>
#include <utility>

namespace WhiteFeatures::MiniGames::Chess {
namespace {

constexpr auto kWhiteShort = 1;
constexpr auto kWhiteLong = 2;
constexpr auto kBlackShort = 4;
constexpr auto kBlackLong = 8;

constexpr auto kPieceChars = std::string_view(" pnbrqk");
constexpr auto kCastlingChars = std::string_view("KQkq");

struct Step {
	int file = 0;
	int rank = 0;
};

constexpr Step kKnightSteps[] = {
	{ 1, 2 },
	{ 2, 1 },
	{ 2, -1 },
	{ 1, -2 },
	{ -1, -2 },
	{ -2, -1 },
	{ -2, 1 },
	{ -1, 2 },
};

// The first four are the rook lines, the last four the bishop ones.
constexpr Step kQueenSteps[] = {
	{ 0, 1 },
	{ 1, 0 },
	{ 0, -1 },
	{ -1, 0 },
	{ 1, 1 },
	{ 1, -1 },
	{ -1, -1 },
	{ -1, 1 },
};

constexpr Piece kPromotions[] = {
	Piece::Queen,
	Piece::Rook,
	Piece::Bishop,
	Piece::Knight,
};

constexpr Piece kBackRank[] = {
	Piece::Rook,
	Piece::Knight,
	Piece::Bishop,
	Piece::Queen,
	Piece::King,
	Piece::Bishop,
	Piece::Knight,
	Piece::Rook,
};

[[nodiscard]] bool OnBoard(int square) {
	return (square >= 0) && (square < 64);
}

[[nodiscard]] int FileOf(int square) {
	return square & 7;
}

[[nodiscard]] int RankOf(int square) {
	return square >> 3;
}

[[nodiscard]] int Shifted(int square, Step step) {
	const auto file = FileOf(square) + step.file;
	const auto rank = RankOf(square) + step.rank;
	const auto inside = (file >= 0)
		&& (file < 8)
		&& (rank >= 0)
		&& (rank < 8);
	return inside ? (rank * 8 + file) : -1;
}

[[nodiscard]] Color Other(Color color) {
	return (color == Color::White) ? Color::Black : Color::White;
}

[[nodiscard]] char Lower(char value) {
	const auto upper = (value >= 'A') && (value <= 'Z');
	return upper ? static_cast<char>(value - 'A' + 'a') : value;
}

[[nodiscard]] Piece PieceFromChar(char lower) {
	const auto index = kPieceChars.find(lower, 1);
	return (index == std::string_view::npos)
		? Piece::None
		: static_cast<Piece>(index);
}

[[nodiscard]] char PieceChar(Piece piece) {
	return kPieceChars[static_cast<size_t>(piece)];
}

// The rights that die when something leaves or lands on the square.
[[nodiscard]] int RightsOf(int square) {
	switch (square) {
	case 0: return kWhiteLong;
	case 4: return kWhiteShort | kWhiteLong;
	case 7: return kWhiteShort;
	case 56: return kBlackLong;
	case 60: return kBlackShort | kBlackLong;
	case 63: return kBlackShort;
	}
	return 0;
}

[[nodiscard]] int SquareFromText(std::string_view text) {
	const auto valid = (text.size() == 2)
		&& (text[0] >= 'a')
		&& (text[0] <= 'h')
		&& (text[1] >= '1')
		&& (text[1] <= '8');
	return valid ? ((text[1] - '1') * 8 + (text[0] - 'a')) : -1;
}

void AppendSquare(std::string &to, int square) {
	to += static_cast<char>('a' + FileOf(square));
	to += static_cast<char>('1' + RankOf(square));
}

[[nodiscard]] std::vector<std::string_view> Fields(std::string_view text) {
	auto result = std::vector<std::string_view>();
	while (!text.empty()) {
		const auto space = text.find(' ');
		if (space != 0) {
			result.push_back(text.substr(0, space));
		}
		if (space == std::string_view::npos) {
			break;
		}
		text.remove_prefix(space + 1);
	}
	return result;
}

[[nodiscard]] bool ParseCounter(std::string_view text, int &to) {
	const auto end = text.data() + text.size();
	const auto parsed = std::from_chars(text.data(), end, to);
	return (parsed.ec == std::errc()) && (parsed.ptr == end) && (to >= 0);
}

} // namespace

std::string ToUci(Move move) {
	auto result = std::string();
	if (!OnBoard(move.from) || !OnBoard(move.to)) {
		return result;
	}
	AppendSquare(result, move.from);
	AppendSquare(result, move.to);
	if (move.promo != Piece::None) {
		result += PieceChar(move.promo);
	}
	return result;
}

std::optional<Move> FromUci(std::string_view uci) {
	if (uci.size() != 4 && uci.size() != 5) {
		return std::nullopt;
	}
	auto result = Move{
		SquareFromText(uci.substr(0, 2)),
		SquareFromText(uci.substr(2, 2)),
	};
	if (result.from < 0 || result.to < 0) {
		return std::nullopt;
	}
	if (uci.size() == 5) {
		result.promo = PieceFromChar(uci[4]);
		const auto begin = std::begin(kPromotions);
		const auto end = std::end(kPromotions);
		if (std::find(begin, end, result.promo) == end) {
			return std::nullopt;
		}
	}
	return result;
}

Position::Position() : _castling(15) {
	for (auto file = 0; file != 8; ++file) {
		_cells[file] = { kBackRank[file], Color::White };
		_cells[8 + file] = { Piece::Pawn, Color::White };
		_cells[48 + file] = { Piece::Pawn, Color::Black };
		_cells[56 + file] = { kBackRank[file], Color::Black };
	}
}

std::optional<Position> Position::FromFen(std::string_view fen) {
	const auto fields = Fields(fen);
	if (fields.size() < 4 || fields.size() > 6) {
		return std::nullopt;
	}
	auto result = Position();
	result._cells.fill(Cell());
	result._castling = 0;

	auto file = 0;
	auto rank = 7;
	auto kings = std::array<int, 2>{};
	for (const auto symbol : fields[0]) {
		if (symbol == '/') {
			if (file != 8 || rank == 0) {
				return std::nullopt;
			}
			file = 0;
			--rank;
		} else if (symbol >= '1' && symbol <= '8') {
			file += symbol - '0';
		} else {
			const auto lower = Lower(symbol);
			const auto piece = PieceFromChar(lower);
			const auto edge = (rank == 0) || (rank == 7);
			if (piece == Piece::None
				|| file > 7
				|| (piece == Piece::Pawn && edge)) {
				return std::nullopt;
			}
			const auto color = (symbol == lower)
				? Color::Black
				: Color::White;
			if (piece == Piece::King) {
				++kings[static_cast<size_t>(color)];
			}
			result._cells[rank * 8 + file] = { piece, color };
			++file;
		}
		if (file > 8) {
			return std::nullopt;
		}
	}
	if (file != 8 || rank != 0 || kings[0] != 1 || kings[1] != 1) {
		return std::nullopt;
	}

	if (fields[1] == "b") {
		result._turn = Color::Black;
	} else if (fields[1] != "w") {
		return std::nullopt;
	}

	if (fields[2] != "-") {
		for (const auto symbol : fields[2]) {
			const auto index = kCastlingChars.find(symbol);
			if (index == std::string_view::npos) {
				return std::nullopt;
			}
			result._castling |= 1 << static_cast<int>(index);
		}
	}

	if (fields[3] != "-") {
		result._enPassant = SquareFromText(fields[3]);
		if (result._enPassant < 0) {
			return std::nullopt;
		}
	}
	result.dropStaleRights();

	if (fields.size() > 4 && !ParseCounter(fields[4], result._halfmove)) {
		return std::nullopt;
	}
	if (fields.size() > 5 && !ParseCounter(fields[5], result._fullmove)) {
		return std::nullopt;
	}

	// The side that has just moved may not have left its king in check.
	const auto moved = Other(result._turn);
	if (result.attacked(result.kingSquare(moved), result._turn)) {
		return std::nullopt;
	}
	return result;
}

void Position::dropStaleRights() {
	const auto has = [&](int square, Piece piece, Color color) {
		const auto cell = _cells[square];
		return (cell.piece == piece) && (cell.color == color);
	};
	const auto keep = [&](int right, int king, int rook, Color color) {
		const auto valid = has(king, Piece::King, color)
			&& has(rook, Piece::Rook, color);
		if (!valid) {
			_castling &= ~right;
		}
	};
	keep(kWhiteShort, 4, 7, Color::White);
	keep(kWhiteLong, 4, 0, Color::White);
	keep(kBlackShort, 60, 63, Color::Black);
	keep(kBlackLong, 60, 56, Color::Black);

	if (_enPassant < 0) {
		return;
	}
	const auto white = (_turn == Color::White);
	const auto pawn = _enPassant + (white ? -8 : 8);
	const auto valid = (RankOf(_enPassant) == (white ? 5 : 2))
		&& (_cells[_enPassant].piece == Piece::None)
		&& has(pawn, Piece::Pawn, Other(_turn));
	if (!valid) {
		_enPassant = -1;
	}
}

std::string Position::repetitionKey() const {
	auto result = std::string();
	for (auto rank = 7; rank >= 0; --rank) {
		auto empty = 0;
		const auto flush = [&] {
			if (empty > 0) {
				result += static_cast<char>('0' + empty);
				empty = 0;
			}
		};
		for (auto file = 0; file != 8; ++file) {
			const auto cell = _cells[rank * 8 + file];
			if (cell.piece == Piece::None) {
				++empty;
				continue;
			}
			flush();
			const auto symbol = PieceChar(cell.piece);
			result += (cell.color == Color::White)
				? static_cast<char>(symbol - 'a' + 'A')
				: symbol;
		}
		flush();
		if (rank > 0) {
			result += '/';
		}
	}
	result += (_turn == Color::White) ? " w " : " b ";
	if (_castling == 0) {
		result += '-';
	} else {
		for (auto index = 0; index != 4; ++index) {
			if (_castling & (1 << index)) {
				result += kCastlingChars[index];
			}
		}
	}
	result += ' ';
	if (_enPassant < 0) {
		result += '-';
	} else {
		AppendSquare(result, _enPassant);
	}
	return result;
}

std::string Position::fen() const {
	return repetitionKey()
		+ ' '
		+ std::to_string(_halfmove)
		+ ' '
		+ std::to_string(_fullmove);
}

Cell Position::at(int square) const {
	return OnBoard(square) ? _cells[square] : Cell();
}

Color Position::turn() const {
	return _turn;
}

bool Position::inCheck() const {
	return attacked(kingSquare(_turn), Other(_turn));
}

int Position::kingSquare(Color color) const {
	for (auto square = 0; square != 64; ++square) {
		const auto cell = _cells[square];
		if (cell.piece == Piece::King && cell.color == color) {
			return square;
		}
	}
	return -1;
}

bool Position::attacked(int square, Color by) const {
	if (!OnBoard(square)) {
		return false;
	}
	const auto is = [&](int at, Piece piece) {
		return (at >= 0)
			&& (_cells[at].piece == piece)
			&& (_cells[at].color == by);
	};
	const auto back = (by == Color::White) ? -1 : 1;
	if (is(Shifted(square, { -1, back }), Piece::Pawn)
		|| is(Shifted(square, { 1, back }), Piece::Pawn)) {
		return true;
	}
	for (const auto step : kKnightSteps) {
		if (is(Shifted(square, step), Piece::Knight)) {
			return true;
		}
	}
	for (auto index = 0; index != 8; ++index) {
		const auto step = kQueenSteps[index];
		if (is(Shifted(square, step), Piece::King)) {
			return true;
		}
		const auto slider = (index < 4) ? Piece::Rook : Piece::Bishop;
		auto at = Shifted(square, step);
		while (at >= 0 && _cells[at].piece == Piece::None) {
			at = Shifted(at, step);
		}
		if (is(at, slider) || is(at, Piece::Queen)) {
			return true;
		}
	}
	return false;
}

void Position::pseudoMovesFrom(int square, std::vector<Move> &to) const {
	const auto cell = _cells[square];
	const auto white = (cell.color == Color::White);
	const auto enemy = Other(cell.color);
	const auto empty = [&](int at) {
		return _cells[at].piece == Piece::None;
	};
	const auto step = [&](Step by) {
		const auto at = Shifted(square, by);
		if (at >= 0 && (empty(at) || _cells[at].color == enemy)) {
			to.push_back({ square, at });
		}
	};
	const auto slide = [&](int first, int last) {
		for (auto index = first; index != last; ++index) {
			const auto by = kQueenSteps[index];
			auto at = Shifted(square, by);
			for (; at >= 0 && empty(at); at = Shifted(at, by)) {
				to.push_back({ square, at });
			}
			if (at >= 0 && _cells[at].color == enemy) {
				to.push_back({ square, at });
			}
		}
	};
	const auto pawn = [&] {
		const auto forward = white ? 1 : -1;
		const auto push = [&](int at) {
			if (RankOf(at) != (white ? 7 : 0)) {
				to.push_back({ square, at });
				return;
			}
			for (const auto promo : kPromotions) {
				to.push_back({ square, at, promo });
			}
		};
		const auto one = Shifted(square, { 0, forward });
		if (one >= 0 && empty(one)) {
			push(one);
			const auto two = Shifted(one, { 0, forward });
			const auto home = (RankOf(square) == (white ? 1 : 6));
			if (home && empty(two)) {
				push(two);
			}
		}
		for (auto side = -1; side <= 1; side += 2) {
			const auto at = Shifted(square, { side, forward });
			if (at < 0) {
				continue;
			}
			const auto takes = empty(at)
				? (at == _enPassant)
				: (_cells[at].color == enemy);
			if (takes) {
				push(at);
			}
		}
	};
	const auto castle = [&] {
		const auto home = white ? 4 : 60;
		if (square != home || attacked(home, enemy)) {
			return;
		}
		const auto shortRight = white ? kWhiteShort : kBlackShort;
		const auto longRight = white ? kWhiteLong : kBlackLong;
		if ((_castling & shortRight)
			&& empty(home + 1)
			&& empty(home + 2)
			&& !attacked(home + 1, enemy)) {
			to.push_back({ home, home + 2 });
		}
		if ((_castling & longRight)
			&& empty(home - 1)
			&& empty(home - 2)
			&& empty(home - 3)
			&& !attacked(home - 1, enemy)) {
			to.push_back({ home, home - 2 });
		}
	};
	switch (cell.piece) {
	case Piece::Pawn: pawn(); break;
	case Piece::Knight:
		for (const auto by : kKnightSteps) {
			step(by);
		}
		break;
	case Piece::Bishop: slide(4, 8); break;
	case Piece::Rook: slide(0, 4); break;
	case Piece::Queen: slide(0, 8); break;
	case Piece::King:
		for (const auto by : kQueenSteps) {
			step(by);
		}
		castle();
		break;
	case Piece::None: break;
	}
}

void Position::make(Move move) {
	auto piece = _cells[move.from];
	const auto pawn = (piece.piece == Piece::Pawn);
	const auto capture = (_cells[move.to].piece != Piece::None);
	if (pawn && move.to == _enPassant) {
		// The taken pawn stands beside the start square.
		_cells[RankOf(move.from) * 8 + FileOf(move.to)] = Cell();
	}
	const auto distance = std::abs(move.to - move.from);
	if (piece.piece == Piece::King && distance == 2) {
		const auto kingside = (move.to > move.from);
		const auto rookFrom = move.to + (kingside ? 1 : -2);
		const auto rookTo = move.to + (kingside ? -1 : 1);
		_cells[rookTo] = _cells[rookFrom];
		_cells[rookFrom] = Cell();
	}
	if (move.promo != Piece::None) {
		piece.piece = move.promo;
	}
	_cells[move.to] = piece;
	_cells[move.from] = Cell();
	_castling &= ~(RightsOf(move.from) | RightsOf(move.to));
	_enPassant = (pawn && distance == 16)
		? ((move.from + move.to) / 2)
		: -1;
	_halfmove = (pawn || capture) ? 0 : (_halfmove + 1);
	if (_turn == Color::Black) {
		++_fullmove;
	}
	_turn = Other(_turn);
}

std::vector<Move> Position::legalMovesFrom(int square) const {
	auto result = std::vector<Move>();
	if (!OnBoard(square)
		|| _cells[square].piece == Piece::None
		|| _cells[square].color != _turn) {
		return result;
	}
	pseudoMovesFrom(square, result);
	std::erase_if(result, [&](Move move) {
		auto next = *this;
		next.make(move);
		return next.attacked(next.kingSquare(_turn), next._turn);
	});
	return result;
}

std::vector<Move> Position::legalMoves() const {
	auto result = std::vector<Move>();
	for (auto square = 0; square != 64; ++square) {
		const auto moves = legalMovesFrom(square);
		result.insert(result.end(), moves.begin(), moves.end());
	}
	return result;
}

bool Position::isLegal(Move move) const {
	const auto moves = legalMovesFrom(move.from);
	return std::find(moves.begin(), moves.end(), move) != moves.end();
}

bool Position::apply(Move move) {
	if (!isLegal(move)) {
		return false;
	}
	make(move);
	return true;
}

void Position::applyLegal(Move move) {
	make(move);
}

bool Position::insufficientMaterial() const {
	auto minor = 0;
	for (const auto cell : _cells) {
		switch (cell.piece) {
		case Piece::None:
		case Piece::King: break;
		case Piece::Knight:
		case Piece::Bishop: ++minor; break;
		default: return false;
		}
	}
	return minor < 2;
}

int Position::halfmoveClock() const {
	return _halfmove;
}

int Position::fullmoveNumber() const {
	return _fullmove;
}

Game::Game() : Game(Position()) {
}

Game::Game(Position start) : _position(std::move(start)) {
	refresh();
}

bool Game::play(Move move) {
	if (_outcome != Outcome::None || !_position.apply(move)) {
		return false;
	}
	_moves.push_back(move);
	refresh();
	return true;
}

void Game::refresh() {
	const auto seen = ++_seen[_position.repetitionKey()];
	if (_position.legalMoves().empty()) {
		_outcome = _position.inCheck()
			? Outcome::Checkmate
			: Outcome::Stalemate;
	} else if (_position.insufficientMaterial()) {
		_outcome = Outcome::Material;
	} else if (seen >= 3) {
		_outcome = Outcome::Repetition;
	} else if (_position.halfmoveClock() >= 100) {
		_outcome = Outcome::FiftyMoves;
	}
}

const Position &Game::position() const {
	return _position;
}

const std::vector<Move> &Game::moves() const {
	return _moves;
}

Outcome Game::outcome() const {
	return _outcome;
}

uint64_t Perft(const Position &position, int depth) {
	if (depth <= 0) {
		return 1;
	}
	const auto moves = position.legalMoves();
	if (depth == 1) {
		return moves.size();
	}
	auto result = uint64_t(0);
	for (const auto &move : moves) {
		auto next = position;
		next.make(move);
		result += Perft(next, depth - 1);
	}
	return result;
}

} // namespace WhiteFeatures::MiniGames::Chess
