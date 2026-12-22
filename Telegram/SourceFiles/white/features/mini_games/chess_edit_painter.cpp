// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/chess_edit_painter.h"

#include "white/features/mini_games/chess_edit_sky.h"
#include "white/features/mini_games/chess_edit_tools.h"
#include "white/features/mini_games/chess_pieces.h"

#include <QtGui/QFontMetricsF>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <thread>

namespace WhiteFeatures::MiniGames::Chess {
namespace {

constexpr auto kSprite = 384;
constexpr auto kLevels = 3;
constexpr auto kBoardSquare = 192;
constexpr auto kIntroBeats = 1.8;
constexpr auto kSmooth = 280.;
constexpr auto kThickness = 0.2;
constexpr auto kLayers = 14;
constexpr auto kDust = 46;
constexpr auto kShards = 18;
constexpr auto kChainAt = 1.;
constexpr auto kCrackAt = 6.;
constexpr auto kFallAt = 8.;
constexpr auto kMostAhead = 6;
constexpr auto kPlanes = 7;

[[nodiscard]] QColor MarkColor(Mark mark) {
	switch (mark) {
	case Mark::Opening: return QColor(0xF0, 0xA8, 0x70);
	case Mark::Best: return QColor(0x9A, 0xD6, 0x3A);
	case Mark::Excellent: return QColor(0x7C, 0xC4, 0x4C);
	case Mark::Good: return QColor(0x86, 0xB8, 0x86);
	case Mark::Inaccuracy: return QColor(0xF7, 0xC0, 0x45);
	case Mark::Mistake: return QColor(0xFF, 0x86, 0x2B);
	case Mark::Blunder: return QColor(0xF4, 0x23, 0x3C);
	case Mark::Great: return QColor(0x4B, 0xA6, 0xEE);
	case Mark::Brilliant: return QColor(0x22, 0xD6, 0xD0);
	case Mark::Forced: return QColor(0x8B, 0xDF, 0x52);
	}
	return QColor(Qt::white);
}

const auto kRed = QColor(0xF2, 0x1C, 0x38);
const auto kGold = QColor(0xFF, 0xC8, 0x4A);

[[nodiscard]] QImage Blurred(const QImage &image, int tiny, int size) {
	const auto mode = Qt::SmoothTransformation;
	const auto keep = Qt::IgnoreAspectRatio;
	return image.scaled(tiny, tiny, keep, mode).scaled(
		size,
		size,
		keep,
		mode);
}

[[nodiscard]] QImage Filled(QImage image, QColor color) {
	auto p = QPainter(&image);
	p.setCompositionMode(QPainter::CompositionMode_SourceIn);
	p.fillRect(image.rect(), color);
	return image;
}

[[nodiscard]] QImage MakeBoard(QColor light, QColor dark, QColor edge) {
	const auto side = 8 * kBoardSquare;
	auto result = QImage(side, side, QImage::Format_ARGB32_Premultiplied);
	auto p = QPainter(&result);
	for (auto i = 0; i != 64; ++i) {
		const auto x = i % 8;
		const auto y = i / 8;
		const auto base = ((x + y) % 2) ? dark : light;
		// Squares differ a bit, as if the light falls on real wood.
		const auto tone = 97 + int(Rand(i, 7) * 7);
		p.fillRect(
			x * kBoardSquare,
			y * kBoardSquare,
			kBoardSquare,
			kBoardSquare,
			base.lighter(tone));
	}
	p.setPen(QPen(edge, 5.));
	p.setBrush(Qt::NoBrush);
	p.drawRect(QRectF(2.5, 2.5, side - 5., side - 5.));
	p.end();
	for (auto y = 0; y != side; ++y) {
		const auto line = reinterpret_cast<QRgb*>(result.scanLine(y));
		for (auto x = 0; x != side; ++x) {
			const auto grain = int(Rand(x, y) * 7.) - 3;
			const auto add = [&](int value) {
				return std::clamp(value + grain, 0, 255);
			};
			const auto was = line[x];
			line[x] = qRgb(
				add(qRed(was)),
				add(qGreen(was)),
				add(qBlue(was)));
		}
	}
	return result;
}

// A bright line with a soft halo, widths are in squares.
void GlowPath(
		QPainter &p,
		const QPainterPath &path,
		QColor color,
		float64 width,
		float64 opacity) {
	const auto join = Qt::RoundJoin;
	for (const auto &[times, alpha] : {
			std::pair(5.0, 0.10),
			std::pair(2.6, 0.22),
			std::pair(1.0, 1.0) }) {
		const auto pen = QPen(
			Alpha(color, alpha * opacity),
			width * times,
			Qt::SolidLine,
			Qt::RoundCap,
			join);
		p.strokePath(path, pen);
	}
}

[[nodiscard]] QRectF SquareRect(QPointF center) {
	return QRectF(center - QPointF(0.5, 0.5), QSizeF(1., 1.));
}

struct Tone;
[[nodiscard]] QColor Blend(const Tone &tone, float64 part);

struct Tone {
	QColor top;
	QColor bottom;
	QColor glow;
};

QColor Blend(const Tone &tone, float64 part) {
	const auto mix = [&](int a, int b) {
		return int(Mix(float64(a), float64(b), part));
	};
	return QColor(
		mix(tone.top.red(), tone.bottom.red()),
		mix(tone.top.green(), tone.bottom.green()),
		mix(tone.top.blue(), tone.bottom.blue()));
}

// The light behind the piece tells what kind of a move is coming.
[[nodiscard]] Tone ToneOf(Feat feat) {
	switch (feat) {
	case Feat::Mate:
		return { { 255, 176, 120 }, { 226, 26, 48 }, { 255, 40, 52 } };
	case Feat::Sacrifice:
		return { { 255, 214, 112 }, { 240, 82, 24 }, { 255, 84, 24 } };
	case Feat::Promotion:
	case Feat::QueenTaken:
		return { { 255, 240, 170 }, { 238, 160, 30 }, { 255, 170, 40 } };
	default: break;
	}
	return { { 226, 206, 255 }, { 124, 64, 236 }, { 136, 72, 255 } };
}

// Where the glint is, in parts of the piece.
[[nodiscard]] QPointF GlintOf(Piece piece) {
	switch (piece) {
	case Piece::Knight: return { 0.4, 0.33 };
	case Piece::Bishop: return { 0.53, 0.34 };
	case Piece::Rook: return { 0.5, 0.3 };
	case Piece::Queen: return { 0.5, 0.47 };
	case Piece::King: return { 0.5, 0.24 };
	default: return { 0.5, 0.33 };
	}
}

// A dark piece in front of a burning disc, the disc is a half of it.
[[nodiscard]] QImage MakeEmblem(
		const QImage &figure,
		QPointF glint,
		Tone tone) {
	constexpr auto kSide = 640;
	constexpr auto kRadius = 160.;
	auto result = QImage(kSide, kSide, QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);
	auto p = QPainter(&result);
	p.setRenderHints(QPainter::Antialiasing
		| QPainter::SmoothPixmapTransform);
	const auto center = QPointF(kSide / 2., kSide / 2.);
	auto halo = QRadialGradient(center, kSide / 2.);
	halo.setColorAt(0.45, Alpha(tone.glow, 0.75));
	halo.setColorAt(0.62, Alpha(tone.glow, 0.28));
	halo.setColorAt(1., Alpha(tone.glow, 0.));
	p.fillRect(result.rect(), halo);

	auto disc = QPainterPath();
	disc.addEllipse(center, kRadius, kRadius);
	auto fill = QLinearGradient(
		center - QPointF(0., kRadius),
		center + QPointF(0., kRadius));
	fill.setColorAt(0., tone.top);
	fill.setColorAt(1., tone.bottom);
	p.fillPath(disc, fill);
	p.save();
	p.setClipPath(disc);
	for (auto i = 0; i != 26; ++i) {
		// Spots of a moon.
		const auto x = center.x() + kRadius * (2. * Rand(i, 61) - 1.);
		const auto y = center.y() + kRadius * (2. * Rand(i, 62) - 1.);
		const auto dark = Rand(i, 64) < 0.6;
		const auto ink = dark ? tone.bottom.darker(130) : tone.top;
		Glow(p, { x, y }, 18. + 46. * Rand(i, 63), Alpha(ink, 0.3));
	}
	p.restore();
	p.strokePath(disc, QPen(tone.top.lighter(112), 4.));

	const auto size = kRadius * 2.05;
	const auto corner = center - QPointF(size / 2., size * 0.41);
	const auto rect = QRectF(corner, QSizeF(size, size));
	const auto rim = Filled(figure, tone.bottom);
	const auto dark = Filled(figure, QColor(0x12, 0x0C, 0x10));
	p.drawImage(rect.translated(2.5, -2.5), rim);
	p.drawImage(rect, dark);

	const auto eye = corner + glint * size;
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	Glow(p, eye, 46., Alpha(tone.glow, 0.9));
	p.translate(eye);
	p.rotate(-14.);
	p.save();
	p.scale(1., 0.05);
	Glow(p, {}, 120., tone.top);
	p.restore();
	p.scale(1., 0.5);
	Glow(p, {}, 20., Qt::white);
	return result;
}

// Two halves in two colors, the letters grow to the edges.
[[nodiscard]] QImage MakeName(Tone tone) {
	constexpr auto kWide = 1000;
	constexpr auto kTall = 260;
	constexpr auto kText = 800.;
	constexpr auto kLetter = 118.;
	auto font = QFont();
	font.setFamilies({ u"Impact"_q, u"Arial Black"_q, u"Arial"_q });
	font.setPixelSize(200);
	auto parts = std::array<QPainterPath, 2>();
	auto left = 0.;
	for (const auto letter : u"WHITEGRAM"_q) {
		auto &part = parts[(left > 0. && letter == 'G')
			|| !parts[1].isEmpty() ? 1 : 0];
		auto shape = QPainterPath();
		shape.addText(0., 0., font, QString(letter));
		const auto box = shape.boundingRect();
		part.addPath(shape.translated(left - box.left(), 0.));
		left += box.width() + 13.;
	}
	const auto whole = parts[0].boundingRect().united(
		parts[1].boundingRect());
	const auto middle = QPointF(kWide / 2., kTall / 2.);
	for (auto &part : parts) {
		for (auto i = 0; i != part.elementCount(); ++i) {
			const auto &point = part.elementAt(i);
			const auto x = 2. * (point.x - whole.left()) / whole.width()
				- 1.;
			const auto y = (point.y - whole.center().y()) / whole.height();
			const auto grow = 1. + 0.42 * std::pow(std::abs(x), 5.);
			part.setElementPositionAt(
				i,
				middle.x() + x * kText / 2. - y * 10.,
				middle.y() + y * kLetter * grow - x * 6.);
		}
	}
	auto result = QImage(kWide, kTall, QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);
	auto p = QPainter(&result);
	p.setRenderHint(QPainter::Antialiasing);
	auto both = parts[0];
	both.addPath(parts[1]);
	both.setFillRule(Qt::WindingFill);
	const auto join = Qt::MiterJoin;
	const auto cap = Qt::FlatCap;
	for (const auto &[wide, alpha] : {
			std::pair(40., 0.06),
			std::pair(28., 0.10),
			std::pair(18., 0.18) }) {
		const auto ink = Alpha(Qt::black, alpha);
		p.strokePath(
			both.translated(0., 8.),
			QPen(ink, wide, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	}
	const auto edge = QColor(0x1A, 0x10, 0x14);
	for (auto i = 9; i != 0; --i) {
		// The letters are thick.
		p.fillPath(both.translated(0., i), edge);
	}
	p.strokePath(both, QPen(edge, 7., Qt::SolidLine, cap, join));
	const auto height = kLetter * 0.62;
	const auto paint = [&](const QPainterPath &path, auto... stops) {
		auto fill = QLinearGradient(
			middle.x(),
			middle.y() - height,
			middle.x() + 40.,
			middle.y() + height);
		auto at = 0.;
		(fill.setColorAt(std::exchange(at, at + 0.5), stops), ...);
		p.fillPath(path, fill);
		p.strokePath(path, QPen(QColor(255, 255, 255, 90), 1.6));
	};
	paint(
		parts[0],
		QColor(0xFF, 0xFF, 0xFF),
		QColor(0xFB, 0xF4, 0xEA),
		QColor(0xE2, 0xC3, 0x9A));
	paint(parts[1], tone.top.lighter(108), Blend(tone, 0.45), tone.bottom);
	return result;
}

[[nodiscard]] QImage MakeFeat(const QString &text, const QString &family) {
	constexpr auto kWide = 1000;
	constexpr auto kTall = 90;
	auto result = QImage(kWide, kTall, QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);
	auto p = QPainter(&result);
	p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
	auto font = QFont(family);
	font.setPixelSize(36);
	font.setWeight(QFont::Bold);
	font.setLetterSpacing(QFont::AbsoluteSpacing, 5.);
	const auto label = text.toUpper();
	const auto half = QFontMetricsF(font).horizontalAdvance(label) / 2.;
	const auto middle = QPointF(kWide / 2., kTall / 2.);
	const auto draw = [&](QPointF shift, QColor ink) {
		p.setFont(font);
		p.setPen(ink);
		const auto rect = QRectF(0., 0., kWide, kTall);
		p.drawText(rect.translated(shift), Qt::AlignCenter, label);
		p.setPen(Qt::NoPen);
		for (const auto side : { -1., 1. }) {
			const auto from = middle.x() + side * (half + 24.);
			const auto till = from + side * 120.;
			auto line = QLinearGradient(from, 0., till, 0.);
			line.setColorAt(0., ink);
			line.setColorAt(1., Alpha(ink, 0.));
			const auto y = middle.y() + shift.y();
			const auto strip = QRectF(from, y - 1.5, side * 120., 3.);
			p.fillRect(strip.normalized(), line);
			p.setBrush(ink);
			p.drawPolygon(QPolygonF({
				QPointF(from - 9., y),
				QPointF(from, y - 9.),
				QPointF(from + 9., y),
				QPointF(from, y + 9.),
			}));
		}
	};
	draw({ 0., 3. }, QColor(0, 0, 0, 170));
	draw({}, QColor(0xFF, 0xE9, 0xBE));
	return result;
}

} // namespace

struct EditAssets {
	struct Figure {
		std::array<QImage, kLevels> image;
		QImage side;
		QImage shadow;
	};
	std::array<std::array<Figure, 7>, 2> figures;
	QImage board;
	QImage gold;
	QImage red;
	SkyClouds clouds;
};

// What one frame is painted with.
struct EditPainter::Frame {
	float64 now = 0.; // Milliseconds.
	float64 beat = 0.;
	QSizeF size;
	QTransform view;
	float64 unit = 1.; // Pixels in a square.
	Camera camera;
	// The last move that has started, -1 before the first one.
	int index = -1;
	bool landed = false;
	float64 stage = 0.; // The darkness of an accent.
	float64 gold = 0.;
	float64 red = 0.;
	float64 title = 0.; // How much the title of the best move is shown.
};

EditFigures PaintEditFigures() {
	auto result = EditFigures();
	for (const auto color : { Color::White, Color::Black }) {
		for (auto i = int(Piece::Pawn); i <= int(Piece::King); ++i) {
			auto &image = result[int(color)][i];
			image = QImage(
				kSprite,
				kSprite,
				QImage::Format_ARGB32_Premultiplied);
			image.fill(Qt::transparent);
			auto p = QPainter(&image);
			const auto rect = image.rect();
			PaintFigure(p, rect, Piece(i), color, Outline::Board);
		}
	}
	return result;
}

std::shared_ptr<const EditAssets> MakeEditAssets(
		const EditFigures &figures,
		bool bright) {
	auto result = std::make_shared<EditAssets>();
	for (const auto color : { Color::White, Color::Black }) {
		for (auto i = int(Piece::Pawn); i <= int(Piece::King); ++i) {
			auto &figure = result->figures[int(color)][i];
			auto image = figures[int(color)][i];
			figure.shadow = Blurred(Filled(image, Qt::black), 26, 128);
			if (!bright && color == Color::Black) {
				// Black pieces would be lost on the dark board.
				auto p = QPainter(&image);
				p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
				p.fillRect(image.rect(), QColor(0xE6, 0xE2, 0xDC, 48));
			}
			figure.side = Filled(image, QColor(0x24, 0x24, 0x2A)).scaled(
				kSprite / 2,
				kSprite / 2,
				Qt::IgnoreAspectRatio,
				Qt::SmoothTransformation);
			for (auto level = 0; level != kLevels; ++level) {
				figure.image[level] = image.scaled(
					kSprite >> level,
					kSprite >> level,
					Qt::IgnoreAspectRatio,
					Qt::SmoothTransformation);
			}
		}
	}
	result->board = bright
		? MakeBoard(
			QColor(0xEC, 0xEC, 0xEF),
			QColor(0x98, 0x98, 0x9D),
			QColor(0xC8, 0xC8, 0xCE))
		: MakeBoard(
			QColor(0x56, 0x55, 0x56),
			QColor(0x33, 0x32, 0x34),
			QColor(0xB4, 0xB4, 0xB8));
	result->gold = MakeBoard(
		QColor(0xC9, 0xB1, 0x83),
		QColor(0x4B, 0x37, 0x2A),
		QColor(0xE8, 0xC8, 0x80));
	result->red = MakeBoard(
		QColor(0xE2, 0xA9, 0xAE),
		QColor(0x4A, 0x20, 0x2A),
		QColor(0xFF, 0x50, 0x60));
	if (!bright) {
		result->clouds = MakeSkyClouds();
	}
	return result;
}

EditPainter::EditPainter(
	std::shared_ptr<const EditAssets> assets,
	Record record,
	std::vector<Mark> marks,
	EditPlan plan,
	EditBeats beats,
	EditLook look)
: _assets(std::move(assets))
, _record(std::move(record))
, _marks(std::move(marks))
, _plan(std::move(plan))
, _beats(std::move(beats))
, _look(std::move(look)) {
	for (auto i = 0; i != int(_record.moves.size()); ++i) {
		_threats.push_back(
			Threats(_record.positions[i + 1], _record.moves[i].to));
	}
	if (_look.ending == Ending::Mate) {
		_closed = ClosedAround(_record.positions.back(), loser());
	}
	if (_plan.mate && !_look.bright) {
		const auto &board = _record.positions.back();
		const auto solid = [&](int square) {
			const auto cell = board.at(square);
			const auto &figure = _assets->figures[int(cell.color)];
			return MakeSkySolid(figure[int(cell.piece)].image[0]);
		};
		_sky = std::make_shared<const EditSky>(
			_assets->clouds,
			solid(board.kingSquare(loser())),
			solid(_record.moves.back().to));
	}
	if (_plan.hero >= 0) {
		const auto move = _record.moves[_plan.hero];
		const auto cell = _record.positions[_plan.hero].at(move.from);
		const auto piece = (move.promo != Piece::None)
			? move.promo
			: cell.piece;
		const auto tone = ToneOf(FeatOf(_record, _marks, _plan.hero));
		const auto &figure = _assets->figures[0][int(piece)].image[0];
		_emblem = MakeEmblem(figure, GlintOf(piece), tone);
		_name = MakeName(tone);
		_feat = MakeFeat(_look.feat, _look.font);
		_glow = tone.glow;
	}
}

crl::time EditPainter::duration() const {
	return crl::time(_beats.timeOf(_plan.end));
}

Color EditPainter::loser() const {
	return (_look.winner == Color::White) ? Color::Black : Color::White;
}

QPointF EditPainter::pointOf(int square) const {
	const auto x = square % 8;
	const auto y = 7 - square / 8;
	return _look.flipped
		? QPointF(7.5 - x, 7.5 - y)
		: QPointF(x + 0.5, y + 0.5);
}

float64 EditPainter::since(float64 now, float64 beat) const {
	return now - _beats.timeOf(beat);
}

EditPainter::Camera EditPainter::aimAt(int index) const {
	if (index < 0) {
		return { .center = { 4., 4. }, .wide = 8.7 };
	}
	const auto &shot = _plan.shots[index];
	const auto move = _record.moves[index];
	const auto to = pointOf(move.to);
	const auto middle = Mix(pointOf(move.from), to, 0.6);
	const auto side = Rand(index, 11) - 0.5;
	if (shot.accent) {
		return {
			.center = Mix(to, { 4., 4. }, 0.12),
			.wide = 4.3,
			.roll = 9. * side,
		};
	}
	const auto way = pointOf(move.from) - to;
	const auto reach = std::max(std::abs(way.x()), std::abs(way.y()) * 0.75);
	const auto wide = (_look.bright ? 5.7 : 5.2) + 0.9 * Rand(index, 5);
	return {
		.center = Mix(middle, { 4., 4. }, 0.25),
		.wide = std::max(wide, reach + 2.4),
		.roll = 4.5 * side,
	};
}

EditPainter::Camera EditPainter::aim(float64 beat) const {
	const auto between = [](Camera a, Camera b, float64 part) {
		return Camera{
			.center = Mix(a.center, b.center, part),
			.wide = Mix(a.wide, b.wide, part),
			.roll = Mix(a.roll, b.roll, part),
		};
	};
	const auto &shots = _plan.shots;
	if (beat >= _plan.finale - 1. && _look.ending != Ending::Stopped) {
		// The camera goes to the king that has lost, or to the whole board.
		const auto draw = (_look.ending == Ending::Draw);
		const auto king = _record.positions.back().kingSquare(loser());
		const auto whole = Camera{ .center = { 4., 4. }, .wide = 8.9 };
		const auto close = Camera{
			.center = Mix(pointOf(king), { 4., 4. }, 0.1),
			.wide = _plan.mate ? 4.0 : 5.0,
			.roll = _look.bright ? -7. : 3.,
		};
		const auto part = Clamp(beat - _plan.finale + 1.);
		return between(
			aimAt(int(shots.size()) - 1),
			draw ? whole : close,
			part);
	}
	const auto shown = beat - _plan.title;
	if (_plan.hero >= 0 && shown >= 0. && shown < kTitleBeats - 0.5) {
		// The whole board under the title.
		return {
			.center = { 4., 3.1 },
			.wide = 7.8 - 0.15 * shown,
			.roll = -3.,
		};
	}
	const auto next = std::upper_bound(
		shots.begin(),
		shots.end(),
		beat,
		[](float64 beat, const EditShot &shot) { return beat < shot.land; });
	const auto index = int(next - shots.begin());
	if (index == 0 && beat < kIntroBeats) {
		const auto begin = _look.bright
			? Camera{ .center = { 3.4, 5. }, .wide = 5.6, .roll = -14. }
			: Camera{ .center = { 2.4, 3.6 }, .wide = 14., .roll = 9. };
		return between(begin, aimAt(-1), beat / kIntroBeats);
	} else if (index == int(shots.size())) {
		return aimAt(index - 1);
	}
	const auto &shot = shots[index];
	const auto part = (beat - shot.start) / (shot.land - shot.start);
	if (shot.accent && part > -0.25) {
		// The piece is in sight for the whole of its flight.
		const auto move = _record.moves[index];
		const auto from = pointOf(move.from);
		const auto piece = Mix(from, pointOf(move.to), Smooth(part));
		const auto till = aimAt(index);
		const auto begin = Camera{
			.center = Mix(piece, { 4., 4. }, 0.12),
			.wide = 5.6,
			.roll = -till.roll / 2.,
		};
		return between(begin, till, Smooth(part));
	}
	return between(aimAt(index - 1), aimAt(index), Clamp(part));
}

EditPainter::Camera EditPainter::cameraAt(float64 now) const {
	// The mean of the near moments: the camera has no corners in its way.
	constexpr auto kSamples = 9;
	auto result = Camera{ .center = {}, .wide = 0. };
	auto total = 0.;
	for (auto i = 0; i != kSamples; ++i) {
		const auto x = 2. * i / (kSamples - 1.) - 1.;
		const auto weight = 1.05 - x * x;
		const auto time = std::max(now + x * kSmooth, 0.);
		const auto value = aim(_beats.beatAt(time));
		result.center += value.center * weight;
		result.wide += value.wide * weight;
		result.roll += value.roll * weight;
		total += weight;
	}
	result.center /= total;
	result.wide /= total;
	result.roll = result.roll / total + 1.2 * std::sin(now / 1900.);

	// A push at every landing that eases back.
	auto push = 0.;
	auto shake = QPointF();
	for (auto i = 0; i != int(_plan.shots.size()); ++i) {
		const auto &shot = _plan.shots[i];
		const auto passed = since(now, shot.land);
		if (passed < -140.) {
			break;
		} else if (passed > 1800.) {
			continue;
		}
		const auto pace = Clamp(shot.land - shot.start);
		const auto power = shot.accent ? 0.2 : (0.07 * pace);
		push += power * ((passed < 0.)
			? Smooth(1. + passed / 140.)
			: std::exp(-passed / (shot.accent ? 650. : 330.)));
		if (shot.accent && passed > 0.) {
			const auto force = 0.09 * std::exp(-passed / 130.);
			shake += QPointF(
				std::sin(passed / 11.) * force,
				std::cos(passed / 14.) * force);
		}
	}
	if (_plan.mate && _look.bright) {
		const auto passed = since(now, _plan.finale + kFallAt);
		if (passed > 0.) {
			const auto force = 0.16 * std::exp(-passed / 200.);
			shake += QPointF(
				std::sin(passed / 13.) * force,
				std::cos(passed / 10.) * force);
			// The blast throws the camera back.
			push -= 0.5 * EaseOut(passed / 500.);
		} else {
			// It crawls closer while the king is held.
			push += 0.25 * Clamp(1. + passed / _beats.period() / kFallAt);
		}
	}
	result.wide /= std::max(1. + push, 0.3);
	result.center += shake;
	return result;
}

void EditPainter::paintFigure(
		QPainter &p,
		const Frame &f,
		Cell cell,
		QPointF center,
		float64 size,
		float64 angle,
		float64 lift) const {
	const auto &figure = _assets->figures[int(cell.color)][int(cell.piece)];
	const auto was = p.transform();
	p.translate(center);
	const auto rect = QRectF(-size / 2., -size / 2., size, size);
	const auto drop = 0.025 + 0.13 * lift;
	const auto opacity = p.opacity();
	p.setOpacity(opacity * (0.5 - 0.15 * lift));
	p.drawImage(rect.translated(drop * 0.8, drop), figure.shadow);
	p.setOpacity(opacity);
	p.rotate(angle);
	const auto pixels = size * f.unit;
	auto level = 0;
	while (level + 1 < kLevels && (kSprite >> (level + 1)) >= pixels * 0.95) {
		++level;
	}
	p.drawImage(rect, figure.image[level]);
	p.setTransform(was);
}

void EditPainter::paintFlip(
		QPainter &p,
		const Frame &f,
		Cell cell,
		QPointF center,
		float64 size,
		float64 turn,
		float64 angle) const {
	const auto &figure = _assets->figures[int(cell.color)][int(cell.piece)];
	const auto cosine = std::cos(turn);
	const auto sine = std::sin(turn);
	const auto was = p.transform();
	const auto rect = QRectF(-0.5, -0.5, 1., 1.);
	p.translate(center);
	p.rotate(angle);
	p.scale(size, size);
	const auto front = (cosine >= 0.) ? 1. : -1.;
	const auto squeeze = front * std::max(std::abs(cosine), 0.02);
	for (auto i = 0; i <= kLayers; ++i) {
		// From the far side of the body to the near one.
		const auto depth = kThickness * (float64(i) / kLayers - 0.5) * front;
		p.save();
		p.translate(0., -depth * sine);
		p.scale(1., squeeze);
		p.drawImage(rect, (i == kLayers) ? figure.image[0] : figure.side);
		p.restore();
	}
	p.setTransform(was);
}

void EditPainter::paintBoard(QPainter &p, const Frame &f) const {
	const auto rect = QRectF(0., 0., 8., 8.);
	p.drawImage(rect, _assets->board);
	for (const auto &[image, opacity] : {
			std::pair(&_assets->gold, f.gold),
			std::pair(&_assets->red, _look.bright ? f.red : 0.) }) {
		if (opacity > 0.) {
			p.setOpacity(opacity);
			p.drawImage(rect, *image);
			p.setOpacity(1.);
		}
	}
	if (f.stage > 0.) {
		const auto dim = _look.bright ? 0.35 : 0.5;
		p.fillRect(rect, Alpha(Qt::black, dim * f.stage));
	}
}

void EditPainter::paintMarks(QPainter &p, const Frame &f) const {
	const auto edge = 0.004;
	const auto fill = [&](int square, QColor color, float64 opacity) {
		const auto center = pointOf(square);
		p.fillRect(
			SquareRect(center).adjusted(-edge, -edge, edge, edge),
			Alpha(color, opacity));
	};
	for (auto i = std::max(f.index - 5, 0); i <= f.index; ++i) {
		const auto &shot = _plan.shots[i];
		const auto passed = since(f.now, shot.land);
		const auto last = (i + 1 == int(_plan.shots.size()));
		const auto stays = (last && _plan.mate);
		const auto hold = shot.accent ? 620. : 240.;
		const auto fade = shot.accent ? 420. : 320.;
		const auto rise = Clamp(since(f.now, shot.start) / 130.);
		const auto left = stays ? 1. : (1. - Clamp((passed - hold) / fade));
		const auto shown = (passed < 0.) ? (rise * 0.75) : left;
		if (shown <= 0.) {
			continue;
		}
		const auto color = MarkColor(_marks[i]);
		const auto move = _record.moves[i];
		fill(move.from, color, shown * 0.62);
		fill(move.to, color, shown * 0.88);
		if (passed > -60.) {
			const auto &after = _record.positions[i + 1];
			for (const auto square : _threats[i]) {
				const auto king = (after.at(square).piece == Piece::King);
				fill(square, kRed, left * (king ? 0.9 : 0.6));
			}
		}
	}
	if (f.beat < _plan.finale - 2. || _look.ending == Ending::Stopped) {
		return;
	}
	const auto &position = _record.positions.back();
	const auto shown = Smooth((f.beat - _plan.finale + 1.) / 0.7);
	if (_look.ending == Ending::Draw) {
		for (const auto color : { Color::White, Color::Black }) {
			const auto blue = MarkColor(Mark::Great);
			fill(position.kingSquare(color), blue, shown * 0.8);
		}
		return;
	}
	for (const auto square : _closed) {
		const auto order = Rand(square, 3) * 0.6;
		const auto part = Smooth((f.beat - _plan.finale + 1.5 - order) / 0.5);
		const auto center = pointOf(square);
		fill(square, _look.bright ? kRed : kRed.lighter(135), part * 0.62);
		auto cross = QPainterPath();
		const auto arm = 0.12 * EaseBack(part);
		cross.moveTo(center - QPointF(arm, arm));
		cross.lineTo(center + QPointF(arm, arm));
		cross.moveTo(center + QPointF(-arm, arm));
		cross.lineTo(center + QPointF(arm, -arm));
		const auto ink = Alpha(QColor(0x5A, 0x08, 0x16), part * 0.75);
		p.strokePath(
			cross,
			QPen(ink, 0.05, Qt::SolidLine, Qt::RoundCap));
	}
	fill(position.kingSquare(loser()), kRed, shown * 0.92);
	if (_look.ending == Ending::Resign || _look.ending == Ending::Timeout) {
		const auto green = MarkColor(Mark::Best);
		fill(position.kingSquare(_look.winner), green, shown * 0.7);
	}
}

void EditPainter::paintPieces(QPainter &p, const Frame &f) const {
	const auto flying = (f.index >= 0) && !f.landed;
	const auto shown = f.landed ? (f.index + 1) : std::max(f.index, 0);
	const auto &position = _record.positions[shown];
	auto steps = std::vector<Step>();
	auto taken = -1;
	auto gone = 0.;
	if (flying) {
		const auto move = _record.moves[f.index];
		steps = StepsOf(position, move);
		taken = TakenSquare(position, move);
		gone = Clamp(1. + since(f.now, _plan.shots[f.index].land) / 90.);
	}
	const auto over = _plan.mate || _look.ending == Ending::Resign
		|| _look.ending == Ending::Timeout;
	const auto fallen = over
		? _record.positions.back().kingSquare(loser())
		: -1;
	const auto blown = _look.bright
		&& _plan.mate
		&& (f.beat >= _plan.finale + kFallAt);
	const auto last = (f.landed && f.index >= 0)
		? _record.moves[f.index].to
		: -1;
	const auto intro = _look.bright
		? 1.
		: (0.4 + 0.6 * Smooth(f.beat / kIntroBeats));
	for (auto i = 0; i != 64; ++i) {
		const auto cell = position.at(i);
		const auto moving = std::any_of(
			steps.begin(),
			steps.end(),
			[&](Step step) { return step.from == i; });
		if (cell.piece == Piece::None || moving) {
			continue;
		}
		const auto center = pointOf(i);
		auto size = 0.96;
		auto angle = 0.;
		p.setOpacity(intro);
		if (i == taken && gone > 0.) {
			p.setOpacity(intro * (1. - gone));
			size *= 1. - 0.3 * gone;
		}
		if (i == last) {
			// The piece rocks a little after it was put down.
			const auto passed = since(f.now, _plan.shots[f.index].land);
			angle = 7. * std::exp(-passed / 110.) * std::cos(passed / 38.);
			size *= 1. + 0.12 * std::exp(-passed / 90.);
		}
		if (i == fallen && f.landed && f.beat > _plan.finale - 1.5) {
			if (blown) {
				continue;
			}
			const auto tips = !(_plan.mate && _look.bright);
			const auto part = Clamp((f.beat - _plan.finale + 1.) / 1.2);
			angle = tips ? (90. * EaseBack(part)) : 0.;
			if (!tips) {
				const auto crack = f.beat - _plan.finale - kCrackAt;
				const auto shiver = 2.2 * Clamp(crack / 2.);
				angle = shiver * std::sin(f.now / 17.);
			}
		}
		paintFigure(p, f, cell, center, size, angle, 0.);
		p.setOpacity(1.);
	}
}

void EditPainter::paintMoving(QPainter &p, const Frame &f) const {
	if (f.index < 0 || f.landed) {
		return;
	}
	const auto &shot = _plan.shots[f.index];
	const auto &position = _record.positions[f.index];
	const auto move = _record.moves[f.index];
	const auto part = Clamp(
		(f.beat - shot.start) / (shot.land - shot.start));
	const auto steps = StepsOf(position, move);
	for (auto i = int(steps.size()); i-- != 0;) {
		const auto step = steps[i];
		const auto from = pointOf(step.from);
		const auto to = pointOf(step.to);
		const auto eased = Smooth(part);
		const auto lift = std::sin(M_PI * eased);
		auto cell = position.at(step.from);
		const auto center = Mix(from, to, eased);
		if (shot.accent && !i) {
			if (move.promo != Piece::None && part > 0.5) {
				cell.piece = move.promo;
			}
			const auto grow = 0.96 + (_look.bright ? 0.6 : 1.1) * lift;
			const auto raised = center - QPointF(0., 0.35 * lift);
			Glow(p, center, 1.1 + lift, Alpha(Qt::black, 0.45 * lift));
			const auto angle = 16. * lift * (Rand(f.index, 2) - 0.5) * 2.;
			const auto turn = 2. * M_PI * eased;
			paintFlip(p, f, cell, raised, grow, turn, angle);
			continue;
		}
		// The piece leans back behind the hand that carries it.
		const auto speed = 6. * part * (1. - part);
		const auto way = (to.x() - from.x()) + (to.y() - from.y()) * 0.4;
		const auto lean = std::clamp(way * 7., -15., 15.) * speed / 1.5;
		const auto size = 0.96 * (1. + 0.15 * lift);
		paintFigure(p, f, cell, center, size, lean, lift);
	}
}

void EditPainter::paintLight(QPainter &p, const Frame &f) const {
	const auto width = f.size.width();
	auto focus = QPointF(4., 4.);
	if (f.index >= 0) {
		const auto &shot = _plan.shots[f.index];
		const auto move = _record.moves[f.index];
		const auto part = Smooth(
			(f.beat - shot.start) / (shot.land - shot.start));
		focus = Mix(pointOf(move.from), pointOf(move.to), part);
	}
	const auto spot = Mix(
		f.view.map(focus),
		QPointF(width / 2., f.size.height() / 2.),
		_look.bright ? 0.8 : 0.2);
	auto shade = QRadialGradient(spot, width * (_look.bright ? 1.15 : 0.95));
	const auto deep = _look.bright
		? (0.5 + 0.3 * std::max(f.gold, f.red) + 0.2 * f.stage)
		: (0.86 + 0.08 * f.stage);
	shade.setColorAt(0., Alpha(Qt::black, _look.bright ? 0. : 0.02));
	shade.setColorAt(0.3, Alpha(Qt::black, _look.bright ? 0.02 : 0.2));
	shade.setColorAt(0.7, Alpha(Qt::black, deep * 0.62));
	shade.setColorAt(1., Alpha(Qt::black, deep));
	p.fillRect(QRectF(QPointF(), f.size), shade);

	// Colored light from the squares lies over everything.
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	if (!_look.bright) {
		Glow(p, f.view.map(focus), 2.6 * f.unit, QColor(255, 246, 232, 62));
	}
	for (auto i = std::max(f.index - 2, 0); i <= f.index; ++i) {
		const auto &shot = _plan.shots[i];
		const auto passed = since(f.now, shot.land);
		const auto fade = shot.accent ? 900. : 480.;
		const auto pace = Clamp(shot.land - shot.start);
		const auto power = (passed < 0.)
			? 0.35 * Clamp(since(f.now, shot.start) / 200.)
			: (1. - Clamp(passed / fade)) * pace;
		if (power <= 0.) {
			continue;
		}
		const auto center = f.view.map(pointOf(_record.moves[i].to));
		const auto color = MarkColor(_marks[i]);
		const auto wide = (shot.accent ? 2.6 : 1.9) * f.unit;
		const auto bright = _look.bright ? 0.4 : 0.55;
		Glow(p, center, wide, Alpha(color, bright * power));
	}
	if (f.red > 0.) {
		const auto king = _record.positions.back().kingSquare(loser());
		const auto center = f.view.map(pointOf(king));
		Glow(p, center, 3.4 * f.unit, Alpha(kRed, 0.5 * f.red));
	}
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
}

void EditPainter::paintBadge(
		QPainter &p,
		QPointF center,
		float64 radius,
		Mark mark) const {
	const auto color = MarkColor(mark);
	auto light = QRadialGradient(
		center - QPointF(radius * 0.3, radius * 0.4),
		radius * 1.5);
	light.setColorAt(0., color.lighter(128));
	light.setColorAt(1., color.darker(108));
	p.setPen(Qt::NoPen);
	p.setBrush(Alpha(Qt::black, 0.28));
	const auto drop = QPointF(0., radius * 0.14);
	p.drawEllipse(center + drop, radius * 1.05, radius * 1.05);
	p.setBrush(light);
	p.drawEllipse(center, radius, radius);
	p.setBrush(Qt::white);
	const auto text = [&](const QString &value) {
		auto font = QFont(_look.font);
		font.setPixelSize(std::max(int(radius * 1.35), 4));
		font.setWeight(QFont::Black);
		p.setFont(font);
		p.setPen(Qt::white);
		const auto reach = QPointF(radius * 2., radius * 2.);
		p.drawText(
			QRectF(center - reach, center + reach),
			Qt::AlignCenter,
			value);
	};
	const auto line = [&](std::initializer_list<QPointF> points) {
		auto shape = QPolygonF();
		for (const auto point : points) {
			shape.push_back(center + point * radius);
		}
		p.setPen(QPen(
			Qt::white,
			radius * 0.26,
			Qt::SolidLine,
			Qt::RoundCap,
			Qt::RoundJoin));
		p.setBrush(Qt::NoBrush);
		p.drawPolyline(shape);
	};
	switch (mark) {
	case Mark::Best: {
		auto star = QPolygonF();
		for (auto i = 0; i != 10; ++i) {
			const auto angle = (i * 36. - 90.) * M_PI / 180.;
			const auto reach = radius * ((i % 2) ? 0.3 : 0.68);
			const auto ray = QPointF(std::cos(angle), std::sin(angle));
			star.push_back(center + ray * reach);
		}
		p.drawPolygon(star);
	} break;
	case Mark::Excellent:
	case Mark::Good:
		line({ { -0.42, 0.02 }, { -0.1, 0.36 }, { 0.46, -0.34 } });
		break;
	case Mark::Opening:
		for (const auto side : { -1., 1. }) {
			p.drawPolygon(QPolygonF({
				center + QPointF(side * 0.06, -0.3) * radius,
				center + QPointF(side * 0.56, -0.42) * radius,
				center + QPointF(side * 0.56, 0.3) * radius,
				center + QPointF(side * 0.06, 0.44) * radius,
			}));
		}
		break;
	case Mark::Forced:
		line({ { -0.45, 0. }, { 0.45, 0. } });
		line({ { 0.08, -0.36 }, { 0.45, 0. }, { 0.08, 0.36 } });
		break;
	case Mark::Inaccuracy: text(u"?!"_q); break;
	case Mark::Mistake: text(u"?"_q); break;
	case Mark::Blunder: text(u"??"_q); break;
	case Mark::Great: text(u"!"_q); break;
	case Mark::Brilliant: text(u"!!"_q); break;
	}
}

void EditPainter::paintRings(QPainter &p, const Frame &f) const {
	for (auto i = std::max(f.index - 2, 0); i <= f.index; ++i) {
		const auto &shot = _plan.shots[i];
		const auto passed = since(f.now, shot.land);
		const auto pace = shot.land - shot.start;
		if (passed < -90. || pace < 0.5) {
			continue;
		}
		const auto color = MarkColor(_marks[i]);
		const auto center = pointOf(_record.moves[i].to);
		const auto length = shot.accent ? 780. : 460.;
		const auto part = passed / length;
		if (part >= 0. && part < 1.) {
			auto ring = QPainterPath();
			const auto grown = shot.accent ? 0.75 : 0.4;
			const auto radius = 0.55 + grown * EaseOut(part);
			ring.addEllipse(center, radius, radius);
			const auto tone = color.lighter(_look.bright ? 105 : 130);
			GlowPath(p, ring, tone, 0.035 * (1.2 - part), 1. - part);
			// Short sparks run away from the square.
			const auto count = shot.accent ? 22 : 9;
			const auto reach = shot.accent ? 1.5 : 0.8;
			auto sparks = QPainterPath();
			for (auto k = 0; k != count; ++k) {
				const auto angle = 2. * M_PI * Rand(i * 64 + k, 21);
				const auto ray = QPointF(std::cos(angle), std::sin(angle));
				const auto speed = 0.4 + 0.6 * Rand(i * 64 + k, 22);
				const auto way = 0.45 + reach * speed * EaseOut(part);
				const auto tail = 0.13 * (1. - part);
				sparks.moveTo(center + ray * way);
				sparks.lineTo(center + ray * (way + tail));
			}
			GlowPath(p, sparks, tone, 0.014, 1. - part);
		}
		const auto last = (i + 1 == int(_plan.shots.size()));
		const auto hold = (last && _plan.mate)
			? 1500.
			: shot.accent
			? 700.
			: 260.;
		const auto shown = Clamp((passed + 90.) / 200.);
		const auto left = 1. - Clamp((passed - hold) / 220.);
		if (left > 0.) {
			const auto corner = center + QPointF(0.44, -0.44);
			const auto radius = 0.21 * EaseBack(shown);
			p.setOpacity(left);
			if (radius > 0.01) {
				// The text needs whole pixels, so the badge is not scaled.
				const auto was = p.transform();
				p.resetTransform();
				const auto at = was.map(corner);
				if (!_look.bright) {
					p.setCompositionMode(QPainter::CompositionMode_Screen);
					Glow(p, at, radius * f.unit * 2.8, Alpha(color, 0.7));
					p.setCompositionMode(
						QPainter::CompositionMode_SourceOver);
				}
				paintBadge(p, at, radius * f.unit, _marks[i]);
				p.setTransform(was);
			}
			p.setOpacity(1.);
		}
	}
	const auto &position = _record.positions.back();
	const auto shown = (f.beat - _plan.finale) / 0.5;
	if (shown <= 0. || !f.landed) {
		return;
	}
	const auto label = [&](Color king, const QString &text, QColor color) {
		const auto corner = pointOf(position.kingSquare(king))
			+ QPointF(0.44, -0.44);
		const auto was = p.transform();
		p.resetTransform();
		const auto center = was.map(corner);
		const auto radius = 0.23 * f.unit * std::max(EaseBack(shown), 0.01);
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawEllipse(center, radius, radius);
		if (text.isEmpty()) {
			// A clock: the time is over.
			p.setPen(QPen(
				Qt::white,
				radius * 0.18,
				Qt::SolidLine,
				Qt::RoundCap));
			p.setBrush(Qt::NoBrush);
			p.drawEllipse(center, radius * 0.6, radius * 0.6);
			p.drawLine(center, center - QPointF(0., radius * 0.38));
			p.drawLine(center, center + QPointF(radius * 0.26, 0.));
		} else {
			auto font = QFont(_look.font);
			font.setPixelSize(std::max(int(radius * 1.2), 4));
			font.setWeight(QFont::Bold);
			p.setFont(font);
			p.setPen(Qt::white);
			const auto reach = QPointF(radius * 2., radius * 2.);
			p.drawText(
				QRectF(center - reach, center + reach),
				Qt::AlignCenter,
				text);
		}
		p.setTransform(was);
	};
	if (_look.ending == Ending::Draw) {
		label(Color::White, u"\u00BD"_q, MarkColor(Mark::Great));
		label(Color::Black, u"\u00BD"_q, MarkColor(Mark::Great));
	} else if (_look.ending == Ending::Timeout) {
		label(loser(), QString(), kRed);
	} else if (_look.ending == Ending::Resign) {
		label(loser(), u"\u00D7"_q, kRed);
	}
}

void EditPainter::paintGold(QPainter &p, const Frame &f) const {
	if (f.gold <= 0. || f.index < 0) {
		return;
	}
	const auto center = pointOf(_record.moves[f.index].to);
	const auto square = SquareRect(center);
	p.fillRect(square, Alpha(QColor(0xB4, 0x52, 0x10), 0.9 * f.gold));
	auto path = QPainterPath();
	path.addRect(square);
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	Glow(p, center, 2.3, Alpha(kGold, 0.55 * f.gold));
	GlowPath(p, path, kGold.lighter(120), 0.035, f.gold);
	// Bars of an equalizer stand around the square and jump with the beat.
	const auto beat = f.beat * 4.;
	const auto step = int(std::floor(beat));
	const auto part = beat - step;
	const auto pulse = 0.45 + 0.55 * std::exp(-3. * (f.beat
		- std::floor(f.beat)));
	auto bars = QPainterPath();
	constexpr auto kBars = 26;
	for (auto i = 0; i != 4 * kBars; ++i) {
		const auto level = Mix(Rand(i, step), Rand(i, step + 1), part);
		const auto along = (i % kBars + 0.5) / kBars;
		const auto hill = 0.35 + 0.65 * std::sin(M_PI * along);
		const auto height = 0.3 * level * level * pulse * hill;
		const auto put = [&](QPointF from, QPointF out) {
			bars.moveTo(from);
			bars.lineTo(from + out * height);
		};
		switch (i / kBars) {
		case 0: put({ square.x() + along, square.y() }, { 0., -1. }); break;
		case 1: put({ square.right(), square.y() + along }, { 1., 0. }); break;
		case 2:
			put({ square.x() + along, square.bottom() }, { 0., 1. });
			break;
		case 3: put({ square.x(), square.y() + along }, { -1., 0. }); break;
		}
	}
	GlowPath(p, bars, QColor(0xFF, 0xE6, 0x9A), 0.012, f.gold);
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
}

void EditPainter::paintDust(QPainter &p, const Frame &f) const {
	const auto power = std::max({ f.gold, f.red, f.stage * 0.6 });
	if (power <= 0.) {
		return;
	}
	const auto width = f.size.width();
	p.setPen(Qt::NoPen);
	for (auto i = 0; i != kDust; ++i) {
		const auto speed = 0.02 + 0.05 * Rand(i, 31);
		const auto way = Rand(i, 32) + f.now * speed / 1000.;
		const auto drift = 0.02 * std::sin(f.now / 700. + i);
		const auto x = (Rand(i, 33) + drift) * width;
		const auto y = (1. - (way - std::floor(way))) * f.size.height();
		const auto blink = 0.5 + 0.5 * std::sin(f.now / 260. + i * 1.7);
		const auto radius = width * (0.0012 + 0.0022 * Rand(i, 34));
		const auto color = (f.gold > 0.) ? kGold.lighter(130) : Qt::white;
		p.setBrush(Alpha(color, power * 0.6 * blink));
		p.drawEllipse(QPointF(x, y), radius, radius);
	}
}

void EditPainter::paintChains(QPainter &p, const Frame &f) const {
	const auto now = f.beat - _plan.finale;
	const auto square = _record.positions.back().kingSquare(loser());
	const auto king = f.view.map(pointOf(square));
	const auto unit = f.unit;
	const auto blast = now - kFallAt;
	if (blast > 0.6) {
		return;
	}
	for (auto i = 0; i != 4; ++i) {
		const auto part = (now - kChainAt - i + 0.45) / 0.45;
		if (part <= 0.) {
			continue;
		}
		const auto right = (i % 2) ? 1. : -1.;
		const auto down = (i / 2) ? 1. : -1.;
		const auto hook = king + QPointF(right * 0.27, down * 0.16) * unit;
		const auto way = QPointF(right * 0.86, down * 0.5);
		const auto reach = f.size.width() * 0.95;
		// It shoots in from the outside and is torn away by the blast.
		const auto slack = 1. - EaseOut(part);
		const auto torn = (blast > 0.) ? (blast / 0.6) : 0.;
		const auto start = slack * reach + torn * reach;
		const auto shake = std::sin(f.now / 23. + i) * unit * 0.02
			* std::exp(-std::max(part - 1., 0.) * 2.);
		const auto link = unit * 0.25;
		const auto thick = unit * 0.05;
		const auto count = int(reach / (link * 0.72)) + 2;
		const auto angle = std::atan2(way.y(), way.x()) * 180. / M_PI;
		p.save();
		p.translate(hook);
		p.rotate(angle);
		p.setOpacity(1. - torn);
		for (auto k = count; k-- != 0;) {
			const auto along = start + k * link * 0.72;
			const auto sag = std::sin(M_PI * std::min(k / 14., 1.))
				* unit * 0.09 * down * right + shake;
			const auto flat = (k % 2) != 0;
			const auto tall = flat ? (thick * 0.9) : (link * 0.55);
			const auto body = QRectF(along, sag - tall / 2., link, tall);
			const auto radius = tall / 2.;
			auto metal = QLinearGradient(body.topLeft(), body.bottomLeft());
			metal.setColorAt(0., QColor(0xFF, 0xE9, 0x9C));
			metal.setColorAt(0.45, QColor(0xD9, 0x9A, 0x2B));
			metal.setColorAt(1., QColor(0x7A, 0x47, 0x0E));
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(QColor(0x3A, 0x1E, 0x06), thick * 1.7));
			p.drawRoundedRect(body, radius, radius);
			p.setPen(QPen(QBrush(metal), thick));
			p.drawRoundedRect(body, radius, radius);
		}
		p.restore();
		const auto spark = 1. - Clamp((part - 1.) / 1.2);
		if (part >= 1. && spark > 0.) {
			p.setCompositionMode(QPainter::CompositionMode_Screen);
			Glow(p, hook, unit * 0.5, Alpha(kGold, spark));
			p.setCompositionMode(QPainter::CompositionMode_SourceOver);
		}
	}
}

void EditPainter::paintCracks(QPainter &p, const Frame &f) const {
	const auto now = f.beat - _plan.finale;
	const auto grown = Clamp((now - kCrackAt) / (kFallAt - kCrackAt));
	if (now < kCrackAt || now >= kFallAt) {
		return;
	}
	const auto square = _record.positions.back().kingSquare(loser());
	const auto top = pointOf(square) - QPointF(0., 0.4);
	const auto flicker = 0.75 + 0.25 * std::sin(f.now / 31.);
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	for (auto i = 0; i != 3; ++i) {
		auto path = QPainterPath();
		auto point = top + QPointF(0.05 * (i - 1), 0.12 * i);
		path.moveTo(point);
		const auto steps = int(9 * grown);
		for (auto k = 0; k != steps; ++k) {
			const auto turn = (k % 2) ? 1. : -1.;
			const auto side = 0.09 * turn * (0.4 + Rand(i * 16 + k, 41));
			const auto lean = (i - 1) * 0.035;
			point += QPointF(side + lean, 0.085);
			path.lineTo(point);
		}
		GlowPath(
			p,
			path,
			QColor(0xFF, 0xB0, 0x5A),
			i ? 0.012 : 0.022,
			flicker * (i ? 0.7 : 1.));
	}
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
}

void EditPainter::paintShards(QPainter &p, const Frame &f) const {
	const auto passed = since(f.now, _plan.finale + kFallAt);
	if (passed < 0.) {
		return;
	}
	const auto square = _record.positions.back().kingSquare(loser());
	const auto center = pointOf(square);
	const auto cell = _record.positions.back().at(square);
	const auto &image = _assets->figures[int(cell.color)][int(cell.piece)]
		.image[1];
	const auto seconds = passed / 1000.;
	for (auto i = 0; i != kShards; ++i) {
		// A slice of the king between two rays from its middle.
		const auto from = 2. * M_PI * i / kShards;
		const auto till = 2. * M_PI * (i + 1) / kShards;
		const auto inner = (i % 2) ? 0.2 : 0.;
		const auto outer = (i % 2) ? 0.62 : 0.3;
		const auto at = [&](float64 angle, float64 radius) {
			return QPointF(std::cos(angle), std::sin(angle)) * radius;
		};
		auto shape = QPainterPath();
		shape.addPolygon(QPolygonF({
			at(from, inner),
			at(from, outer),
			at((from + till) / 2., outer * 1.12),
			at(till, outer * 0.9),
			at(till, inner),
		}));
		shape.closeSubpath();
		const auto middle = (from + till) / 2.;
		const auto speed = 1.6 + 3.4 * Rand(i, 51);
		const auto slow = 1. - std::exp(-seconds * 2.6);
		const auto way = at(middle, 1.) * (speed * slow / 1.6)
			+ QPointF(0., 0.5 * seconds * seconds);
		p.save();
		p.translate(center + way);
		p.rotate((Rand(i, 52) - 0.5) * 900. * slow);
		p.setClipPath(shape);
		p.setOpacity(1. - Clamp((passed - 900.) / 700.));
		p.drawImage(QRectF(-0.5, -0.5, 1., 1.), image);
		p.restore();
	}
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	const auto part = passed / 900.;
	if (part < 1.) {
		auto ring = QPainterPath();
		const auto radius = 0.4 + 3.6 * EaseOut(part);
		ring.addEllipse(center, radius, radius);
		const auto color = QColor(0xFF, 0x6A, 0x30);
		GlowPath(p, ring, color, 0.09 * (1.1 - part), 1. - part);
		auto rays = QPainterPath();
		for (auto i = 0; i != 60; ++i) {
			const auto angle = 2. * M_PI * Rand(i, 61);
			const auto ray = QPointF(std::cos(angle), std::sin(angle));
			const auto speed = 1. + 2.8 * Rand(i, 62);
			const auto way = 0.3 + speed * EaseOut(part);
			rays.moveTo(center + ray * way);
			rays.lineTo(center + ray * (way + 0.4 * (1. - part)));
		}
		GlowPath(p, rays, kGold, 0.012, 1. - part);
	}
	const auto fire = 1. - Clamp(passed / 420.);
	Glow(p, center, 0.6 + 2.6 * EaseOut(passed / 300.), Alpha(kGold, fire));
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
}

void EditPainter::paintTitle(QPainter &p, const Frame &f) const {
	if (f.title <= 0.) {
		return;
	}
	const auto shown = f.beat - _plan.title;
	const auto width = f.size.width();
	const auto height = f.size.height();
	const auto leave = Smooth((shown - kTitleBeats + 0.55) / 0.55);
	const auto put = [&](
			const QImage &image,
			float64 top,
			float64 wide,
			float64 delay,
			float64 from) {
		const auto part = Clamp((shown - delay) / 0.7);
		const auto zoom = Mix(from, 1., EaseOut(part))
			+ 0.012 * shown
			+ 0.12 * leave;
		const auto size = QSizeF(image.size()) * (width * wide * zoom)
			/ image.width();
		const auto center = QPointF(width / 2., height * top);
		const auto shift = QPointF(size.width() / 2., size.height() / 2.);
		p.setOpacity(Smooth(part * 2.) * (1. - leave));
		p.drawImage(QRectF(center - shift, size), image);
	};
	const auto center = QPointF(width / 2., height * 0.295);
	auto shade = QRadialGradient(center, height * 0.9);
	shade.setColorAt(0., Alpha(Qt::black, 0.42 * f.title));
	shade.setColorAt(1., Alpha(Qt::black, 0.74 * f.title));
	p.fillRect(QRectF(QPointF(), f.size), shade);
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	const auto beat = std::exp(-3. * std::fmod(std::max(shown, 0.), 1.));
	const auto fire = (0.4 + 0.18 * beat) * f.title;
	Glow(p, center, width * 0.75, Alpha(_glow, fire));
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);

