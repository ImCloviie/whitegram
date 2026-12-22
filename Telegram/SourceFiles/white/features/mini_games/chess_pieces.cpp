// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/chess_pieces.h"

#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QTransform>

#include <array>
#include <cmath>
#include <map>
#include <tuple>
#include <vector>

namespace WhiteFeatures::MiniGames::Chess {
namespace {

// Everything is measured in parts of the square.
constexpr auto kOutline = 0.027;
constexpr auto kIconOutline = 0.045;
constexpr auto kCut = 0.034;
constexpr auto kSeam = 0.02;
constexpr auto kShade = 0.07;
constexpr auto kLight = 0.03;
constexpr auto kFootTop = 0.755;
constexpr auto kFootBottom = 0.885;
// Qt cuts curves into too few pieces when a whole path is one unit wide.
constexpr auto kPrecision = 1000.;
// All pieces of a board and of the lists, with some sizes of an animation.
constexpr auto kCacheLimit = 96;

struct Tone {
	QColor fill;
	QColor shade;
	QColor light;
	QColor line;
};

struct Figure {
	QPainterPath body;
	// Small parts of the body that are left without a shadow.
	QPainterPath tops;
	// The right side of the body in shadow, the left one in light.
	QPainterPath shade;
	QPainterPath light;
	// Soft borders between the parts.
	QPainterPath seams;
	// Cuts and eyes, as dark as the outline.
	QPainterPath cuts;
	QPainterPath dots;
};

// A step of a contour: a line, or a curve with two control points.
struct Step {
	Step(QPointF to) : to(to), line(true) {
	}
	Step(QPointF c1, QPointF c2, QPointF to) : c1(c1), c2(c2), to(to) {
	}

