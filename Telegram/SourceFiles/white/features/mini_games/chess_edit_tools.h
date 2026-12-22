// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include <QtGui/QPainter>
#include <QtGui/QRadialGradient>

// Small math and light that every scene of the chess edit is painted with.
namespace WhiteFeatures::MiniGames::Chess {

[[nodiscard]] inline float64 Clamp(float64 value) {
	return std::clamp(value, 0., 1.);
}

[[nodiscard]] inline float64 Mix(float64 a, float64 b, float64 part) {
	return a + (b - a) * part;
}

[[nodiscard]] inline QPointF Mix(QPointF a, QPointF b, float64 part) {
	return a + (b - a) * part;
}

[[nodiscard]] inline float64 Smooth(float64 value) {
	const auto x = Clamp(value);
	return x * x * (3. - 2. * x);
}

[[nodiscard]] inline float64 EaseOut(float64 value) {
	const auto left = 1. - Clamp(value);
	return 1. - left * left * left;
}

[[nodiscard]] inline float64 EaseBack(float64 value) {
	const auto x = Clamp(value) - 1.;
	return 1. + 2.7 * x * x * x + 1.7 * x * x;
}

// The same number for the same frame, in any thread.
[[nodiscard]] inline float64 Rand(int a, int b = 0) {
	auto x = uint32(a) * 374761393u + uint32(b) * 668265263u + 1274126177u;
	x = (x ^ (x >> 13)) * 1274126177u;
	x ^= x >> 16;
	return x / 4294967296.;
}

[[nodiscard]] inline QColor Alpha(QColor color, float64 alpha) {
	color.setAlphaF(float(Clamp(alpha) * color.alphaF()));
	return color;
}

inline void Glow(
		QPainter &p,
		QPointF center,
		float64 radius,
		QColor color) {
	auto gradient = QRadialGradient(center, radius);
	gradient.setColorAt(0., color);
	gradient.setColorAt(0.35, Alpha(color, 0.45));
	gradient.setColorAt(1., Alpha(color, 0.));
	const auto size = QSizeF(2. * radius, 2. * radius);
	p.fillRect(QRectF(center - QPointF(radius, radius), size), gradient);
}

} // namespace WhiteFeatures::MiniGames::Chess
