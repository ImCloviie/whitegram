/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <cstdint>
#include <vector>

namespace WhiteUi {

enum class KaraokeShot {
	Rails,
	Carriage,
	Rain,
	City,
	Sea,
	Forest,
	Snow,
	Fire,
	Night,
	Dawn,
	Road,
	Meadow,
};
inline constexpr auto kKaraokeShotCount = 12;

struct KaraokeFilmColor {
	float r = 0.f;
	float g = 0.f;
	float b = 0.f;
};

// Light without an upper limit, the film turns it into a picture.
struct KaraokeFilmCanvas {
	int width = 0;
	int height = 0;
	std::vector<KaraokeFilmColor> pixels;
};

// A table of repeating random values between 0 and 1.
inline constexpr auto kKaraokeFilmNoiseSize = 65536;
[[nodiscard]] const float *KaraokeFilmNoise();

// The seed picks the place, the side and the weather of a shot, the time is in seconds from its start.
void PaintKaraokeShot(
	KaraokeFilmCanvas &canvas,
	KaraokeShot shot,
	std::uint32_t seed,
	float time);

} // namespace WhiteUi