	QPointF c1;
	QPointF c2;
	QPointF to;
	bool line = false;
};

// The right half goes from top to bottom, x is the distance from the middle.
void AddSymmetric(
		QPainterPath &path,
		QPointF start,
		const std::vector<Step> &steps) {
	const auto right = [](QPointF p) { return QPointF(0.5 + p.x(), p.y()); };
	const auto left = [](QPointF p) { return QPointF(0.5 - p.x(), p.y()); };
	path.moveTo(right(start));
	for (const auto &step : steps) {
		if (step.line) {
			path.lineTo(right(step.to));
		} else {
			path.cubicTo(right(step.c1), right(step.c2), right(step.to));
		}
	}
	path.lineTo(left(steps.back().to));
	for (auto i = int(steps.size()); i-- != 0;) {
		const auto to = left(i ? steps[i - 1].to : start);
		if (steps[i].line) {
			path.lineTo(to);
		} else {
			path.cubicTo(left(steps[i].c2), left(steps[i].c1), to);
		}
	}
	path.closeSubpath();
}

void AddCircle(QPainterPath &path, QPointF center, float64 radius) {
	path.addEllipse(center, radius, radius);
}

void AddBar(
		QPainterPath &path,
		float64 half,
		float64 top,
		float64 bottom,
		float64 radius) {
	path.addRoundedRect(
		QRectF(0.5 - half, top, 2 * half, bottom - top),
		radius,
		radius);
}

void AddSeam(QPainterPath &path, float64 half, float64 top) {
	path.moveTo(0.5 - half, top);
	path.lineTo(0.5 + half, top);
}

void AddFoot(Figure &figure, float64 half) {
	AddBar(figure.body, half, kFootTop, kFootBottom, 0.04);
	AddSeam(figure.seams, half - 0.05, kFootTop);
}

void MakePawn(Figure &figure) {
	AddCircle(figure.body, { 0.5, 0.335 }, 0.128);
	AddBar(figure.body, 0.145, 0.45, 0.515, 0.03);
	AddSymmetric(figure.body, { 0.075, 0.49 }, {
		{ { 0.085, 0.61 }, { 0.12, 0.67 }, { 0.20, 0.74 } },
		{ { 0.24, 0.775 }, { 0.255, 0.80 }, { 0.255, 0.85 } },
		{ { 0.255, 0.875 }, { 0.245, 0.885 }, { 0.225, 0.885 } },
	});
	AddSeam(figure.seams, 0.09, 0.515);
}

void MakeRook(Figure &figure) {
	AddSymmetric(figure.body, { 0., 0.17 }, {
		{ { 0.056, 0.17 } },
		{ { 0.056, 0.22 } },
		{ { 0.118, 0.22 } },
		{ { 0.118, 0.17 } },
		{ { 0.218, 0.17 } },
		{ { 0.218, 0.29 } },
		{ { 0.218, 0.325 }, { 0.155, 0.335 }, { 0.15, 0.375 } },
		{ { 0.168, 0.65 } },
		{ { 0.175, 0.70 }, { 0.215, 0.72 }, { 0.22, 0.78 } },
	});
	AddFoot(figure, 0.275);
	AddSeam(figure.seams, 0.135, 0.35);
}

void MakeKnight(Figure &figure) {
	auto &path = figure.body;
	path.moveTo(0.43, 0.125);
	path.cubicTo({ 0.47, 0.145 }, { 0.51, 0.165 }, { 0.55, 0.18 });
	path.cubicTo({ 0.73, 0.245 }, { 0.80, 0.44 }, { 0.765, 0.79 });
	path.lineTo(0.275, 0.79);
	path.cubicTo({ 0.27, 0.65 }, { 0.35, 0.585 }, { 0.43, 0.515 });
	path.cubicTo({ 0.455, 0.49 }, { 0.465, 0.47 }, { 0.465, 0.445 });
	path.cubicTo({ 0.42, 0.475 }, { 0.375, 0.475 }, { 0.335, 0.49 });
	path.cubicTo({ 0.30, 0.505 }, { 0.285, 0.55 }, { 0.245, 0.55 });
	path.cubicTo({ 0.195, 0.55 }, { 0.16, 0.51 }, { 0.165, 0.465 });
	path.cubicTo({ 0.17, 0.42 }, { 0.225, 0.39 }, { 0.245, 0.335 });
	path.cubicTo({ 0.265, 0.275 }, { 0.30, 0.235 }, { 0.36, 0.205 });
	path.lineTo(0.365, 0.14);
	path.cubicTo({ 0.37, 0.105 }, { 0.40, 0.11 }, { 0.43, 0.125 });
	path.closeSubpath();
	AddFoot(figure, 0.285);
	AddCircle(figure.dots, { 0.375, 0.315 }, 0.024);
	AddCircle(figure.dots, { 0.222, 0.468 }, 0.012);
}

void MakeBishop(Figure &figure) {
	AddCircle(figure.tops, { 0.5, 0.15 }, 0.05);
	AddSymmetric(figure.body, { 0., 0.175 }, {
		{ { 0.10, 0.235 }, { 0.175, 0.335 }, { 0.17, 0.44 } },
		{ { 0.165, 0.50 }, { 0.135, 0.54 }, { 0.10, 0.575 } },
	});
	AddBar(figure.body, 0.165, 0.555, 0.62, 0.03);
	AddSymmetric(figure.body, { 0.085, 0.60 }, {
		{ { 0.095, 0.68 }, { 0.14, 0.72 }, { 0.22, 0.78 } },
	});
	AddFoot(figure, 0.285);
	AddSeam(figure.seams, 0.11, 0.62);
	figure.cuts.moveTo(0.605, 0.285);
	figure.cuts.lineTo(0.53, 0.395);
}

void MakeQueen(Figure &figure) {
	AddSymmetric(figure.body, { 0., 0.18 }, {
		{ { 0.075, 0.43 } },
		{ { 0.165, 0.215 } },
		{ { 0.19, 0.455 } },
		{ { 0.32, 0.285 } },
		{ { 0.25, 0.60 } },
		{ { 0.235, 0.66 }, { 0.225, 0.70 }, { 0.235, 0.78 } },
	});
	for (const auto side : { -1, 1 }) {
		AddCircle(figure.tops, { 0.5 + side * 0.17, 0.19 }, 0.043);
		AddCircle(figure.tops, { 0.5 + side * 0.335, 0.265 }, 0.043);
	}
	AddCircle(figure.tops, { 0.5, 0.15 }, 0.046);
	AddFoot(figure, 0.285);
	AddSeam(figure.seams, 0.20, 0.635);
}

void MakeKing(Figure &figure) {
	AddBar(figure.tops, 0.034, 0.075, 0.38, 0.012);
	AddBar(figure.tops, 0.098, 0.13, 0.198, 0.012);
	AddSymmetric(figure.body, { 0., 0.37 }, {
		{ { 0.04, 0.31 }, { 0.11, 0.285 }, { 0.18, 0.285 } },
		{ { 0.32, 0.285 }, { 0.365, 0.41 }, { 0.30, 0.505 } },
		{ { 0.255, 0.57 }, { 0.225, 0.62 }, { 0.235, 0.78 } },
	});
	AddFoot(figure, 0.285);
	AddSeam(figure.seams, 0.20, 0.635);
	figure.seams.moveTo(0.5, 0.40);
	figure.seams.lineTo(0.5, 0.56);
}

[[nodiscard]] Figure MakeFigure(Piece piece) {
	auto result = Figure();
	switch (piece) {
	case Piece::Pawn: MakePawn(result); break;
	case Piece::Knight: MakeKnight(result); break;
	case Piece::Bishop: MakeBishop(result); break;
	case Piece::Rook: MakeRook(result); break;
	case Piece::Queen: MakeQueen(result); break;
	case Piece::King: MakeKing(result); break;
	case Piece::None: return result;
	}
	const auto scale = QTransform::fromScale(kPrecision, kPrecision);
	for (const auto path : {
			&result.body,
			&result.tops,
			&result.seams,
			&result.cuts,
			&result.dots }) {
		*path = scale.map(*path);
	}
	const auto moved = [&](float64 by, float64 down) {
		return result.body.translated(by * kPrecision, down * kPrecision);
	};
	result.body.setFillRule(Qt::WindingFill);
	result.tops.setFillRule(Qt::WindingFill);
	result.body = result.body.simplified();
	result.shade = result.body.subtracted(moved(-kShade, -kShade / 3));
	result.light = result.body.subtracted(moved(kLight, kLight / 2));
	result.body = result.body.united(result.tops);
	return result;
}

[[nodiscard]] const Figure &FigureFor(Piece piece) {
	static const auto figures = std::array<Figure, 7>{
		MakeFigure(Piece::None),
		MakeFigure(Piece::Pawn),
		MakeFigure(Piece::Knight),
		MakeFigure(Piece::Bishop),
		MakeFigure(Piece::Rook),
		MakeFigure(Piece::Queen),
		MakeFigure(Piece::King),
	};
	return figures[int(piece)];
}

[[nodiscard]] Tone ToneFor(Color color) {
	return (color == Color::White)
		? Tone{
			.fill = QColor(0xF9, 0xF9, 0xF8),
			.shade = QColor(0xD6, 0xD5, 0xD1),
			.light = QColor(0xFF, 0xFF, 0xFF),
			.line = QColor(0x45, 0x43, 0x40),
		}
		: Tone{
			.fill = QColor(0x5B, 0x59, 0x56),
			.shade = QColor(0x46, 0x44, 0x41),
			.light = QColor(0x75, 0x73, 0x6F),
			.line = QColor(0x26, 0x25, 0x23),
		};
}

// Slow, about 3 ms: curves with a wide round line.
[[nodiscard]] QImage RenderFigure(
		Piece piece,
		Color color,
		Outline outline,
		int side) {
	auto result = QImage(side, side, QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);
	auto p = QPainter(&result);
	const auto &figure = FigureFor(piece);
	const auto icon = (outline == Outline::Icon);
	const auto outlined = (outline != Outline::None);
	auto tone = ToneFor(color);
	if (icon && color == Color::Black) {
		tone.line = QColor(0xA8, 0xA6, 0xA2);
	}
	const auto stroke = [&](const QPainterPath &path, QColor c, float64 width) {
		p.strokePath(
			path,
			QPen(c, width * kPrecision, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	};
	p.setRenderHint(QPainter::Antialiasing);
	p.scale(side / kPrecision, side / kPrecision);
	if (outlined) {
		// The inner half of the line is covered by the body.
		stroke(
			figure.body,
			tone.line,
			2 * (icon ? kIconOutline : kOutline));
	}
	p.fillPath(figure.body, tone.fill);
	if (outlined) {
		p.fillPath(figure.light, tone.light);
		p.fillPath(figure.shade, tone.shade);
	}
	stroke(figure.seams, tone.shade, kSeam);
	stroke(figure.cuts, tone.line, kCut);
	p.fillPath(figure.dots, tone.line);
	p.end();
	return result;
}

} // namespace

void PaintFigure(
		QPainter &p,
		QRectF square,
		Piece piece,
		Color color,
		Outline outline) {
	const auto side = int(std::ceil(
		square.width() * p.device()->devicePixelRatioF()));
	if (piece == Piece::None || side <= 0) {
		return;
	}
	using Key = std::tuple<Piece, Color, Outline, int>;
	static auto cache = std::map<Key, QImage>();
	const auto key = Key(piece, color, outline, side);
	auto i = cache.find(key);
	if (i == end(cache)) {
		if (cache.size() >= kCacheLimit) {
			cache.clear();
		}
		i = cache.emplace(
			key,
			RenderFigure(piece, color, outline, side)).first;
	}
	const auto smooth = p.testRenderHint(QPainter::SmoothPixmapTransform);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.drawImage(square, i->second);
	p.setRenderHint(QPainter::SmoothPixmapTransform, smooth);
}

} // namespace WhiteFeatures::MiniGames::Chess
