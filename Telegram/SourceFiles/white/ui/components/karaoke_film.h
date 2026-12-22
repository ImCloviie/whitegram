/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "white/ui/components/karaoke_film_shots.h"

#include <QtCore/QRectF>
#include <QtCore/QString>
#include <QtGui/QImage>

#include <optional>
#include <vector>

namespace WhiteUi {

struct KaraokeFilmLine {
	std::int64_t at = 0;
	QString text;
};

// A shot lasts until the next one, the times are in milliseconds of the track.
struct KaraokeCut {
	std::int64_t at = 0;
	KaraokeShot shot = KaraokeShot::Rails;
	std::uint32_t seed = 0;
};

// What the words of a line show: its places first, then its feelings.
[[nodiscard]] std::optional<KaraokeShot> KaraokeShotFor(const QString &line);

// The cuts of a whole track, the same for the same lyrics and seed, empty without lyrics.
[[nodiscard]] std::vector<KaraokeCut> PlanKaraokeFilm(
	const std::vector<KaraokeFilmLine> &lines,
	std::int64_t duration,
	std::uint32_t seed);

struct KaraokeFilmLook {
	KaraokeFilmColor tint = { 1.f, 1.f, 1.f };
	// Zero is black and white.
	float saturation = 1.f;
	float light = 1.f;
};

// A glass plate over the film in window pixels, its frost from 0 to 1.
struct KaraokeFilmGlass {
	QRectF rect;
	double radius = 0.;
	double frost = 0.;
};

// Blurs the small picture under the glass plates, so the plates themselves can stay cached.
void FrostKaraokeFilm(QImage &image, QSize window, const std::vector<KaraokeFilmGlass> &glass);

// Paints the small picture of any moment of the film, one thread at a time.
class KaraokeFilm final {
public:
	[[nodiscard]] QImage frame(
		const std::vector<KaraokeCut> &cuts,
		std::int64_t position,
		QSize window,
		const KaraokeFilmLook &look);

private:
	void paint(KaraokeFilmCanvas &canvas, const KaraokeCut &cut, std::int64_t position);

	KaraokeFilmCanvas _canvas;
	KaraokeFilmCanvas _previous;
	std::vector<KaraokeFilmColor> _blur;

};

} // namespace WhiteUi