	put(_emblem, 0.295, 0.5, 0., 0.4);
	// Paper planes fly out from behind the disc.
	for (auto i = 0; i != kPlanes; ++i) {
		const auto part = Clamp((shown - 0.15 - 0.1 * Rand(i, 71)) / 3.6);
		const auto side = (i % 2) ? 1. : -1.;
		const auto angle = side * (0.75 + 0.95 * Rand(i, 72));
		const auto speed = width * (0.13 + 0.22 * Rand(i, 73));
		const auto way = width * 0.09 + speed * EaseOut(part);
		const auto place = center + QPointF(
			std::sin(angle) * way * 1.25,
			-std::cos(angle) * way * 0.75
				+ width * 0.012 * std::sin(shown * 2.2 + i * 2.));
		const auto size = width * (0.022 + 0.022 * Rand(i, 74));
		p.setOpacity(Smooth(part * 8.) * (1. - leave));
		p.save();
		p.translate(place);
		p.scale(side * size, size);
		p.rotate(-24. + 14. * std::sin(shown * 1.7 + i));
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0x0C, 0x08, 0x0C));
		p.drawPolygon(QPolygonF({
			QPointF(1., -0.35),
			QPointF(-1., 0.1),
			QPointF(-0.35, 0.3),
			QPointF(-0.2, 0.85),
			QPointF(0.05, 0.42),
			QPointF(0.5, 0.62),
		}));
		p.setBrush(Alpha(_glow, 0.55));
		p.drawPolygon(QPolygonF({
			QPointF(1., -0.35),
			QPointF(-0.35, 0.3),
			QPointF(-0.2, 0.85),
			QPointF(-0.12, 0.36),
		}));
		p.restore();
	}
	put(_name, 0.452, 0.92, 0.12, 1.5);
	put(_feat, 0.545, 0.92, 0.4, 1.15);
	p.setOpacity(1.);
}

