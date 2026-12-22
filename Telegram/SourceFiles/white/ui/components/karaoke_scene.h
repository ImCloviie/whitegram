/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QRectF>
#include <QtGui/QColor>
#include <QtGui/QPainterPath>
#include <QtGui/QPixmap>

#include <array>
#include <optional>
#include <tuple>
#include <vector>

class QPainter;

namespace WhiteUi {

inline constexpr auto kKaraokePetals = 12;

// The flower at one moment of a track.
struct KaraokeFlower {
	double petals = kKaraokePetals;
	double open = 1.;
	double glow = 0.;
	// Missing petals are torn off, otherwise they are growing back.
	bool falling = true;
};

// A living flower blooms, loses its petals, closes and blooms again by the end of the track.
[[nodiscard]] KaraokeFlower KaraokeFlowerAt(double progress, bool living);

enum class KaraokeFact {
	Love,
	Speed,
	Petals,
	Distance,
};
inline constexpr auto kKaraokeFactCount = 4;

// What the words of a line are about, if a fact fits them.
[[nodiscard]] std::optional<KaraokeFact> KaraokeFactFor(const QString &line);

// Vector parts of the karaoke screen: the flower, the petals in the wind and the lines of speed.
class KaraokeScene final {
public:
	// One frame: the painted area, its scale to a 1920x1080 canvas and the sound under it.
	struct Frame {
		QSizeF size;
		double unit = 1.;
		double beat = 0.;
		bool fast = false;
	};

	void tick(double dt, double energy, bool playing);

	void paintFlower(
		QPainter &p,
		const QRectF &box,
		const KaraokeFlower &flower,
		QColor color,
		double unit,
		double beat);
	void paintPetals(QPainter &p, const Frame &frame, double strength);
	void paintRays(QPainter &p, const Frame &frame, double strength);
	void paintSpeedLines(QPainter &p, const Frame &frame, double strength) const;
	void paintSparks(QPainter &p, const Frame &frame, double strength) const;
	void paintCracks(QPainter &p, const Frame &frame, double strength);

	[[nodiscard]] static QPainterPath PetalPath();

private:
	struct Crack {
		QPointF from;
		QPointF to;
		double width = 1.;
		double at = 0.;
	};

	void growCracks();
	// A straight line as a stretched picture, many times cheaper than a translucent pen.
	void paintStreak(QPainter &p, QPointF from, QPointF to, double width, bool fade);
	void preparePetals(double radius, double unit, QColor tone, double glow);
	[[nodiscard]] double drive() const;

	// Seconds of wind: it blows faster in loud places, so nothing jumps when the speed changes.
	double _wind = 0.;
	double _clock = 0.;
	double _energy = 0.3;
	double _crackLevel = 0.;
	QPixmap _petal;
	QPixmap _petalNear;
	double _petalUnit = 0.;
	std::vector<Crack> _cracks;
	QPixmap _streak;
	// Petals of the flower in three shades, so overlapping ones read as separate.
	std::array<QPixmap, 3> _shades;
	std::tuple<int, int, QRgb, int> _shadesKey;
};

// A cardiogram from the oldest sample to the newest, shift is the part of a sample already passed.
void PaintKaraokeHeartline(
	QPainter &p,
	const QRectF &rect,
	const std::vector<float> &samples,
	int head,
	double shift,
	QColor color,
	double width,
	bool dot);

void PaintKaraokeHeart(QPainter &p, QPointF center, double size, QColor color);
void PaintKaraokePin(QPainter &p, QPointF center, double size, QColor color);

} // namespace WhiteUi
