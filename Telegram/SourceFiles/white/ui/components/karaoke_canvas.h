/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QRectF>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtGui/QPaintDevice>
#include <QtGui/QTransform>

#include <memory>
#include <vector>

class QPainter;

namespace WhiteUi {

// One glass plate; sizes are in the units of the painter, strengths are 0..1.
struct KaraokeGlassPlate {
	QRectF rect;
	double radius = 0.;
	double unit = 1.;
	// Black over the frosted scene, white over it and the light falling from the top.
	double dark = 0.;
	double veil = 0.;
	double light = 0.;
	// How much of the sharp scene the blurred one replaces, and how far the rim bends it.
	double frost = 1.;
	double refraction = 1.;
	double rim = 0.;
	double shadow = 0.;
	QColor tint = QColor(0, 0, 0, 0);
};

// What one frame draws, in the order it was painted: textured triangles and glass plates.
struct KaraokeFrame {
	// Place in pixels, point of the texture and a premultiplied colour the texture is multiplied by.
	struct Vertex {
		float x = 0.f, y = 0.f, u = 0.f, v = 0.f;
		float r = 1.f, g = 1.f, b = 1.f, a = 1.f;
	};
	// Shape is half size, radius, unit; look is dark, veil, rim, frost; more is opacity, refraction, light, shadow.
	struct GlassVertex {
		float place[2];
		float local[2];
		float shape[4];
		float look[4];
		float tint[4];
		float more[4];
	};
	struct Texture {
		qint64 key = 0;
		QImage image;
	};
	struct Draw {
		// An index of the textures, kSheet or kGlass.
		int texture = 0;
		int first = 0;
		int count = 0;
		// Which of the snapshots a plate frosts.
		int snapshot = 0;
	};

	static constexpr auto kSheet = -1;
	static constexpr auto kGlass = -2;

	QSize size;
	std::vector<Vertex> vertices;
	std::vector<GlassVertex> plates;
	std::vector<Texture> textures;
	std::vector<Draw> draws;
	// How many draws were there when each snapshot was taken.
	std::vector<int> snapshots;
	// Blur of the frosted scene, in pixels.
	double blur = 24.;
	// Ready shapes in the first rows, the ones of this frame from sheetFrom up to sheetRows.
	QImage sheet;
	int sheetFrom = 0;
	int sheetRows = 0;
};

class KaraokeCanvasEngine;

// A paint device that turns painting into triangles for the video card.
class KaraokeCanvas final : public QPaintDevice {
public:
	KaraokeCanvas();
	~KaraokeCanvas();

	// Starts a frame, everything on it is moved by the transform and faded by the opacity.
	void start(QSize size, int ratio, double blur, const QTransform &root, double opacity);
	// Fades everything painted until the next call.
	void setGroupOpacity(double opacity);
	// What is painted by now is what the plates after this call frost.
	void snapshot();
	void glass(const QPainter &p, const KaraokeGlassPlate &plate);
	[[nodiscard]] KaraokeFrame &frame();

	QPaintEngine *paintEngine() const override;

protected:
	int metric(PaintDeviceMetric metric) const override;

private:
	const std::unique_ptr<KaraokeCanvasEngine> _engine;
	QSize _size;
	int _ratio = 1;

};

} // namespace WhiteUi