void EditPainter::paintCard(QPainter &p, const Frame &f) const {
	const auto shown = Smooth(f.beat - _plan.card + 1.);
	if (shown <= 0.) {
		return;
	}
	const auto width = f.size.width();
	const auto height = f.size.height();
	const auto center = QPointF(width / 2., height * 0.42);
	p.setOpacity(shown);
	auto back = QRadialGradient(center, width * 0.95);
	back.setColorAt(0., QColor(0x24, 0x22, 0x2C));
	back.setColorAt(1., QColor(0x07, 0x07, 0x0A));
	p.fillRect(QRectF(QPointF(), f.size), back);

	const auto draw = (_look.ending == Ending::Draw)
		|| (_look.ending == Ending::Stopped);
	const auto color = draw ? MarkColor(Mark::Great) : MarkColor(Mark::Best);
	const auto pop = std::max(EaseBack(f.beat - _plan.card + 0.6), 0.01);
	const auto radius = width * 0.15 * pop;
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	Glow(p, center, radius * 2.6, Alpha(color, 0.5));
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
	p.setPen(QPen(color.lighter(125), width * 0.007));
	p.setBrush(QColor(0x3A, 0x37, 0x46));
	p.drawEllipse(center, radius, radius);
	const auto put = [&](Color side, float64 shift) {
		const auto king = Cell{ Piece::King, side };
		const auto place = center + QPointF(shift * radius, 0.);
		const auto size = radius * (draw ? 1.05 : 1.5);
		paintFlip(p, f, king, place, size, 0., 0.);
	};
	if (draw) {
		put(Color::White, -0.4);
		put(Color::Black, 0.4);
	} else {
		put(_look.winner, 0.);
	}
	const auto line = [&](
			const QString &text,
			float64 top,
			float64 size,
			QColor ink) {
		auto font = QFont(_look.font);
		font.setPixelSize(std::max(int(width * size), 1));
		font.setWeight(QFont::Black);
		const auto wide = QFontMetricsF(font).horizontalAdvance(text);
		if (wide > width * 0.88) {
			font.setPixelSize(std::max(
				int(width * size * width * 0.88 / wide),
				1));
		}
		p.setFont(font);
		p.setPen(ink);
		const auto rect = QRectF(0., height * top, width, height * 0.1);
		p.drawText(rect, Qt::AlignCenter, text);
	};
	const auto tail = Smooth((f.beat - _plan.card) / 0.6);
	p.setOpacity(shown * tail);
	line(_look.title.toUpper(), 0.57, 0.09, Qt::white);
	line(_look.score, 0.65, 0.075, color);
	line(u"Whitegram"_q, 0.86, 0.034, QColor(0xA8, 0xA4, 0xB8));
	p.setOpacity(1.);
}

