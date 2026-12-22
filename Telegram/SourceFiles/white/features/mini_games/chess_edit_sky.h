// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include <QtGui/QImage>

class QPainter;

namespace WhiteFeatures::MiniGames::Chess {

using SkyClouds = std::array<QImage, 4>;
[[nodiscard]] SkyClouds MakeSkyClouds();

// A figure with a thickness, in several sizes and tones.
struct SkySolid {
	struct Level {
		QImage face;
		QImage edge;
		QImage core;
		QImage shine;
		QImage shade;
	};
	std::array<Level, 4> levels;
};
[[nodiscard]] SkySolid MakeSkySolid(const QImage &figure);

// The night where the piece that gave the mate strikes the king.
class EditSky final {
public:
	EditSky(SkyClouds clouds, SkySolid king, SkySolid piece);

	// Beats go from the finale of the plan, the shutter is in beats as well.
	void paint(QImage &frame, float64 beat, float64 shutter) const;

private:
	struct View;
	struct Flight;

	[[nodiscard]] View viewAt(float64 beat, QSizeF size) const;
	[[nodiscard]] Flight kingAt(float64 beat) const;
	[[nodiscard]] Flight pieceAt(float64 beat) const;

	void paintMoment(QImage &frame, float64 beat) const;
	void paintMoon(QPainter &p, const View &view) const;
	void paintClouds(
		QPainter &p,
		const View &view,
		float64 beat,
		bool close) const;
	void paintSolid(
		QPainter &p,
		const View &view,
		const SkySolid &solid,
		const Flight &flight) const;
	void paintKing(QPainter &p, const View &view, float64 beat) const;
	void paintBeam(QPainter &p, const View &view, float64 beat) const;
	void paintBlow(QPainter &p, const View &view, float64 beat) const;

	const SkyClouds _clouds;
	const SkySolid _king;
	const SkySolid _piece;

};

} // namespace WhiteFeatures::MiniGames::Chess
