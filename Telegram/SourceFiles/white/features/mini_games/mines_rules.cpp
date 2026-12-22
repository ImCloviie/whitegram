// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @ImCloviie, 2026
#include "white/features/mini_games/mines_rules.h"

#include <random>
#include <utility>

namespace WhiteFeatures::MiniGames::Mines {
namespace {

constexpr auto kMine = uint8_t(1);
constexpr auto kOpened = uint8_t(2);
constexpr auto kFlag = uint8_t(4);

[[nodiscard]] int AtLeastZero(int value) {
	return (value > 0) ? value : 0;
}

[[nodiscard]] bool Beside(int value, int center) {
	return (value >= center - 1) && (value <= center + 1);
}

} // namespace

Board::Board(Level level, uint32_t seed)
: _level{ AtLeastZero(level.width), AtLeastZero(level.height), 0 }
, _seed(seed)
, _cells(static_cast<size_t>(_level.width) * _level.height) {
	// The first click keeps its whole neighbourhood free of mines.
	const auto room = AtLeastZero(_level.width * _level.height - 9);
	const auto wanted = AtLeastZero(level.mines);
	_level.mines = (wanted < room) ? wanted : room;
}

int Board::width() const {
	return _level.width;
}

int Board::height() const {
	return _level.height;
}

int Board::mineCount() const {
	return _level.mines;
}

State Board::state() const {
	return _state;
}

bool Board::valid(int x, int y) const {
	return (x >= 0)
		&& (x < _level.width)
		&& (y >= 0)
		&& (y < _level.height);
}

bool Board::has(int x, int y, uint8_t flag) const {
	return valid(x, y) && (_cells[y * _level.width + x] & flag);
}

int Board::around(int x, int y, uint8_t flag) const {
	auto result = 0;
	for (auto dy = -1; dy <= 1; ++dy) {
		for (auto dx = -1; dx <= 1; ++dx) {
			if ((dx || dy) && has(x + dx, y + dy, flag)) {
				++result;
			}
		}
	}
	return result;
}

bool Board::opened(int x, int y) const {
	return has(x, y, kOpened);
}

bool Board::flagged(int x, int y) const {
	return has(x, y, kFlag);
}

bool Board::mine(int x, int y) const {
	return has(x, y, kMine);
}

bool Board::exploded(int x, int y) const {
	return valid(x, y) && (y * _level.width + x == _exploded);
}

int Board::number(int x, int y) const {
	return valid(x, y) ? around(x, y, kMine) : 0;
}

void Board::place(int x, int y) {
	auto spots = std::vector<int>();
	for (auto index = 0; index != int(_cells.size()); ++index) {
		const auto cx = index % _level.width;
		const auto cy = index / _level.width;
		if (!Beside(cx, x) || !Beside(cy, y)) {
			spots.push_back(index);
		}
	}
	// A hand-made shuffle: the standard ones differ between libraries.
	auto generator = std::mt19937(_seed);
	const auto count = uint32_t(spots.size());
	const auto mines = uint32_t(_level.mines);
	for (auto index = uint32_t(0); index != mines; ++index) {
		const auto left = count - index;
		const auto pick = index + (uint32_t(generator()) % left);
		std::swap(spots[index], spots[pick]);
		_cells[spots[index]] |= kMine;
	}
}

void Board::reveal(int x, int y) {
	if (has(x, y, kMine)) {
		_exploded = y * _level.width + x;
		_state = State::Lost;
		return;
	}
	const auto stride = _level.width;
	auto queue = std::vector<int>{ y * stride + x };
	while (!queue.empty()) {
		const auto index = queue.back();
		queue.pop_back();
		if (_cells[index] & (kOpened | kFlag)) {
			continue;
		}
		_cells[index] |= kOpened;
		++_opened;
		const auto cx = index % stride;
		const auto cy = index / stride;
		if (around(cx, cy, kMine) > 0) {
			continue;
		}
		for (auto dy = -1; dy <= 1; ++dy) {
			for (auto dx = -1; dx <= 1; ++dx) {
				const auto next = index + dy * stride + dx;
				if (valid(cx + dx, cy + dy)) {
					queue.push_back(next);
				}
			}
		}
	}
	if (_opened == safeTotal()) {
		_state = State::Won;
	}
}

bool Board::open(int x, int y) {
	const auto over = (_state == State::Won) || (_state == State::Lost);
	if (over || !valid(x, y) || has(x, y, kOpened | kFlag)) {
		return false;
	}
	if (_state == State::Ready) {
		place(x, y);
		_state = State::Playing;
	}
	reveal(x, y);
	return true;
}

bool Board::toggleFlag(int x, int y) {
	const auto over = (_state == State::Won) || (_state == State::Lost);
	if (over || !valid(x, y) || has(x, y, kOpened)) {
		return false;
	}
	_cells[y * _level.width + x] ^= kFlag;
	_flags += has(x, y, kFlag) ? 1 : -1;
	return true;
}

bool Board::chord(int x, int y) {
	if (_state != State::Playing
		|| !has(x, y, kOpened)
		|| number(x, y) == 0
		|| number(x, y) != around(x, y, kFlag)) {
		return false;
	}
	auto changed = false;
	for (auto dy = -1; dy <= 1; ++dy) {
		for (auto dx = -1; dx <= 1; ++dx) {
			const auto playing = (_state == State::Playing);
			if (playing && open(x + dx, y + dy)) {
				changed = true;
			}
		}
	}
	return changed;
}

int Board::flagsLeft() const {
	return _level.mines - _flags;
}

int Board::openedCount() const {
	return _opened;
}

int Board::safeTotal() const {
	return _level.width * _level.height - _level.mines;
}

} // namespace WhiteFeatures::MiniGames::Mines