void EditPainter::strike(QImage &frame, const Frame &f) const {
	const auto last = (_look.bright ? kFallAt : kBlows.back());
	const auto blow = _plan.finale + last;
	// A flash, a radial blur and shifted colors right after a hard landing.
	auto passed = 1000.;
	auto place = QPointF();
	auto tone = QColor(Qt::white);
	if (f.index >= 0 && f.landed && _plan.shots[f.index].accent) {
		passed = since(f.now, _plan.shots[f.index].land);
		place = f.view.map(pointOf(_record.moves[f.index].to));
		tone = MarkColor(_marks[f.index]).lighter(170);
	}
	if (_plan.mate && f.beat >= blow) {
		passed = since(f.now, blow);
		place = _look.bright
			? f.view.map(pointOf(
				_record.positions.back().kingSquare(loser())))
			: QPointF(f.size.width() / 2., f.size.height() / 2.);
		tone = _look.bright
			? QColor(0xFF, 0xE2, 0xA8)
			: QColor(0xE4, 0xE8, 0xF4);
	}
	if (passed >= 260.) {
		return;
	}
	const auto power = 1. - passed / 260.;
	if (passed < 190.) {
		const auto half = frame.scaled(
			frame.size() / 2,
			Qt::IgnoreAspectRatio,
			Qt::FastTransformation);
		auto p = QPainter(&frame);
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		for (auto i = 1; i != 6; ++i) {
			const auto zoom = 1. + 0.035 * i * power;
			auto rect = QRectF(QPointF(), f.size);
			rect.moveTopLeft(place - place * zoom);
			rect.setSize(f.size * zoom);
			p.setOpacity(power / (i + 1.));
			p.drawImage(rect, half);
		}
	}
	const auto shift = int(std::lround(f.size.width() * 0.009 * power));
	if (shift > 0) {
		const auto width = frame.width();
		auto line = std::vector<QRgb>(width);
		for (auto y = 0; y != frame.height(); ++y) {
			const auto row = reinterpret_cast<QRgb*>(frame.scanLine(y));
			std::copy(row, row + width, line.begin());
			for (auto x = 0; x != width; ++x) {
				const auto left = line[std::max(x - shift, 0)];
				const auto right = line[std::min(x + shift, width - 1)];
				row[x] = qRgb(
					qRed(left),
					qGreen(line[x]),
					qBlue(right));
			}
		}
	}
	auto p = QPainter(&frame);
	const auto flash = ((_look.bright || f.beat > blow - 1.) ? 0.5 : 0.75)
		* power * power;
	p.fillRect(frame.rect(), Alpha(tone, flash));
}

