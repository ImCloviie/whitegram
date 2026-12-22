// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @ImCloviie, 2026
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace WhiteFeatures::MiniGames::Chess {

enum class Piece : uint8_t { None, Pawn, Knight, Bishop, Rook, Queen, King };
enum class Color : uint8_t { White, Black };

struct Cell {
	Piece piece = Piece::None;
	Color color = Color::White;
};

// Squares: 0 = a1, 7 = h1, 56 = a8, 63 = h8.
struct Move {
	int from = -1;
	int to = -1;
	Piece promo = Piece::None;
	friend bool operator==(const Move &, const Move &) = default;
};

// "e2e4", "e7e8q". Empty for squares off the board.
[[nodiscard]] std::string ToUci(Move move);
[[nodiscard]] std::optional<Move> FromUci(std::string_view uci);

enum class Outcome {
	None,
	Checkmate,
	Stalemate,
	Repetition,
	FiftyMoves,
	Material,
};

class Position {
public:
	Position(); // The start position.

	// Needs the first four fields, the two counters default to "0 1".
	[[nodiscard]] static std::optional<Position> FromFen(
		std::string_view fen);
	[[nodiscard]] std::string fen() const;

	[[nodiscard]] Cell at(int square) const;
	[[nodiscard]] Color turn() const;
	[[nodiscard]] bool inCheck() const; // The side to move.
	[[nodiscard]] int kingSquare(Color color) const;

	[[nodiscard]] std::vector<Move> legalMoves() const;
	[[nodiscard]] std::vector<Move> legalMovesFrom(int square) const;
	[[nodiscard]] bool isLegal(Move move) const;
	bool apply(Move move); // False and unchanged if illegal.
	void applyLegal(Move move); // Only a move from legalMoves().

	// K-K, K+N-K, K+B-K only.
	[[nodiscard]] bool insufficientMaterial() const;
	[[nodiscard]] int halfmoveClock() const;
	[[nodiscard]] int fullmoveNumber() const;
	// The first four FEN fields.
	[[nodiscard]] std::string repetitionKey() const;

private:
	friend uint64_t Perft(const Position &position, int depth);

	[[nodiscard]] bool attacked(int square, Color by) const;
	void pseudoMovesFrom(int square, std::vector<Move> &to) const;
	void make(Move move); // No legality check.
	void dropStaleRights();

	std::array<Cell, 64> _cells;
	Color _turn = Color::White;
	int _castling = 0;
	int _enPassant = -1;
	int _halfmove = 0;
	int _fullmove = 1;

};

class Game {
public:
	Game();
	explicit Game(Position start);

	bool play(Move move); // False if illegal or over.

	[[nodiscard]] const Position &position() const;
	[[nodiscard]] const std::vector<Move> &moves() const;
	[[nodiscard]] Outcome outcome() const;

private:
	void refresh();

	Position _position;
	std::vector<Move> _moves;
	std::map<std::string, int> _seen;
	Outcome _outcome = Outcome::None;

};

[[nodiscard]] uint64_t Perft(const Position &position, int depth);

} // namespace WhiteFeatures::MiniGames::Chess
