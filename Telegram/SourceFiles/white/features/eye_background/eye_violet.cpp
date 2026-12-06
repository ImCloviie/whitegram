// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/eye_background/eye_violet.h"

#include <cmath>

namespace WhiteFeatures::EyeBackground {
namespace {

constexpr auto kSleep = crl::time(3000);
constexpr auto kLidTime = crl::time(420);
constexpr auto kLidEvery = crl::time(9000);
constexpr auto kLidGap = crl::time(4000);
constexpr auto kRest = crl::time(8000);
constexpr auto kTired = crl::time(25000);
constexpr auto kStayMin = crl::time(7000);
constexpr auto kStayMax = crl::time(22000);
constexpr auto kCalm = crl::time(3500);
constexpr auto kLoop = crl::time(34000);
constexpr auto kLoopInside = crl::time(22000);
constexpr auto kBreak = 1.3f;
constexpr auto kTiltCos = 0.9922f;
constexpr auto kTiltSin = 0.1247f;
constexpr auto kEyeHalf = 1.55f;
constexpr auto kIrisSize = 0.62f;
constexpr auto kIrisRing = 0.07f;
constexpr auto kLine = 0.09f;
constexpr auto kSkinWide = 2.3f;
constexpr auto kSkinTall = 1.6f;
constexpr auto kGround = 0.86f;
constexpr auto kSpires = 8;
constexpr auto kWhite = 0xF4F0FFU;
constexpr auto kLilac = 0x9669E1U;
constexpr auto kBright = 0xC8A8FFU;
// A space with a color: an empty cell that hides what is behind it.
constexpr auto kSolid = uint32(1);

[[nodiscard]] constexpr uint32 Glyph(char symbol) {
	for (auto i = 0; i != kGlyphSetSize; ++i) {
		if (kGlyphSet[i] == symbol) {
			return uint32(i);
		}
	}
	return 0;
}

template <size_t Size>
[[nodiscard]] constexpr auto Glyphs(const char (&symbols)[Size]) {
	auto result = std::array<uint32, Size - 1>();
	for (auto i = size_t(0); i != Size - 1; ++i) {
		result[i] = Glyph(symbols[i]);
	}
	return result;
}

constexpr auto kDense = Glyphs("#%@8");
constexpr auto kSkin = Glyphs(":;+*");
constexpr auto kBits = Glyphs("01");
constexpr auto kRain = Glyphs("0123456789@#$?=W");
constexpr auto kEdge = Glyph('#');
constexpr auto kLash = Glyph('@');
constexpr auto kDot = Glyph('.');
constexpr auto kPair = Glyph(':');
constexpr auto kStar = Glyph('*');
constexpr auto kBar = Glyph('|');
constexpr auto kLevel = Glyph('=');
constexpr auto kWave = Glyph('~');

[[nodiscard]] uint32 Hash(uint32 a, uint32 b) {
	auto value = a * 0x9E3779B1U + b * 0x85EBCA77U + 0x165667B1U;
	value ^= value >> 15;
	value *= 0x2C1B3C6DU;
	value ^= value >> 12;
	return value;
}

[[nodiscard]] float Part(uint32 hash) {
	return float(hash & 0xFFFFU) / 65536.f;
}

[[nodiscard]] uint32 Pack(uint32 glyph, uint32 color, float light) {
	const auto k = uint32(std::clamp(light, 0.f, 1.f) * 256.f);
	const auto red = (((color >> 16) & 0xFFU) * k) >> 8;
	const auto green = (((color >> 8) & 0xFFU) * k) >> 8;
	const auto blue = ((color & 0xFFU) * k) >> 8;
	return (glyph << 24) | (red << 16) | (green << 8) | blue;
}

[[nodiscard]] float Snap(float value, float steps) {
	return std::round(value * steps) / steps;
}

} // namespace

void Violet::resize(int columns, int rows, QSizeF cell, QSizeF half) {
	_columns = std::max(columns, 1);
	_rows = std::max(rows, 1);
	_cellWidth = float(cell.width());
	_cellHeight = float(cell.height());
	_halfWidth = float(half.width());
	_halfHeight = float(half.height());
	_reach = std::hypot(_halfWidth, _halfHeight);
}

bool Violet::advance(const Step &step) {
	const auto now = step.now;
	const auto dt = step.dt;
	const auto &sound = step.sound;
	const auto ease = [&](float &value, float to, float rate) {
		value += (to - value) * std::min(dt * rate, 1.f);
	};
	const auto was = _hole;
	const auto jump = sound.level - _slow;
	// Without sound levels the inner scene moves by its clock alone.
	const auto fake = !step.music && (_hole > 0.f);
	const auto band = [&](float heard, float speed) {
		return fake ? 0.5f + 0.5f * std::sin(_clock * speed) : heard;
	};
	ease(_level, sound.level, 12.f);
	ease(_slow, sound.level, 0.25f);
	ease(_bass, band(sound.bass, 1.7f), 14.f);
	ease(_mid, band(sound.mid, 2.3f), 12.f);
	ease(_high, band(sound.high, 3.1f), 16.f);
	_kick = sound.beat ? 1.f : std::max(_kick - dt * 4.f, 0.f);
	_glitch = (sound.beat && jump > 0.25f)
		? 1.f
		: (_glitch > 0.05f)
		? (_glitch - dt * 3.5f)
		: 0.f;

	if (!_heardAt || sound.level > 0.04f) {
		_heardAt = now;
	}
	if (_level > 0.3f) {
		_loudAt = now;
	}
	_music = step.music;
	_asleep = step.music && (now - _heardAt > kSleep);

	const auto wasInside = _inside;
	if (!step.music) {
		_inside = (now % kLoop) > kLoopInside;
	} else if (_asleep) {
		_inside = false;
	} else if (!_inside) {
		const auto rested = now - _leftAt;
		const auto drop = (rested > kRest)
			&& (_level > 0.6f)
			&& (_level > _slow * 1.5f + 0.12f)
			&& (_slow > 0.18f);
		_inside = drop || (rested > kTired && _slow > 0.55f);
	} else {
		const auto stayed = now - _enteredAt;
		const auto calm = (now - _loudAt > kCalm);
		_inside = (stayed < kStayMin) || (stayed < kStayMax && !calm);
	}
	if (_inside && !wasInside) {
		_enteredAt = now;
	} else if (wasInside && !_inside) {
		_leftAt = now;
	}
	const auto move = dt / kBreak;
	_hole = std::clamp(_hole + (_inside ? move : -move), 0.f, 1.f);
	_full = (was > 0.f);

	if (_hole > 0.f) {
		_clock += dt * (step.music ? (0.4f + 1.8f * _level) : 1.f);
		const auto sway = std::sin(_clock * 0.31f);
		const auto lift = std::sin(_clock * 0.47f + 1.f);
		_flyColumn = _columns * (0.5f + 0.3f * sway);
		_flyRow = _rows * (0.36f + 0.14f * lift);
		_flyWing = step.music
			? (1.f - 0.75f * _kick)
			: (0.3f + 0.7f * std::abs(std::sin(_clock * 5.f)));
	}
	if (_hole > 0.f && _hole < 1.f) {
		for (auto i = 0; i != int(_shards.size()); ++i) {
			const auto spread = Part(Hash(uint32(i), 7));
			const auto angle = i * 0.898f + 0.4f;
			const auto width = Part(Hash(uint32(i), 13));
			const auto away = _reach * _hole
				* (0.55f + 0.6f * spread);
			const auto turn = angle
				+ ((i % 2) ? _hole : -_hole)
				* (1.2f + 2.f * spread);
			_shards[i] = Shard{
				.x = std::cos(angle) * away,
				.y = std::sin(angle) * away,
				.turnCos = std::cos(turn),
				.turnSin = std::sin(turn),
				.scale = _reach * (0.1f + 0.1f * spread),
				.wide = 0.5f + 0.5f * width,
			};
		}
	}

	const auto bright = step.music
		&& (sound.high > 0.8f)
		&& (now - _blinkedAt > kLidGap);
	const auto due = (now - _blinkedAt > kLidEvery);
	if (!_blinkAt && !_asleep && (step.blink || bright || due)) {
		_blinkAt = _blinkedAt = now;
	}
	auto closed = 0.f;
	if (_blinkAt) {
		const auto part = float(now - _blinkAt) / float(kLidTime);
		if (part >= 1.f) {
			_blinkAt = 0;
		} else {
			closed = std::sin(part * 3.14159f);
		}
	}
	const auto open = _asleep
		? 0.f
		: (0.84f + 0.16f * _level - 0.14f * step.pulse);
	ease(_open, open, _asleep ? 2.5f : 7.f);
	ease(
		_pupil,
		0.3f + 0.09f * _kick + 0.05f * _bass - 0.1f * step.pulse,
		18.f);
	ease(_gazeX, float(step.look.x()) * 0.3f, 9.f);
	ease(_gazeY, float(step.look.y()) * 0.16f, 9.f);
	// The highs make single glyphs flicker; silence leaves them still.
	_sparkle = std::fmod(_sparkle + dt * 16.f * _high, 4096.f);

	const auto glow = Snap(0.72f + 0.28f * _level, 16.f);
	const auto look = Look{
		.lid = Snap(_open * (1.f - closed), 256.f),
		.gazeX = Snap(_gazeX, 256.f),
		.gazeY = Snap(_gazeY, 256.f),
		.pupil = Snap(_pupil, 256.f),
		.zoom = Snap(1.f + 0.035f * _kick + 0.02f * _bass, 256.f)
			* (1.f + 2.4f * _hole * _hole),
		.glow = step.music ? glow : 0.92f,
		.shine = Snap(_high, 8.f),
		.level = Snap(_level, 20.f),
		.sparkle = uint32(_sparkle),
	};
	const auto changed = (look != _shown)
		|| (_track != step.track)
		|| (_hole > 0.f)
		|| _full;
	_shown = look;
	_track = step.track;
	_busy = changed
		|| _blinkAt
		|| (_kick > 0.f)
		|| (_glitch > 0.f)
		|| (sound.level > 0.02f);
	return changed;
}

uint32 Violet::ink(int column, int row) const {
	const auto seed = Hash(uint32(column), uint32(row));
	const auto x = (column + 0.5f) * _cellWidth - _halfWidth;
	const auto y = (row + 0.5f) * _cellHeight - _halfHeight;
	if (_hole <= 0.f) {
		return eye(x, y, seed);
	} else if (_hole < 1.f) {
		if (const auto piece = shard(x, y, seed)) {
			return piece;
		}
		// The hole is a star that grows until it leaves the picture.
		const auto angle = std::atan2(y, x);
		const auto star = 0.74f
			+ 0.2f * std::sin(5.f * angle + 1.f)
			+ 0.06f * std::sin(11.f * angle);
		const auto grown = _hole * std::sqrt(_hole);
		const auto edge = _reach * 2.1f * grown * star;
		const auto distance = std::hypot(x, y);
		if (distance > edge) {
			return eye(x, y, seed);
		} else if (distance > edge - 0.07f) {
			return Pack(kEdge, kWhite, 1.f);
		}
	}
	return inside(column, row, seed);
}

uint32 Violet::shard(float x, float y, uint32 seed) const {
	for (const auto &piece : _shards) {
		const auto dx = (x - piece.x) / piece.scale;
		const auto dy = (y - piece.y) / piece.scale;
		if (std::abs(dx) > 1.6f || std::abs(dy) > 1.6f) {
			continue;
		}
		const auto u = dx * piece.turnCos + dy * piece.turnSin;
		const auto v = dy * piece.turnCos - dx * piece.turnSin;
		const auto edge = std::min(
			v + 0.5f,
			piece.wide * (1.f - v) / 1.5f - std::abs(u));
		if (edge < 0.f) {
			continue;
		}
		return (edge < 0.12f)
			? Pack(kEdge, kWhite, 1.f)
			: (seed % 7)
			? kSolid
			: Pack(kDot, kLilac, 0.8f);
	}
	return 0;
}

uint32 Violet::eye(float x, float y, uint32 seed) const {
	const auto &look = _shown;
	const auto tx = (x * kTiltCos + y * kTiltSin) / look.zoom;
	const auto ty = (y * kTiltCos - x * kTiltSin) / look.zoom;
	const auto skin = std::hypot(tx / kSkinWide, ty / kSkinTall);
	if (skin >= 1.f) {
		return 0;
	}
	const auto side = tx / kEyeHalf;
	const auto arch = (std::abs(side) < 1.f)
		? std::pow(1.f - side * side, 0.8f)
		: 0.f;
	if (arch <= 0.f) {
		// Beside the eye there is only skin.
	} else if (look.lid < 0.08f) {
		// A closed eye is one sagging lid line with lashes below.
		const auto below = ty - 0.22f * arch;
		const auto slot = (side + 1.f) * 7.5f;
		const auto gap = std::abs(slot - std::floor(slot) - 0.5f);
		const auto hang = (below > 0.f) && (below < 0.2f * arch);
		if (std::abs(below) < 0.05f) {
			return Pack(kLash, kWhite, look.glow);
		} else if (hang && gap < 0.14f) {
			return Pack(kBar, kBright, look.glow);
		}
	} else {
		const auto upper = -0.8f * look.lid * arch;
		const auto lower = 0.62f * look.lid * arch;
		const auto above = upper - kLine - ty;
		if (ty > upper && ty < lower) {
			return eyeball(tx, ty, upper, seed);
		} else if (above < 0.f && ty < lower + kLine) {
			return kSolid;
		} else if (above >= 0.f) {
			// Lashes lean away from the middle and end in points.
			const auto root = side / (1.f + 1.2f * above);
			const auto slot = (root + 1.f) * 5.5f;
			const auto index = std::floor(slot);
			const auto random = Part(Hash(uint32(index), 3));
			const auto length = (0.5f + 0.5f * look.lid)
				* (0.16f + 0.14f * random);
			const auto thin = 0.32f * (1.f - above / length);
			if (std::abs(slot - index - 0.5f) < thin) {
				return Pack(kLash, kWhite, look.glow);
			}
		}
	}
	const auto shade = 1.f - skin;
	return (Part(seed) < shade * 1.3f)
		? Pack(
			kSkin[std::min(int(shade * 5.f), 3)],
			kLilac,
			look.glow * (0.3f + 0.7f * shade))
		: 0;
}

uint32 Violet::eyeball(float tx, float ty, float upper, uint32 seed) const {
	const auto &look = _shown;
	const auto dx = tx - look.gazeX;
	const auto dy = ty - look.gazeY;
	const auto radius = std::hypot(dx, dy);
	const auto flick = (((seed >> 4) & 15) == (look.sparkle & 15))
		? Hash(seed, look.sparkle)
		: seed;
	const auto glyph = kDense[(flick >> 8) & 3];
	if (radius < look.pupil) {
		const auto size = look.pupil / 0.3f;
		const auto shine = size * (1.f + 0.6f * look.shine);
		const auto spot = [&](float x, float y, float reach) {
			const auto sx = dx - x * size;
			const auto sy = dy - y * size;
			return std::hypot(sx, sy) < reach * shine;
		};
		const auto big = spot(0.11f, -0.13f, 0.11f);
		return (big || spot(-0.12f, 0.1f, 0.05f))
			? Pack(glyph, kWhite, 1.f)
			: kSolid;
	} else if (radius < kIrisSize - kIrisRing) {
		const auto depth = (radius - look.pupil)
			/ (kIrisSize - kIrisRing - look.pupil);
		return Pack(
			kBits[(flick >> 8) & 1],
			kBright,
			look.glow * (0.55f + 0.45f * depth));
	} else if (radius < kIrisSize) {
		return kSolid;
	}
	return (ty - upper < 0.12f)
		? Pack(glyph, kBright, look.glow * 0.8f)
		: Pack(glyph, kWhite, look.glow);
}

uint32 Violet::inside(int column, int row, uint32 seed) const {
	const auto dx = std::abs(column - _flyColumn);
	const auto dy = row - _flyRow;
	if (dx < 12.f && std::abs(dy) < 6.f) {
		if (dx < 1.f && std::abs(dy) < 2.5f) {
			return Pack(kBar, kWhite, 1.f);
		}
		const auto wing = std::max(_flyWing, 0.1f);
		const auto upper = std::hypot(
			(dx - 1.f) / (9.f * wing),
			(dy + 2.f) / 3.5f);
		const auto lower = std::hypot(
			(dx - 1.f) / (6.f * wing),
			(dy - 2.f) / 2.5f);
		if (upper < 1.f || lower < 1.f) {
			return (seed % 3)
				? Pack(kStar, kBright, 1.f)
				: Pack(kPair, kWhite, 1.f);
		}
	}
	const auto u = (column + 0.5f) / _columns;
	const auto v = (row + 0.5f) / _rows;
	if (v >= kGround) {
		// Below the horizon the spires are mirrored as in water.
		const auto depth = (v - kGround) / (1.f - kGround);
		const auto mirror = spire(
			u,
			kGround - (v - kGround) * 2.f,
			seed,
			0.5f * (1.f - depth));
		return (v - kGround < 1.f / _rows)
			? Pack(kLevel, kWhite, 1.f)
			: (mirror > kSolid)
			? mirror
			: (Part(seed) < 0.1f + 0.3f * _bass * (1.f - depth))
			? Pack(kWave, kLilac, 0.6f)
			: 0;
	} else if (const auto solid = spire(u, v, seed, 1.f)) {
		return solid;
	}
	const auto lane = Hash(uint32(column), 77);
	if (lane % 6) {
		return 0;
	}
	const auto speed = 6.f + float((lane >> 8) % 14);
	const auto length = 6 + int((lane >> 16) % 18);
	const auto period = _rows + length + int((lane >> 4) % 20);
	const auto start = float((lane >> 12) & 0xFFU);
	const auto head = int(_clock * speed + start) % period;
	const auto tail = head - row;
	if (tail < 0 || tail >= length) {
		return 0;
	}
	const auto glyph = kRain[(seed >> 8) & 15];
	return !tail
		? Pack(glyph, kWhite, 1.f)
		: Pack(
			glyph,
			((lane / 6) % 7) ? kLilac : kWhite,
			1.f - float(tail * 4 / length) / 4.f);
}

// The bass stands in the middle, the highs at the edges.
uint32 Violet::spire(float u, float v, uint32 seed, float light) const {
	const auto slot = std::clamp(int(u * kSpires), 0, kSpires - 1);
	const auto edge = std::abs(slot * 2 + 1 - kSpires) / 2;
	const auto band = !edge
		? _bass
		: (edge == 1)
		? _mid
		: (edge == 2)
		? (_mid + _high) / 2.f
		: _high;
	const auto mark = Hash(uint32(slot), 31);
	const auto center = (slot + 0.3f + 0.4f * Part(mark)) / kSpires;
	const auto tall = (0.3f + 0.3f * Part(mark >> 8))
		* (1.f - 0.12f * edge)
		* (0.35f + 0.65f * band);
	const auto top = kGround - tall;
	if (v <= top || v >= kGround) {
		return 0;
	}
	const auto wide = (0.022f + 0.02f * Part(mark >> 16))
		* std::pow((v - top) / tall, 0.7f);
	const auto rim = std::abs(u - center) / wide;
	if (rim >= 1.f) {
		return 0;
	}
	const auto shimmer = Hash(seed, uint32(_clock * 6.f));
	return (Part(shimmer) >= 0.2f + 0.8f * rim * rim)
		? kSolid
		: Pack(
			kBits[(shimmer >> 16) & 1],
			(rim > 0.7f) ? kWhite : kBright,
			light * (0.5f + 0.5f * rim));
}

QRect Violet::live() const {
	if (_hole > 0.f || _full) {
		return QRect(0, 0, _columns, _rows);
	}
	// The beat zooms the eye a little: keep a margin around the skin.
	const auto wide = kSkinWide * 1.08f;
	const auto tall = kSkinTall * 1.08f;
	const auto left = std::max(int((_halfWidth - wide) / _cellWidth), 0);
	const auto top = std::max(int((_halfHeight - tall) / _cellHeight), 0);
	const auto right = std::min(
		int((_halfWidth + wide) / _cellWidth) + 1,
		_columns);
	const auto bottom = std::min(
		int((_halfHeight + tall) / _cellHeight) + 1,
		_rows);
	return QRect(left, top, right - left, bottom - top);
}

std::vector<Tag> Violet::tags() const {
	auto result = std::vector<Tag>();
	const auto column = [&](float x) {
		return int((x + _halfWidth) / _cellWidth);
	};
	const auto row = [&](float y) {
		return int((y + _halfHeight) / _cellHeight);
	};
	if (_hole >= 0.5f) {
		const auto x = int(_flyColumn);
		const auto y = int(_flyRow);
		result.push_back({
			u"MOTH %1:%2"_q.arg(x).arg(y),
			QPoint(x + 12, y - 4),
		});
	} else if (_asleep && _shown.lid < 0.08f) {
		result.push_back({
			u"NO SIGNAL - RESTING"_q,
			QPoint(column(0.5f), row(0.62f)),
			true,
		});
	} else {
		const auto pupil = _shown.pupil / kIrisSize;
		auto text = u"IRIS %1"_q.arg(pupil, 0, 'f', 2);
		if (_music) {
			text += u"  GAIN %1"_q.arg(_shown.level, 0, 'f', 2);
		}
		const auto cell = QPoint(column(0.75f), row(-1.25f));
		result.push_back({ text, cell });
	}
	if (!_track.isEmpty()) {
		const auto cell = QPoint(column(-2.2f), row(1.4f));
		result.push_back({ _track, cell });
	}
	return result;
}

} // namespace WhiteFeatures::EyeBackground