void EditPainter::paint(QImage &frame, crl::time now) const {
	auto f = Frame();
	f.now = float64(now);
	f.beat = _beats.beatAt(f.now);
	f.size = QSizeF(frame.size());
	f.camera = cameraAt(f.now);
	f.unit = f.size.width() / f.camera.wide;
	f.view.translate(f.size.width() / 2., f.size.height() / 2.);
	if (_plan.hero >= 0) {
		const auto shown = f.beat - _plan.title;
		f.title = Smooth(shown / 0.45)
			* Smooth((kTitleBeats - shown) / 0.55);
		if (f.title > 0.) {
			// The board leans back.
			f.view.rotate(24. * f.title, Qt::XAxis, f.size.width() * 1.6);
		}
	}
	f.view.rotate(f.camera.roll);
	f.view.scale(f.unit, f.unit);
	f.view.translate(-f.camera.center.x(), -f.camera.center.y());
	const auto &shots = _plan.shots;
	const auto next = std::upper_bound(
		shots.begin(),
		shots.end(),
		f.beat,
		[](float64 beat, const EditShot &shot) { return beat < shot.start; });
	f.index = int(next - shots.begin()) - 1;
	if (f.index >= 0) {
		const auto &shot = shots[f.index];
		const auto passed = since(f.now, shot.land);
		f.landed = (f.beat >= shot.land);
		if (shot.accent) {
			f.stage = f.landed
				? (1. - Clamp(passed / 160.))
				: Smooth((f.beat - shot.start) / 0.6);
			if (_marks[f.index] == Mark::Brilliant && f.landed) {
				const auto hold = _beats.period() * 1.6;
				f.gold = Clamp(passed / 60.)
					* (1. - Clamp((passed - hold) / 300.));
			}
		}
	}
	if (_plan.mate && f.landed && f.index + 1 == int(shots.size())) {
		f.red = Smooth((f.beat - shots.back().land) / 1.5);
	}

	const auto mate = f.beat - _plan.finale;
	const auto sky = _sky && (mate >= kSkyAt);
	if (f.beat >= _plan.card) {
		frame.fill(Qt::black);
	} else if (sky) {
		constexpr auto kShutter = 14.;
		_sky->paint(frame, mate, kShutter / _beats.period());
	} else {
		auto p = QPainter(&frame);
		p.setRenderHints(QPainter::Antialiasing
			| QPainter::SmoothPixmapTransform
			| QPainter::TextAntialiasing);
		const auto back = _look.bright
			? QColor(0x22, 0x21, 0x2C)
			: QColor(0x0B, 0x0B, 0x0C);
		p.fillRect(frame.rect(), back);
		p.setTransform(f.view);
		paintBoard(p, f);
		paintMarks(p, f);
		paintGold(p, f);
		if (_plan.mate && _look.bright && f.landed) {
			paintPieces(p, f);
			paintShards(p, f);
			paintCracks(p, f);
		} else {
			paintPieces(p, f);
		}
		p.resetTransform();
		paintLight(p, f);
		p.setTransform(f.view);
		paintMoving(p, f);
		paintRings(p, f);
		p.resetTransform();
		if (_plan.mate && _look.bright && mate > 0.) {
			paintChains(p, f);
		}
		paintDust(p, f);
		paintTitle(p, f);
		p.end();
	}
	if (f.beat < _plan.card) {
		strike(frame, f);
	}

	auto over = QPainter(&frame);
	over.setRenderHints(QPainter::Antialiasing
		| QPainter::SmoothPixmapTransform);
	const auto width = f.size.width();
	const auto height = f.size.height();
	if (!_look.bright) {
		// Black bars come in on the accents and stay for the sky.
		const auto bars = sky ? 1. : f.stage;
		const auto tall = height * 0.17 * bars;
		over.fillRect(QRectF(0., 0., width, tall), Qt::black);
		over.fillRect(QRectF(0., height - tall, width, tall), Qt::black);
	}
	if (f.beat < _plan.card) {
		auto font = QFont(_look.font);
		font.setPixelSize(std::max(int(width * 0.026), 1));
		font.setWeight(QFont::DemiBold);
		over.setFont(font);
		const auto mark = QRectF(0., height * 0.92, width, height * 0.05);
		const auto name = u"Whitegram"_q;
		over.setPen(Alpha(Qt::black, 0.4));
		over.drawText(mark.translated(0., 2.), Qt::AlignCenter, name);
		over.setPen(Alpha(Qt::white, 0.75));
		over.drawText(mark, Qt::AlignCenter, name);
	}
	paintCard(over, f);
	// Not a black start: the first frame becomes the cover of the video.
	auto black = 0.4 * (1. - Smooth(f.beat / (_look.bright ? 0.6 : 1.6)));
	black = std::max(black, Smooth((f.beat - _plan.end + 1.2) / 1.));
	if (_plan.mate && !_look.bright) {
		// The board goes into the dark and the night comes out of it.
		black = std::max(black, 1. - std::abs(mate - kSkyAt) / 0.7);
	}
	if (black > 0.) {
		over.fillRect(frame.rect(), Alpha(Qt::black, black));
	}
}

EditFrames::EditFrames(
	std::shared_ptr<const EditPainter> painter,
	QSize size,
	int fps)
: _painter(std::move(painter))
, _size(size)
, _fps(fps) {
}

void EditFrames::next(QImage &frame) {
	const auto cores = int(std::thread::hardware_concurrency());
	const auto ahead = std::clamp(cores / 2, 1, kMostAhead);
	while (int(_ready.size()) < ahead) {
		const auto now = crl::time(_index++ * 1000 / _fps);
		const auto paint = [painter = _painter, size = _size, now] {
			auto result = QImage(size, QImage::Format_ARGB32_Premultiplied);
			painter->paint(result, now);
			return result;
		};
		_ready.push_back(std::async(std::launch::async, paint));
	}
	frame = _ready.front().get();
	_ready.pop_front();
}

} // namespace WhiteFeatures::MiniGames::Chess
