// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @ImCloviie, 2026
#pragma once

#include <cstdint>
#include <vector>

namespace WhiteFeatures::MiniGames::Mines {

struct Level {
	int width = 0;
	int height = 0;
	int mines = 0;
};
inline constexpr auto kEasy = Level{ 9, 9, 10 };
inline constexpr auto kMedium = Level{ 16, 16, 40 };
inline constexpr auto kHard = Level{ 30, 16, 99 };

enum class State { Ready, Playing, Won, Lost };

class Board {
public:
	Board(Level level, uint32_t seed);

	[[nodiscard]] int width() const;
	[[nodiscard]] int height() const;
	[[nodiscard]] int mineCount() const;
	[[nodiscard]] State state() const;

	[[nodiscard]] bool opened(int x, int y) const;
	[[nodiscard]] bool flagged(int x, int y) const;
	// False before the first open.
	[[nodiscard]] bool mine(int x, int y) const;
	[[nodiscard]] bool exploded(int x, int y) const; // The mine hit.
	[[nodiscard]] int number(int x, int y) const; // Adjacent mines.

	// All three: true if anything changed, false off the board or after.
	bool open(int x, int y);
	bool toggleFlag(int x, int y);
	bool chord(int x, int y);

	[[nodiscard]] int flagsLeft() const; // May be negative.
	[[nodiscard]] int openedCount() const;
	[[nodiscard]] int safeTotal() const;

private:
	[[nodiscard]] bool valid(int x, int y) const;
	[[nodiscard]] bool has(int x, int y, uint8_t flag) const;
	[[nodiscard]] int around(int x, int y, uint8_t flag) const;
	void place(int x, int y);
	void reveal(int x, int y);

	Level _level;
	uint32_t _seed = 0;
	State _state = State::Ready;
	std::vector<uint8_t> _cells;
	int _exploded = -1;
	int _opened = 0;
	int _flags = 0;

};

} // namespace WhiteFeatures::MiniGames::Mines
