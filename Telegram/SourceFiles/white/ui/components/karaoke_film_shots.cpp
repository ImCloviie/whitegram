/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/ui/components/karaoke_film_shots.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace WhiteUi {
namespace {

using Canvas = KaraokeFilmCanvas;
using Color = KaraokeFilmColor;

class Random final {
public:
	explicit Random(std::uint32_t seed) : _state(seed) {
	}

	[[nodiscard]] float next() {
		_state += 0x6D2B79F5u;
		auto t = (_state ^ (_state >> 15)) * (1u | _state);
		t = (t + (t ^ (t >> 7)) * (61u | t)) ^ t;
		return float((t ^ (t >> 14)) >> 8) / 16777216.f;
	}
	[[nodiscard]] float range(float from, float till) {
		return from + next() * (till - from);
	}
	[[nodiscard]] float side() {
		return (next() < 0.5f) ? -1.f : 1.f;
	}

private:
	std::uint32_t _state = 0;

};

[[nodiscard]] int Floor(float value) {
	const auto result = int(value);
	return result - ((value < float(result)) ? 1 : 0);
}

[[nodiscard]] float Mod(float a, float b) {
	return a - float(Floor(a / b)) * b;
}

[[nodiscard]] float Step(float from, float till, float value) {
	const auto t = std::clamp((value - from) / (till - from), 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}

// A cheap exp(-value), zero distance gives one.
[[nodiscard]] float Fade(float value) {
	const auto x = std::max(value, 0.f);
	return 1.f / (1.f + x + 0.48f * x * x + 0.235f * x * x * x);
}

// Two distances to a shape joined without a corner.
[[nodiscard]] float Join(float a, float b, float soft) {
	const auto h = std::clamp(0.5f + 0.5f * (b - a) / soft, 0.f, 1.f);
	return b + (a - b) * h - soft * h * (1.f - h);
}

class Noise final {
public:
	Noise() : _table(KaraokeFilmNoise()) {
	}

	[[nodiscard]] float operator()(float x, float y) const {
		const auto xi = Floor(x), yi = Floor(y);
		auto fx = x - float(xi), fy = y - float(yi);
		fx = fx * fx * (3.f - 2.f * fx);
		fy = fy * fy * (3.f - 2.f * fy);
		const auto x0 = xi & 255, x1 = (xi + 1) & 255;
		const auto y0 = (yi & 255) << 8, y1 = ((yi + 1) & 255) << 8;
		const auto a = _table[x0 + y0], b = _table[x1 + y0];
		const auto c = _table[x0 + y1], d = _table[x1 + y1];
		const auto top = a + (b - a) * fx;
		return top + (c + (d - c) * fx - top) * fy;
	}
	[[nodiscard]] float layers(float x, float y) const {
		return (*this)(x, y) * 0.52f
			+ (*this)(x * 2.03f + 17.f, y * 2.03f + 5.f) * 0.28f
			+ (*this)(x * 4.1f + 3.f, y * 4.1f + 11.f) * 0.2f;
	}
	[[nodiscard]] float hash(int a, int b = 0) const {
		return _table[(a * 37 + b * 4099 + (a ^ b) * 131) & (kKaraokeFilmNoiseSize - 1)];
	}

private:
	const float *_table = nullptr;

};

void Mix(Color &to, Color with, float part) {
	to.r += (with.r - to.r) * part;
	to.g += (with.g - to.g) * part;
	to.b += (with.b - to.b) * part;
}

void Add(Color &to, Color light, float part) {
	to.r += light.r * part;
	to.g += light.g * part;
	to.b += light.b * part;
}

[[nodiscard]] Color Grey(float value, float r = 1.f, float g = 1.f, float b = 1.f) {
	return { value * r, value * g, value * b };
}

// Calls back with the picture coordinates: the height is one, zero is the middle.
template <typename Method>
void ForEach(Canvas &out, Method &&method) {
	const auto aspect = float(out.width) / float(out.height);
	auto i = 0;
	for (auto y = 0; y != out.height; ++y) {
		for (auto x = 0; x != out.width; ++x, ++i) {
			method(
				out.pixels[i],
				float(x) / float(out.height) - aspect / 2.f,
				float(y) / float(out.height) - 0.5f);
		}
	}
}

// An ellipse in the same coordinates, the method gets the place inside it from -1 to 1.
template <typename Method>
void ForEachIn(Canvas &out, float cx, float cy, float rx, float ry, Method &&method) {
	const auto size = float(out.height);
	const auto left = cx + float(out.width) / size / 2.f;
	const auto top = cy + 0.5f;
	const auto x0 = std::max(0, Floor((left - rx) * size));
	const auto x1 = std::min(out.width - 1, Floor((left + rx) * size) + 1);
	const auto y0 = std::max(0, Floor((top - ry) * size));
	const auto y1 = std::min(out.height - 1, Floor((top + ry) * size) + 1);
	for (auto y = y0; y <= y1; ++y) {
		for (auto x = x0; x <= x1; ++x) {
			const auto dx = (float(x) / size - left) / rx;
			const auto dy = (float(y) / size - top) / ry;
			if (dx * dx + dy * dy < 1.f) {
				method(out.pixels[y * out.width + x], dx, dy);
			}
		}
	}
}

// A lamp out of focus: a flat disc, brighter at its rim.
void PaintLamp(Canvas &out, float x, float y, float radius, Color color, float power) {
	ForEachIn(out, x, y, radius, radius, [&](Color &to, float dx, float dy) {
		const auto d = dx * dx + dy * dy;
		Add(to, color, power * Step(1.f, 0.74f, d) * (0.62f + 0.38f * d));
	});
}

void PaintGlow(Canvas &out, float x, float y, float rx, float ry, Color color, float power) {
	ForEachIn(out, x, y, rx, ry, [&](Color &to, float dx, float dy) {
		const auto k = 1.f - std::sqrt(dx * dx + dy * dy);
		Add(to, color, power * k * k);
	});
}

// The camera rides the train along a lit platform.
void PaintRails(Canvas &out, Random random, float t) {
	const auto noise = Noise();
	const auto side = random.side();
	const auto tilt = random.range(-0.26f, -0.06f);
	const auto way = random.range(6.f, 11.f) * t + random.range(0.f, 90.f);
	const auto level = random.range(-0.1f, 0.f);
	const auto camera = random.range(-0.5f, 0.2f);
	const auto wall = random.range(3.4f, 4.6f);
	const auto gap = random.range(2.8f, 4.4f);
	const auto jx = (noise(t * 2.1f, 3.f) - 0.5f) * 0.03f;
	const auto jy = (noise(t * 2.7f, 9.f) - 0.5f) * 0.025f;
	const auto roll = tilt + (noise(t * 0.5f, 21.f) - 0.5f) * 0.06f;
	const auto cr = std::cos(roll) * 1.15f, sr = std::sin(roll) * 1.15f;
	const auto flicker = 0.9f + 0.2f * noise(t * 7.f, 2.f);
	constexpr auto kEye = 1.7f, kDeck = 0.95f, kRoof = 3.9f;
	ForEach(out, [&](Color &to, float x, float y) {
		const auto px = x * side + jx, py = y + jy;
		const auto u = px * cr - py * sr, v = px * sr + py * cr - level;
		auto z = 400.f;
		const auto sky = 0.05f + 0.1f * noise.layers(u * 2.f + way * 0.004f, v * 4.f + 3.f) * Step(0.25f, -0.5f, v);
		to = Grey(sky, 0.7f, 0.85f, 1.3f);
		if (u < -0.01f) {
			const auto zt = -5.5f / u, yt = kEye - v * zt, along = zt + way;
			if (yt > 0.f && yt < 6.4f && yt < 2.6f + 3.8f * noise.layers(along * 0.35f, 4.f)) {
				z = zt;
				to = Grey(0.02f + 0.09f * noise.layers(along * 1.4f, yt * 1.4f) * Fade(zt / 22.f), 1.f, 1.05f, 0.95f);
			}
			const auto zp = -2.9f / u, pole = Mod(zp + way, 16.f);
			if (zp < z && kEye - v * zp > 0.f && pole < 0.35f) {
				z = zp;
				to = Grey(0.015f + ((pole < 0.12f) ? 0.2f * Fade(zp / 6.f) : 0.f));
			}
		}
		if (u > 0.01f) {
			const auto zw = wall / u, yw = kEye - v * zw;
			if (yw > kDeck && yw < kRoof) {
				const auto along = zw + way, place = Mod(along, gap);
				const auto lit = (noise.hash(Floor(along / gap)) > 0.25f) ? 1.f : 0.12f;
				const auto window = Step(0.35f, 0.5f, place)
					* Step(gap - 0.45f, gap - 0.6f, place)
					* Step(1.6f, 1.75f, yw)
					* Step(3.1f, 2.95f, yw);
				const auto bar = 1.f - 0.75f * Step(0.07f, 0.03f, std::abs(yw - 2.55f));
				const auto glow = (window > 0.f)
					? window * lit * bar * (0.6f + 0.9f * noise(along * 1.3f, yw * 2.f)) * 2.4f
					: 0.f;
				const auto brick = 0.05f + 0.08f * noise.layers(along * 2.f, yw * 3.f);
				const auto away = Fade(zw / 34.f);
				z = zw;
				to = { (brick + glow) * away, (brick * 0.9f + glow * 0.76f) * away, (brick * 0.8f + glow * 0.45f) * away };
			}
			if (v < -0.005f) {
				const auto zc = (kRoof - kEye) / -v, xc = u * zc;
				if (zc < z && xc > 1.7f && xc < wall + 0.3f) {
					const auto rib = Step(0.2f, 0.32f, std::abs(Mod(zc + way, 0.7f) - 0.35f));
					const auto place = Mod(zc + way, 7.f) - 3.5f;
					const auto lamp = Fade(place * place * 0.8f);
					const auto c = 0.05f + rib * 0.28f * (0.3f + lamp) + lamp * 0.35f + ((xc < 1.95f) ? 0.35f : 0.f);
					z = zc;
					to = Grey(c * Fade(zc / 20.f), 1.f, 0.92f, 0.78f);
				}
			}
		}
		if (v > 0.004f) {
			const auto zg = kEye / v, xg = u * zg + camera;
			if (zg < z) {
				const auto along = zg + way, close = Fade(zg * 0.1f);
				const auto stone = 0.5f + (noise.layers(xg * 6.f, along * 2.2f) - 0.5f) * 1.3f * close;
				auto c = stone * (Fade(xg * xg * 0.16f) * Fade(zg / 11.f) * 0.75f + 0.05f) * 1.05f;
				if (std::abs(xg) < 1.35f) {
					c *= 0.75f + 0.6f * Step(0.12f, 0.2f, std::abs(Mod(along, 0.66f) - 0.33f)) * close;
				}
				const auto wide = 0.045f + zg * 0.0016f;
				const auto rail = Step(wide * 1.6f, wide * 0.6f, std::abs(std::abs(xg) - 0.76f));
				if (rail > 0.f) {
					c += rail * (0.3f + 1.9f * noise(along * 0.22f, (xg > 0.f) ? 5.f : 8.f)) * Fade(zg / 40.f);
				}
				z = zg;
				to = Grey(c, 1.f, 0.93f, 0.84f);
			}
			const auto zd = (kEye - kDeck) / v, xd = u * zd;
			if (u > 0.f && xd > 1.75f && xd < wall && zd <= z + 4.f) {
				const auto along = zd + way, place = Mod(along, 7.f) - 3.5f;
				auto c = (0.16f + 0.55f * Fade(place * place * 0.35f)) * (0.6f + 0.8f * noise.layers(xd * 3.f, along * 2.f));
				c += (xd < 1.98f) ? 0.85f : 0.f;
				to = Grey(c * Fade(zd / 26.f), 1.f, 0.9f, 0.72f);
			} else if (u > 0.f && xg > 2.f && xd <= 1.75f) {
				to = Grey(0.25f, to.r, to.g, to.b);
			}
		}
		const auto q = u * u + v * v;
		const auto end = Fade(q * 900.f) * 2.2f
			+ Fade(std::sqrt(q) * 9.f) * 0.34f
			+ Fade(u * u * 7.f + v * v * 900.f) * 0.12f;
		Add(to, { 1.f, 0.9f, 0.75f }, end * flicker);
	});
}

// Somebody at the window of a carriage, the land runs past.
void PaintCarriage(Canvas &out, Random random, float t) {
	const auto noise = Noise();
	const auto side = random.side();
	const auto way = random.range(0.f, 200.f) + t * random.range(0.8f, 1.5f);
	const auto night = random.next() < 0.4f;
	const auto first = random.range(-0.62f, -0.42f);
	const auto lean = random.range(0.f, 0.05f);
	const auto zoom = random.range(0.92f, 1.17f);
	const auto shelf = random.range(-0.12f, -0.07f);
	const auto jx = (noise(t * 1.7f, 3.f) - 0.5f) * 0.02f;
	const auto jy = (noise(t * 4.5f, 9.f) - 0.5f) * 0.014f + (noise(t * 0.8f, 1.f) - 0.5f) * 0.02f;
	const auto passed = (Mod(way * 1.6f, 3.1f) - 1.5f) * 2.4f;
	const auto day = (night ? 0.62f : 1.5f) * (1.f - 0.3f * Fade(passed * passed));
	const auto breath = std::sin(t * 1.3f) * 0.004f;
	const auto land = [&](float wx, float h, float nearby, float gx) {
		const auto cloud = noise.layers(wx * 1.2f + way * 0.05f, h * 5.f + 2.f);
		auto result = Grey(day * (0.95f - 0.55f * Step(-0.25f, 0.2f, h) + 0.35f * (cloud - 0.5f)), 0.86f, 0.93f, 1.05f);
		if (h > 0.06f - 0.13f * noise.layers(wx * 1.1f + way * 0.35f, 7.f)) {
			result = Grey(0.34f * day, 0.85f, 0.95f, 1.f);
		}
		const auto wood = noise.layers(wx * 2.9f + way * 1.5f, 12.f);
		const auto tree = 0.15f
			- 0.24f * wood * std::sqrt(std::sqrt(wood))
			- 0.11f * noise(wx * 13.f + way * 6.7f, 3.f)
			- 0.04f * noise(wx * 34.f + way * 17.6f, 8.f);
		if (h > tree) {
			result = Grey(day * (0.07f + 0.1f * noise.layers(wx * 5.f + way * 3.3f, h * 9.f)), 1.f, 1.06f, 0.95f);
		}
		if (h > 0.17f) {
			result = Grey(day * (0.06f + 0.22f * noise.layers(wx * 0.8f + way * 7.f, h * 26.f)), 1.f, 1.f, 0.95f);
		}
		if (night) {
			const auto cell = wx * 2.1f + way * 1.1f;
			const auto q = noise.hash(Floor(cell), 3);
			const auto lx = (cell - float(Floor(cell)) - 0.5f) / 2.1f, ly = h + 0.02f + q * 0.12f;
			if (q > 0.35f) {
				Add(result, { 1.f, 0.78f, 0.45f }, Fade((lx * lx * 0.12f + ly * ly) * 2600.f) * 4.f
					+ Fade((lx * lx * 0.3f + ly * ly) * 160.f) * 0.35f);
			}
		}
		const auto post = std::abs(Mod(wx + way * 1.6f, 3.1f) - 1.5f) < 0.05f;
		const auto frame = Step(0.016f, 0.008f, std::abs(h - shelf));
		const auto rim = Step(-0.03f, 0.f, nearby);
		const auto dark = (post ? 0.2f : 1.f) * (1.f - 0.92f * frame) * (1.f - 0.6f * rim);
		const auto glare = 0.07f * Step(0.1f, 0.f, std::abs(gx - h * 0.5f - 0.08f)) * day;
		return Color{ result.r * dark + glare, result.g * dark + glare, result.b * dark + glare };
	};
	ForEach(out, [&](Color &to, float x, float y) {
		const auto px = (x * side + jx) * zoom, py = (y + jy) * zoom;
		const auto deep = 1.f / std::max(1.f - px * 0.32f, 0.2f);
		const auto wx = px * deep * 1.05f, wy = (py + 0.02f) * deep;
		auto nearby = 9.f, gx = 0.f;
		for (auto k = -1; k != 3; ++k) {
			const auto cx = first + float(k) * 0.92f;
			const auto dx = std::abs(wx - cx) - 0.3f, dy = std::abs(wy + 0.06f) - 0.25f;
			const auto ox = std::max(dx, 0.f), oy = std::max(dy, 0.f);
			const auto d = std::sqrt(ox * ox + oy * oy) + std::min(std::max(dx, dy), 0.f) - 0.06f;
			if (d < nearby) {
				nearby = d;
				gx = wx - cx;
			}
		}
		if (nearby < 0.f) {
			to = land(wx, wy + 0.06f, nearby, gx);
		} else {
			const auto below = (wy > 0.325f) ? 0.35f : 1.f;
			const auto c = 0.028f + 0.03f * noise.layers(wx * 3.f, wy * 3.f)
				+ Fade(nearby * 10.f) * 0.34f * day * (0.6f + 0.5f * Step(0.1f, 0.3f, wy)) * below
				+ ((wy > 0.29f && wy < 0.325f) ? 0.28f * day : 0.f);
			to = Grey(c, 1.f, 0.97f, 0.95f);
		}
		const auto hx = px - (0.19f + lean), hy = py - (0.01f + breath);
		const auto ax = hx * 0.976f + hy * 0.218f, ay = hy * 0.976f - hx * 0.218f;
		const auto oval = [&](float cx, float cy, float rx, float ry) {
			const auto dx = (ax - cx) / rx, dy = (ay - cy) / ry;
			return (std::sqrt(dx * dx + dy * dy) - 1.f) * rx;
		};
		const auto nx = ax + 0.092f, ny = ay - 0.02f;
		const auto nose = std::sqrt(nx * nx + ny * ny) - 0.008f;
		const auto neck = std::max({ std::abs(hx - 0.04f) - 0.042f, 0.04f - hy, hy - 0.26f });
		const auto slope = std::abs(hx - 0.06f) / 0.27f;
		const auto chest = std::max(0.2f + slope * slope * 0.11f - hy, std::abs(hx - 0.06f) - 0.3f);
		const auto face = Join(Join(oval(0.012f, -0.03f, 0.098f, 0.104f), oval(-0.018f, 0.04f, 0.072f, 0.078f), 0.03f), nose, 0.03f);
		const auto head = Join(Join(Join(face, oval(0.062f, 0.07f, 0.07f, 0.16f), 0.02f), neck, 0.035f), chest, 0.06f);
		const auto cover = Step(0.004f, -0.004f, head);
		if (cover > 0.f) {
			const auto lit = Step(0.02f, -0.1f, hx) * Step(-0.034f, -0.002f, head) * Step(0.42f, 0.f, hy);
			Mix(to, Grey(0.014f + lit * 0.3f * day, 1.f, 0.95f, 0.92f), cover);
		}
	});
}

// A night street, with wet glass in front of it when it rains.
void PaintStreet(Canvas &out, Random random, float t, bool wet) {
	static constexpr auto kTones = std::array{
		Color{ 1.f, 0.72f, 0.4f },
		Color{ 1.f, 0.5f, 0.3f },
		Color{ 0.65f, 0.8f, 1.f },
		Color{ 1.f, 0.9f, 0.75f },
		Color{ 1.f, 0.28f, 0.3f },
		Color{ 0.4f, 0.75f, 1.f },
	};
	const auto noise = Noise();
	const auto pan = wet ? 0.f : t * random.range(0.02f, 0.045f) * random.side();
	const auto shift = random.range(0.f, 50.f) + pan;
	const auto jx = (noise(t * 0.7f, 3.f) - 0.5f) * 0.04f;
	const auto jy = (noise(t * 0.9f, 9.f) - 0.5f) * 0.03f;
	const auto tall = wet ? 0.34f : 0.46f;
	ForEach(out, [&](Color &to, float x, float y) {
		const auto u = x + jx, v = y + jy, s = u + shift;
		const auto cell = Floor(s * 5.f);
		auto c = 0.05f + 0.1f * Step(0.1f, -0.5f, v);
		auto warm = 0.f;
		if (v > -0.02f - tall * (1.f - noise.hash(cell, 1) * 0.9f) && v < 0.1f) {
			c = 0.028f;
			const auto wx = Mod(s * 30.f, 1.f), wy = Mod(v * 26.f, 1.f);
			const auto q = noise.hash(Floor(s * 30.f), Floor(v * 26.f));
			const auto limit = wet ? 0.8f : 0.66f;
			if (wx > 0.2f && wx < 0.6f + noise.hash(cell, 2) * 0.4f && wy > 0.35f && wy < 0.8f && q > limit) {
				c = 0.14f + (q - limit) * 3.f;
				warm = 0.3f;
			}
		}
		if (v >= 0.1f) {
			c = 0.045f + 0.05f * noise.layers(u * 5.f, v * 24.f + t * 0.4f);
		}
		to = Grey(c, 0.95f + warm, 0.95f + warm * 0.4f, 1.15f - warm);
	});
	const auto mirror = [&](float x, float y, float rx, float ry, Color color, float power) {
		const auto size = float(out.height);
		ForEachIn(out, x - jx, y - jy, rx, ry, [&](Color &to, float dx, float dy) {
			Add(to, color, power
				* (1.f - std::sqrt(dx * dx + dy * dy))
				* (0.5f + 0.7f * noise(dx * rx * size * 0.25f, dy * ry * size * 0.6f + t * 5.f)));
		});
	};
	for (auto i = 0; i != 26; ++i) {
		const auto deep = random.next();
		const auto x = Mod(random.range(-1.f, 1.f) - pan * (1.6f - deep) + 1.1f, 2.2f) - 1.1f;
		const auto y = random.range(-0.28f, 0.06f);
		const auto radius = 0.018f + (1.f - deep) * 0.05f;
		const auto phase = random.range(0.f, 9.f);
		const auto power = random.range(0.35f, 1.25f) * (0.82f + 0.18f * noise(t * 3.f + phase, phase));
		const auto &color = kTones[int(random.next() * 5.99f)];
		PaintLamp(out, x - jx, y - jy, radius, color, power);
		mirror(x, 0.14f + (0.1f - y) * 0.55f, radius * 0.9f, radius * 3.f, color, power * 0.55f);
	}
	for (auto i = 0; i != 5; ++i) {
		const auto toward = random.next() < 0.5f;
		const auto speed = random.range(0.1f, 0.26f) * (toward ? -1.f : 1.f);
		const auto x = Mod(random.range(0.f, 3.f) + speed * t - pan, 3.f) - 1.5f;
		const auto y = random.range(0.12f, 0.18f);
		const auto color = toward ? Color{ 1.f, 0.16f, 0.14f } : Color{ 1.f, 0.92f, 0.8f };
		for (const auto k : { -0.032f, 0.032f }) {
			PaintLamp(out, x + k - jx, y - jy, 0.032f, color, toward ? 0.9f : 1.5f);
			mirror(x + k, y + 0.13f, 0.026f, 0.11f, color, 0.8f);
		}
	}
	if (!wet) {
		return;
	}
	thread_local auto away = std::vector<Color>();
	away = out.pixels;
	const auto drop = [&](float cx, float cy, float radius, float part) {
		const auto size = float(out.height);
		const auto left = cx * size + float(out.width) / 2.f;
		ForEachIn(out, cx, cy, radius, radius * 1.25f, [&](Color &to, float dx, float dy) {
			// A drop shows the street upside down and wider.
			const auto d = dx * dx + dy * dy;
			const auto sx = std::clamp(int(left - dx * 0.26f * size), 0, out.width - 1);
			const auto sy = std::clamp(int((0.5f - dy * 0.33f) * size), 0, out.height - 1);
			const auto &from = away[sy * out.width + sx];
			const auto shade = 1.5f - 1.15f * d * ((dy < 0.f) ? 1.f : 0.2f);
			const auto edge = (dy > 0.2f) ? 0.16f * d : 0.02f;
			Mix(to, { from.r * shade + edge, from.g * shade + edge, from.b * shade + edge }, Step(1.f, 0.6f, d) * part);
		});
	};
	for (auto i = 0; i != 190; ++i) {
		const auto x = random.range(-0.95f, 0.95f), y = random.range(-0.5f, 0.5f);
		const auto size = random.next();
		const auto phase = random.range(0.f, 40.f), life = random.range(5.f, 14.f);
		const auto age = Mod(t + phase, life) / life;
		const auto radius = (1.3f + size * size * size * 6.5f) / 180.f * Step(0.f, 0.12f, age);
		if (radius > 0.002f) {
			drop(x, y, radius, Step(1.f, 0.8f, age));
		}
	}
	for (auto i = 0; i != 11; ++i) {
		const auto x = random.range(-0.9f, 0.9f), bend = random.range(0.f, 9.f);
		const auto start = random.next(), speed = random.range(0.07f, 0.19f);
		const auto age = Mod(start + t * speed, 1.25f);
		const auto radius = random.range(3.f, 5.6f) / 180.f;
		const auto y = (age + std::sin(age * 24.f + bend) * 0.012f) * 1.17f - 0.58f;
		for (auto k = 8; k >= 0; --k) {
			const auto up = y - float(k) * 7.f / 180.f;
			drop(
				x + std::sin(up * 10.8f + bend) * 0.011f,
				up,
				k ? radius * (0.62f - float(k) * 0.055f) : radius,
				k ? 0.85f : 1.f);
		}
	}
}

void PaintSea(Canvas &out, Random random, float t) {
	const auto noise = Noise();
	const auto level = random.range(-0.14f, 0.02f);
	const auto sunX = random.range(-0.5f, 0.5f), sunUp = random.range(0.05f, 0.2f);
	const auto shift = random.range(0.f, 90.f);
	const auto drift = random.range(0.05f, 0.12f) * random.side() * t;
	const auto roll = std::sin(t * 0.43f) * 0.025f;
	const auto heave = std::sin(t * 0.61f) * 0.014f;
	ForEach(out, [&](Color &to, float x, float y) {
		const auto h = level - (y + x * roll + heave);
		const auto dx = x - sunX;
		if (h > 0.f) {
			const auto away = 1.f / (h + 0.09f), dy = h - sunUp;
			const auto cloud = Step(0.42f, 0.78f, noise.layers(x * away * 0.55f + shift + drift, away * 0.8f));
			const auto d = std::sqrt(dx * dx + dy * dy);
			const auto c = (0.09f + 0.3f * Fade(h * 3.2f)) * (1.f - cloud * 0.4f)
				+ cloud * (0.05f + 0.5f * Fade(d * 4.f))
				+ Fade(d * 6.5f) * 0.8f
				+ Step(0.054f, 0.044f, d) * 1.8f * (1.f - cloud * 0.8f);
			to = Grey(c, 1.06f, 0.93f, 0.92f);
			to.b += 0.03f;
			return;
		}
		const auto z = 0.22f / (0.012f - h), wx = x * z;
		const auto detail = Fade(z * 0.1f);
		const auto wz = z * 8.f + t * 1.2f;
		const auto swell = noise(wx * 1.7f + shift, z * 3.1f + t * 0.6f);
		const auto chop = noise.layers(wx * 5.f + swell + t * 0.2f, wz);
		const auto slope = noise.layers(wx * 5.f + swell + t * 0.2f, wz + 0.4f) - chop;
		const auto facing = std::clamp(0.35f + slope * 2.6f + (swell - 0.5f) * 0.7f, 0.f, 1.f);
		const auto across = dx / (0.07f - h * 0.6f);
		const auto glint = Step(0.45f, 0.9f, facing) * 2.4f * detail + 0.45f * (1.f - detail);
		const auto crest = Step(0.62f, 0.78f, chop) * Step(0.4f, 0.7f, swell) * noise(wx * 60.f, z * 70.f) * detail;
		const auto c = 0.03f
			+ facing * facing * (0.1f + 0.24f * detail)
			+ Fade(-h * 11.f) * 0.14f
			+ Fade(across * across * 0.8f) * glint
			+ crest * 0.4f;
		to = Grey(c, 0.84f, 0.98f, 1.08f);
	});
}

// A path between trees, the camera walks it.
void PaintForest(Canvas &out, Random random, float t, bool winter) {
	const auto noise = Noise();
	const auto lightX = random.range(-0.3f, 0.3f);
	const auto camera = random.range(-0.3f, 0.3f);
	const auto way = random.range(0.f, 60.f) + t * random.range(0.7f, 1.2f);
	const auto level = random.range(-0.06f, 0.05f) + std::sin(t * 3.1f) * 0.004f;
	const auto sway = std::sin(t * 1.55f) * 0.05f;
	constexpr auto kGap = 1.5f, kEye = 1.6f;
	constexpr auto kLayers = 9;
	const auto base = Floor(way / kGap);
	const auto passed = way - float(base) * kGap;
	ForEach(out, [&](Color &to, float u, float y) {
		const auto v = y - level;
		const auto lx = u - lightX, ly = (v + 0.1f) * 1.2f;
		const auto glow = Fade(std::sqrt(lx * lx + ly * ly) * 3.4f);
		const auto ray = noise(lx * 5.f / (v + 0.8f) + 40.f, t * 0.12f);
		const auto fog = winter
			? 0.3f + 0.75f * glow
			: 0.07f + glow * (0.5f + 1.2f * ray);
		auto c = fog, green = 0.f;
		if (v > 0.012f) {
			const auto z = kEye / v, gx = u * z + camera + sway, along = z + way;
			const auto path = Step(0.95f, 0.45f, std::abs(gx + noise(along * 0.3f, 6.f) - 0.5f));
			const auto rough = noise.layers(gx * 2.4f, along * 2.4f);
			const auto ground = winter
				? 0.6f + 0.35f * rough - path * 0.16f
				: (0.05f + 0.24f * rough) * (1.f + path * 0.9f);
			const auto close = Fade(z * 0.13f);
			c = ground * (0.35f + glow * 1.2f) * close + fog * (1.f - close);
			green = close * 0.4f;
		}
		for (auto k = 0; k != kLayers; ++k) {
			const auto z = float(k + 1) * kGap - passed;
			const auto height = kEye - v * z;
			if (z < 0.4f || height < 0.f) {
				continue;
			}
			const auto id = base + k;
			const auto wx = u * z + camera + sway;
			const auto cell = Floor(wx / 1.7f);
			const auto h = noise.hash(cell, id);
			const auto center = (float(cell) + 0.25f + 0.5f * noise.hash(id, cell + 7)) * 1.7f;
			const auto close = Fade(z * 0.17f) * Step(float(kLayers) * kGap, float(kLayers - 1) * kGap, z);
			if (h > 0.22f && std::abs(center) > 0.8f) {
				const auto width = (0.09f + 0.16f * noise.hash(cell + 3, id)) * (1.f + 0.4f * Fade(height * 2.2f));
				const auto d = (wx - center - (h - 0.5f) * 0.12f * height) / width;
				const auto edge = Step(1.f, 1.f - 0.012f * z / width, std::abs(d));
				if (edge > 0.f) {
					const auto bark = 0.3f + 0.6f * noise(wx * 11.f, height * 1.7f + float(id));
					const auto lit = 0.25f + 0.75f * Step(-0.4f, 1.f, (lightX * z > center) ? d : -d);
					const auto trunk = bark * lit * (winter ? 0.2f : 0.17f);
					c += (trunk * close + fog * (1.f - close) - c) * edge;
					if (edge > 0.5f) {
						green = 0.f;
						break;
					}
				}
			}
			if (height < 1.7f || z < 2.2f) {
				continue;
			}
			const auto a = noise(wx * 1.7f + float(id) * 13.f, height * 1.7f + float(id) * 7.f);
			if (winter) {
				const auto line = Step(0.03f, 0.012f, std::abs(a - 0.5f)) * Step(1.7f, 2.4f, height);
				c += (fog * (1.f - close) + 0.1f * close - c) * line * 0.8f;
			} else {
				const auto leaf = a * 0.42f
					+ noise(wx * 6.f, height * 6.f + float(id)) * 0.3f
					+ noise(wx * 17.f, height * 17.f + float(id)) * 0.28f;
				const auto limit = 0.64f - 0.055f * std::min(height - 1.7f, 4.f);
				if (leaf > limit) {
					const auto through = 0.03f + 0.5f * glow * Step(limit + 0.14f, limit, leaf) * noise(wx * 13.f, height * 13.f);
					c = through * close + fog * (1.f - close);
					green = close;
					break;
				}
			}
		}
		to = winter
			? Grey(c, 0.93f, 0.98f, 1.08f)
			: Grey(c, 1.f - green * 0.18f, 1.f, 0.84f - green * 0.3f);
	});
	for (auto i = 0, count = winter ? 150 : 26; i != count; ++i) {
		const auto deep = random.next();
		const auto phase = random.range(0.f, 9.f);
		const auto startX = random.range(0.f, 2.f), startY = random.range(0.f, 1.1f);
		const auto fall = winter ? (0.12f + deep * 0.3f) : (-0.01f - deep * 0.02f);
		const auto blow = (winter ? 0.07f : 0.01f) * t * (0.5f + deep);
		const auto x = Mod(startX + blow + std::sin(t * (0.6f + deep) + phase) * 0.03f, 2.f) - 1.f;
		const auto y = Mod(startY + fall * t, 1.1f) - 0.55f;
		const auto radius = winter ? (0.007f + deep * deep * 0.024f) : (0.006f + deep * 0.008f);
		const auto power = winter ? (0.95f - deep * 0.45f) : 0.35f * (0.5f + 0.5f * std::sin(t * 1.3f + phase));
		PaintGlow(out, x, y, radius, radius, { 1.f, 1.f, winter ? 1.f : 0.7f }, power);
	}
}

void PaintFire(Canvas &out, Random random, float t) {
	struct Log {
		float x0 = 0.f;
		float y0 = 0.f;
		float x1 = 0.f;
		float y1 = 0.f;
	};
	const auto noise = Noise();
	const auto middle = random.range(-0.2f, 0.2f);
	const auto shift = random.range(0.f, 90.f);
	const auto wide = random.range(0.5f, 1.1f);
	const auto wind = random.range(-0.35f, 0.35f);
	auto logs = std::array<Log, 4>();
	for (auto i = 0; i != int(logs.size()); ++i) {
		const auto left = (i % 2) ? 1.f : -1.f;
		const auto foot = random.range(0.22f, 0.42f), tip = random.range(0.02f, 0.14f);
		logs[i] = { middle + left * foot, 0.47f, middle - left * tip, random.range(0.3f, 0.38f) };
	}
	const auto breath = 0.92f + 0.16f * noise(t * 5.f, 2.f);
	ForEach(out, [&](Color &to, float x, float y) {
		const auto up = 0.5f - y;
		const auto u = x - middle - wind * up * up;
		const auto curl = noise.layers(u * 3.f + shift, y * 2.2f + t * 1.5f) - 0.5f;
		const auto tongue = noise.layers(u * 4.6f + curl * 1.9f + shift, y * 2.7f + t * 2.5f + curl);
		const auto heat = tongue * 1.7f + 0.42f - up * 1.45f - u * u * 2.4f / wide;
		const auto smoke = 0.03f + 0.05f * noise.layers(u * 2.f + curl, y * 2.f + t * 0.7f);
		const auto around = Fade(std::sqrt(u * u + (y - 0.3f) * (y - 0.3f)) * 3.2f) * 0.3f * breath;
		to = {
			smoke + around + Step(0.12f, 0.62f, heat) * 1.5f + Step(0.6f, 1.2f, heat) * 0.6f,
			smoke * 0.8f + around * 0.45f + Step(0.32f, 0.95f, heat) * 1.1f,
			smoke * 0.7f + around * 0.14f + Step(0.72f, 1.35f, heat) * 0.9f,
		};
		for (const auto &log : logs) {
			const auto lx = log.x1 - log.x0, ly = log.y1 - log.y0;
			const auto k = std::clamp(((x - log.x0) * lx + (y - log.y0) * ly) / (lx * lx + ly * ly), 0.f, 1.f);
			const auto dx = x - log.x0 - lx * k, dy = y - log.y0 - ly * k;
			const auto cover = Step(0.036f, 0.026f, std::sqrt(dx * dx + dy * dy));
			if (cover > 0.f) {
				const auto coal = Step(0.5f, 0.75f, noise(x * 26.f + shift, y * 26.f)) * (0.3f + k) * breath;
				Mix(to, { 0.03f + coal * 0.8f, 0.02f + coal * 0.22f, 0.015f }, cover * 0.94f);
			}
		}
	});
	for (auto i = 0; i != 60; ++i) {
		const auto speed = random.range(0.16f, 0.5f), phase = random.range(0.f, 9.f);
		const auto start = random.next(), from = random.range(-0.3f, 0.3f) * wide;
		const auto life = Mod(start + t * speed, 1.f);
		const auto x = middle + from
			+ std::sin(life * 7.f + phase) * 0.07f * life
			+ wind * life * life * 0.8f;
		const auto power = (1.f - life) * (0.6f + 0.6f * noise(t * 9.f, phase * 7.f)) * 2.f;
		PaintGlow(out, x, 0.4f - life * 1.05f, 0.011f, 0.016f, { 1.f, 0.5f, 0.16f }, power);
	}
}

void PaintNight(Canvas &out, Random random, float t) {
	const auto noise = Noise();
	const auto moonX = random.range(-0.55f, 0.55f), moonY = random.range(-0.3f, -0.12f);
	const auto moon = random.range(0.07f, 0.13f);
	const auto shift = random.range(0.f, 90.f);
	const auto pan = t * random.range(0.008f, 0.02f) * random.side();
	const auto band = random.range(-0.7f, 0.7f);
	ForEach(out, [&](Color &to, float x, float y) {
		const auto nearby = 0.4f - 0.1f * noise.layers(x * 1.8f + shift + pan * 4.f, 7.f);
		const auto trees = (x + pan * 2.2f) * 46.f + shift;
		if (y > nearby - 0.035f * noise(trees, 3.f) - 0.03f * noise(trees * 0.37f, 5.f)) {
			to = Grey(0.008f + 0.012f * noise(x * 30.f, y * 30.f));
			return;
		}
		const auto dx = x - moonX, dy = y - moonY;
		const auto d = std::sqrt(dx * dx + dy * dy);
		if (y > 0.3f - 0.2f * noise.layers(x * 1.1f + shift + pan * 1.5f, 3.f)) {
			to = Grey(0.045f + 0.06f * Fade(d * 2.5f) + 0.04f * Step(0.15f, 0.4f, y), 0.85f, 0.95f, 1.2f);
			return;
		}
		const auto line = y + x * band * 0.8f + 0.05f;
		const auto milk = Fade(line * line * 22.f) * noise.layers(x * 4.f + 9.f, y * 4.f + shift) * 0.22f;
		to = Grey(0.04f + 0.07f * Step(-0.5f, 0.4f, y) + milk, 0.78f, 0.9f, 1.3f);
		for (const auto scale : { 11.f, 31.f }) {
			const auto sx = (x - pan) * scale + 100.f, sy = y * scale + 100.f;
			const auto cx = Floor(sx), cy = Floor(sy);
			const auto star = noise.hash(cx, cy);
			if (star > 0.72f - milk) {
				const auto ox = sx - float(cx) - 0.15f - 0.7f * noise.hash(cy, cx + 5);
				const auto oy = sy - float(cy) - 0.15f - 0.7f * noise.hash(cx + 9, cy);
				const auto blink = 0.55f + 0.7f * noise(t * 2.2f + star * 90.f, float(cx & 31));
				const auto rare = noise.hash(cx + 3, cy + 11);
				const auto size = 24.f / scale;
				Add(to, { 1.f, 1.f, 1.1f }, Fade((ox * ox + oy * oy) * 90.f * size * size) * blink * (0.12f + rare * rare * rare * 2.4f));
			}
		}
		const auto face = Step(moon, moon - 0.008f, d);
		if (face > 0.f) {
			const auto seas = noise.layers(dx / moon * 1.6f + shift, dy / moon * 1.6f);
			Mix(to, Grey(0.95f + 0.6f * (1.f - Step(0.4f, 0.62f, seas)), 1.f, 0.97f, 0.9f), face);
		}
		Add(to, { 0.85f, 0.92f, 1.1f }, Fade(std::max(d - moon, 0.f) * 8.f) * 0.3f);
		const auto cloud = Step(0.46f, 0.8f, noise.layers(x * 1.5f + shift + t * 0.03f, y * 4.4f + shift));
		Mix(to, Grey(0.05f + 0.55f * Fade(d * 4.2f), 0.92f, 0.97f, 1.1f), cloud * 0.86f);
	});
	const auto every = random.range(4.f, 7.f);
	const auto age = Mod(t + random.range(0.f, 3.f), every) / 0.7f;
	if (age < 1.f) {
		const auto fromX = random.range(-0.6f, 0.2f), fromY = random.range(-0.45f, -0.2f);
		for (auto k = 0; k != 26; ++k) {
			const auto at = age * 0.55f - float(k) * 0.007f;
			if (at > 0.f) {
				const auto power = (1.f - float(k) / 26.f) * (1.f - age) * 2.6f;
				PaintGlow(out, fromX + at, fromY + at * 0.38f, 0.01f, 0.01f, { 1.f, 1.f, 1.1f }, power);
			}
		}
	}
}

// A flight over clouds toward a low sun.
void PaintDawn(Canvas &out, Random random, float t) {
	const auto noise = Noise();
	const auto level = random.range(-0.12f, 0.02f);
	const auto sunX = random.range(-0.4f, 0.4f), sunUp = random.range(0.02f, 0.12f);
	const auto shift = random.range(0.f, 90.f);
	const auto way = t * random.range(0.5f, 0.9f);
	const auto roll = std::sin(t * 0.31f) * 0.05f + random.range(-0.05f, 0.05f);
	ForEach(out, [&](Color &to, float x, float y) {
		const auto h = level - (y + x * roll);
		const auto dx = x - sunX, dy = h - sunUp;
		const auto d = std::sqrt(dx * dx + dy * dy);
		const auto glow = Fade(d * 4.2f);
		const auto sky = Color{
			0.12f + 0.6f * Fade(std::abs(h) * 4.f) + glow * 0.9f,
			0.17f + 0.34f * Fade(std::abs(h) * 3.f) + glow * 0.62f,
			0.3f + 0.12f * Fade(std::abs(h) * 2.f) + glow * 0.3f,
		};
		if (h > 0.f) {
			to = sky;
			const auto thin = Step(0.5f, 0.85f, noise.layers(x * 1.3f + shift + t * 0.02f, h * 9.f + shift));
			Add(to, { 1.f, 0.72f, 0.5f }, thin * (0.08f + glow * 0.5f));
			Add(to, { 1.f, 0.9f, 0.7f }, Step(0.056f, 0.044f, d) * 2.4f);
			return;
		}
		const auto z = 0.34f / (0.03f - h);
		const auto wx = x * z * 1.5f + shift, wz = z * 1.5f + way * 1.5f;
		const auto body = noise.layers(wx, wz);
		const auto toward = noise.layers(wx + (sunX - x) * 0.3f, wz + 0.22f);
		const auto puff = noise(wx * 7.f, wz * 7.f) * 0.12f * Fade(z * 0.3f);
		const auto lit = std::clamp((body - toward) * 3.4f + 0.4f + puff, 0.f, 1.4f);
		const auto deep = Step(0.25f, 0.62f, body + puff);
		to = {
			0.06f + deep * (0.12f + lit * 0.85f),
			0.07f + deep * (0.12f + lit * 0.55f),
			0.14f + deep * (0.17f + lit * 0.38f),
		};
		Mix(to, sky, 1.f - Fade(z * 0.16f));
	});
}

// A car at night: lane marks, lamps and other cars.
void PaintRoad(Canvas &out, Random random, float t) {
	const auto noise = Noise();
	const auto level = random.range(-0.08f, 0.04f) + (noise(t * 5.f, 4.f) - 0.5f) * 0.006f;
	const auto way = random.range(0.f, 300.f) + t * random.range(17.f, 26.f);
	const auto phase = random.range(0.f, 9.f);
	const auto bend = std::sin(t * 0.23f + phase) * 0.0016f;
	const auto side = random.side();
	const auto glare = noise(t * 2.f, 8.f) * 0.2f + 0.9f;
	constexpr auto kEye = 1.25f, kLamps = 26.f;
	ForEach(out, [&](Color &to, float x, float y) {
		const auto u = x * side, v = y - level;
		if (v < 0.004f) {
			const auto wall = 7.f / std::max(std::abs(u), 0.012f);
			const auto top = 1.5f + 5.5f * noise.layers((wall + way) * 0.22f, (u > 0.f) ? 4.f : 40.f);
			const auto height = kEye - v * wall;
			to = (height < top && wall < 260.f)
				? Grey(0.012f + 0.03f * noise.layers((wall + way) * 0.9f, height * 1.2f) * Fade(wall / 24.f))
				: Grey(0.035f + 0.17f * Fade(-v * 7.f), 1.1f, 0.95f, 1.1f);
			return;
		}
		const auto z = std::min(kEye / v, 320.f);
		const auto gx = u * z + bend * z * z + 1.f, along = z + way;
		const auto close = Fade(z * 0.12f);
		const auto beam = Fade(z / 15.f) * Fade((gx - 0.6f) * (gx - 0.6f) * 0.06f) * glare;
		const auto place = Mod(along, kLamps) - kLamps / 2.f;
		const auto pool = Fade(place * place * 0.03f) * Fade((gx - 4.f) * (gx - 4.f) * 0.05f) * Fade(z / 60.f);
		const auto light = beam * 0.95f + pool * 0.55f + 0.03f;
		const auto wide = 0.07f + z * 0.0022f;
		const auto off = (gx > 3.1f || gx < -6.6f);
		const auto c = off
			? (0.04f + 0.22f * noise.layers(gx * 2.f, along * 1.4f) * close) * light
			: (0.16f + 0.3f * (noise.layers(gx * 5.f, along * 0.8f) - 0.5f) * close) * light;
		const auto paint = std::max({
			Step(wide, wide * 0.5f, std::abs(gx + 1.8f)) * ((Mod(along, 10.f) < 4.f) ? 1.f : 0.f),
			Step(wide, wide * 0.5f, std::abs(gx - 2.5f)),
			Step(wide, wide * 0.5f, std::abs(gx + 6.f)),
		});
		to = Grey(c + paint * (light * 1.15f + 0.02f), 1.f, 0.94f, 0.82f);
	});
	const auto project = [&](float x, float height, float z) {
		return std::pair((x - 1.f - bend * z * z) / z * side, level - (height - kEye) / z);
	};
	for (auto k = 8; k >= 0; --k) {
		const auto z = float(k + 1) * kLamps - Mod(way + kLamps / 2.f, kLamps);
		if (z > 1.5f) {
			const auto [x, y] = project(4.4f, 6.4f, z);
			const auto radius = 0.45f / z + 0.007f;
			PaintLamp(out, x, y, radius, { 1.f, 0.74f, 0.42f }, 1.3f);
			PaintGlow(out, x, y, radius * 5.f, radius * 5.f, { 1.f, 0.7f, 0.4f }, 0.35f);
		}
	}
	const auto car = [&](float x, float z, Color color, float power) {
		const auto radius = 0.3f / z + 0.006f;
		for (const auto k : { -0.7f, 0.7f }) {
			const auto [cx, cy] = project(x + k, 0.75f, z);
			PaintLamp(out, cx, cy, radius, color, power);
			PaintGlow(out, cx, cy, radius * 6.f, radius * 4.f, color, power * 0.3f);
			PaintGlow(out, cx, level + (kEye * 2.f - 0.75f) / z, radius * 1.1f, radius * 3.4f, color, power * 0.35f);
		}
	};
	for (auto i = 0; i != 3; ++i) {
		const auto start = random.range(0.f, 190.f), speed = random.range(34.f, 48.f);
		const auto z = 190.f - Mod(start + t * speed, 190.f);
		if (z > 2.2f) {
			car(-3.9f, z, { 1.f, 0.94f, 0.82f }, 1.7f);
		}
	}
	car(0.6f, 24.f + 7.f * std::sin(t * 0.3f + phase), { 1.f, 0.12f, 0.1f }, 0.95f);
}

void PaintMeadow(Canvas &out, Random random, float t) {
	static constexpr auto kTones = std::array{
		Color{ 1.f, 0.97f, 0.92f },
		Color{ 0.98f, 0.5f, 0.52f },
		Color{ 0.98f, 0.76f, 0.86f },
		Color{ 0.8f, 0.72f, 1.f },
		Color{ 1.f, 0.88f, 0.56f },
	};
	constexpr auto kFlowers = 70;
	const auto noise = Noise();
	const auto sunX = random.range(-0.5f, 0.5f), sunY = random.range(-0.3f, -0.12f);
	const auto shift = random.range(0.f, 90.f);
	const auto main = int(random.next() * 4.99f);
	const auto slide = t * random.range(0.04f, 0.09f) * random.side();
	const auto level = random.range(0.f, 0.08f);
	ForEach(out, [&](Color &to, float x, float y) {
		const auto dx = x - sunX, dy = y - sunY;
		const auto d = std::sqrt(dx * dx + dy * dy);
		const auto glow = Fade(d * 3.2f);
		const auto sky = Color{
			0.2f + glow * 1.15f + Step(0.06f, 0.03f, d),
			0.23f + glow * 0.86f + Step(0.06f, 0.03f, d),
			0.3f + glow * 0.42f + Step(0.06f, 0.03f, d) * 0.7f,
		};
		to = sky;
		const auto wood = level - 0.09f * noise.layers(x * 2.2f + shift + slide * 0.3f, 2.f) - 0.02f * noise((x + slide * 0.3f) * 21.f, shift);
		Mix(to, { sky.r * 0.4f, sky.g * 0.45f, sky.b * 0.45f }, Step(wood - 0.006f, wood + 0.012f, y));
		if (y > level - 0.03f) {
			const auto deep = 0.08f / (y - level + 0.06f);
			const auto blades = noise((x + slide * (1.4f - deep)) * 42.f * deep + shift, y * 5.f + t * 0.4f);
			const auto tall = noise.layers((x + slide) * 9.f + shift, y * 2.f);
			const auto light = (0.1f + 0.5f * glow) * (0.35f + 0.5f * blades + 0.5f * tall);
			Mix(to, { light * 0.8f, light, light * 0.42f }, Step(level - 0.03f, level + 0.03f, y) * (1.f - 0.45f * Fade((y - level) * 14.f)));
		}
	});
	for (auto i = 0; i != 22; ++i) {
		const auto x = Mod(random.range(0.f, 2.4f) - slide, 2.4f) - 1.2f;
		const auto y = random.range(-0.2f, 0.4f);
		PaintLamp(out, x, y, random.range(0.015f, 0.06f), { 1.f, 0.9f, 0.62f }, 0.11f);
	}
	for (auto i = 0; i != kFlowers; ++i) {
		// The far ones come first, so the near ones cover them.
		const auto part = float(i) / float(kFlowers - 1);
		const auto z = 0.5f + 4.2f * (1.f - part) * (1.f - part);
		const auto phase = random.range(0.f, 9.f);
		const auto narrow = std::max(z * 0.5f, 1.f), span = 2.6f * narrow;
		const auto foot = (Mod(random.range(0.f, span) - slide * 1.4f, span) - span / 2.f) / narrow;
		const auto wind = (noise(t * 0.8f + foot, phase) - 0.5f) * 0.12f + std::sin(t * 1.7f + phase) * 0.012f;
		const auto x = foot + wind / z;
		const auto y = level + random.range(0.1f, 0.34f) / z - 0.02f;
		const auto radius = random.range(0.05f, 0.085f) / z;
		const auto usual = random.next() < 0.7f;
		const auto other = int(random.next() * 4.99f);
		const auto &tone = kTones[usual ? main : other];
		const auto petals = float(9 + int(random.next() * 7.99f));
		const auto turn = random.range(0.f, 6.28f) + std::sin(t * 0.9f + phase) * 0.08f;
		const auto squash = random.range(0.4f, 0.9f), bow = random.range(-0.5f, 0.5f);
		const auto soft = 0.2f + std::abs(z - 1.4f) * 0.34f;
		const auto light = 0.3f + 0.75f * Fade(std::abs(x - sunX) * 2.2f);
		const auto length = 0.56f - y;
		if (length > 0.f) {
			const auto thin = 0.005f / z + 0.0016f;
			const auto middle = (x + foot) / 2.f;
			const auto half = std::abs(x - foot) / 2.f + thin * 3.f;
			ForEachIn(out, middle, 0.56f, half, length, [&](Color &to, float across, float down) {
				const auto k = 1.f + down;
				const auto bent = std::abs(middle + across * half - (x + (foot - x) * k * k));
				Mix(to, { 0.1f * light, 0.17f * light, 0.06f * light }, Step(thin * 1.5f, thin * 0.6f, bent) * 0.8f);
			});
		}
		ForEachIn(out, x, y, radius * 1.2f, radius * 1.2f, [&](Color &to, float px, float py) {
			const auto flat = (py + px * bow * 0.6f) / squash;
			const auto r = std::sqrt(px * px + flat * flat) * 1.2f;
			const auto petal = std::abs(std::cos((std::atan2(flat, px) + turn) * petals / 2.f));
			const auto edge = 0.72f + 0.28f * std::sqrt(petal);
			const auto cover = Step(edge + soft * 0.3f, edge - soft * 0.7f, r);
			if (cover <= 0.f) {
				return;
			}
			const auto shade = light * (0.5f + 0.5f * petal) * (0.5f + 0.6f * r) * (1.15f - flat * 0.35f);
			auto color = Grey(shade * 1.3f, tone.r, tone.g, tone.b);
			Mix(color, { 0.62f * light, 0.4f * light, 0.12f * light }, Step(0.34f + soft * 0.1f, 0.2f, r) * 0.9f);
			Mix(to, color, cover * 0.94f);
		});
	}
	for (auto i = 0; i != 22; ++i) {
		const auto deep = random.next(), phase = random.range(0.f, 9.f);
		const auto startX = random.range(0.f, 2.2f), startY = random.range(0.f, 1.2f);
		const auto x = Mod(startX + t * (0.07f + deep * 0.14f), 2.2f) - 1.1f;
		const auto y = Mod(startY + t * (0.02f + deep * 0.05f) + std::sin(t * 1.4f + phase) * 0.03f, 1.2f) - 0.6f;
		const auto size = 0.008f + deep * deep * 0.026f;
		const auto flat = 0.35f + 0.65f * std::abs(std::sin(t * 2.1f + phase));
		const auto &tone = kTones[main];
		ForEachIn(out, x, y, size, size * flat, [&](Color &to, float dx, float dy) {
			Mix(to, Grey(0.9f, tone.r, tone.g, tone.b), Step(1.f, 0.35f, dx * dx + dy * dy) * 0.8f);
		});
	}
}

} // namespace

const float *KaraokeFilmNoise() {
	static const auto table = [] {
		auto result = std::vector<float>(kKaraokeFilmNoiseSize);
		auto random = Random(7);
		for (auto &value : result) {
			value = random.next();
		}
		return result;
	}();
	return table.data();
}

void PaintKaraokeShot(
		KaraokeFilmCanvas &canvas,
		KaraokeShot shot,
		std::uint32_t seed,
		float time) {
	canvas.pixels.resize(std::size_t(canvas.width) * canvas.height);
	const auto random = Random(seed);
	switch (shot) {
	case KaraokeShot::Rails: return PaintRails(canvas, random, time);
	case KaraokeShot::Carriage: return PaintCarriage(canvas, random, time);
	case KaraokeShot::Rain: return PaintStreet(canvas, random, time, true);
	case KaraokeShot::City: return PaintStreet(canvas, random, time, false);
	case KaraokeShot::Sea: return PaintSea(canvas, random, time);
	case KaraokeShot::Forest: return PaintForest(canvas, random, time, false);
	case KaraokeShot::Snow: return PaintForest(canvas, random, time, true);
	case KaraokeShot::Fire: return PaintFire(canvas, random, time);
	case KaraokeShot::Night: return PaintNight(canvas, random, time);
	case KaraokeShot::Dawn: return PaintDawn(canvas, random, time);
	case KaraokeShot::Road: return PaintRoad(canvas, random, time);
	case KaraokeShot::Meadow: return PaintMeadow(canvas, random, time);
	}
}

} // namespace WhiteUi
