/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/ui/components/karaoke_scene.h"

#include "ui/style/style_core.h"
#include "ui/ui_utility.h"

#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <algorithm>
#include <array>
#include <cmath>

namespace WhiteUi {
namespace {

constexpr auto kPi = 3.14159265358979323846;
constexpr auto kPetals = 26;
constexpr auto kNearPetals = 2;
constexpr auto kRays = 64;
constexpr auto kSpeedLines = 38;
constexpr auto kSparks = 22;
constexpr auto kCrackRoots = 4;

// When each petal leaves the flower, the last number first: the gaps open on different sides.
constexpr auto kLeaving = std::array{ 0, 7, 3, 10, 5, 1, 8, 4, 11, 2, 6, 9 };
static_assert(kLeaving.size() == kKaraokePetals);

[[nodiscard]] double Smooth(double t) {
	t = std::clamp(t, 0., 1.);
	return t * t * (3. - 2. * t);
}

[[nodiscard]] double Between(double value, double from, double till) {
	return Smooth((value - from) / (till - from));
}

// A repeatable random number in 0..1.
[[nodiscard]] double Random(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
	auto h = a * 2654435761u ^ (b + 0x9e3779b9u + (a << 6) + (a >> 2));
	h ^= c * 0x85ebca6bu;
	h ^= h >> 15;
	h *= 0x2c1b3c6du;
	h ^= h >> 12;
	return (h % 10000) / 10000.;
}

[[nodiscard]] QColor White(double alpha) {
	return QColor(255, 255, 255, int(255. * std::clamp(alpha, 0., 1.)));
}

[[nodiscard]] QColor Shade(QColor color, double light) {
	return QColor(
		int(color.red() * light),
		int(color.green() * light),
		int(color.blue() * light));
}

[[nodiscard]] QPen RoundPen(QColor color, double width) {
	return QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
}

// The fraction of the way and the number of the pass a repeating thing is on.
struct Pass {
	double way = 0.;
	std::uint32_t number = 0;
};

[[nodiscard]] Pass PassAt(double time) {
	const auto whole = std::floor(time);
	return { time - whole, std::uint32_t(std::int64_t(whole)) };
}

constexpr auto kPetalMargin = 0.12;

// A petal of the given length, its base is in the middle of the bottom side of the picture without margins.
struct PetalLook {
	double length = 1.;
	double line = 1.;
	double outline = 1.;
	std::array<QColor, 3> fill;
	// Pixels of blur, 0 for a sharp petal.
	double blur = 0.;
	// Empty space around the petal, in its lengths.
	double margin = kPetalMargin;
};

[[nodiscard]] QPixmap PetalSprite(const PetalLook &look) {
	const auto ratio = style::DevicePixelRatio();
	const auto side = look.length;
	const auto pixels = std::max(int(std::ceil(side * (1. + 2. * look.margin))), 4);
	auto image = QImage(QSize(pixels, pixels) * ratio, QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	image.fill(Qt::transparent);
	{
		auto p = QPainter(&image);
		p.setRenderHint(QPainter::Antialiasing);
		p.translate(pixels / 2., pixels - side * look.margin);
		auto fill = QLinearGradient(0., 0., 0., -side);
		fill.setColorAt(0., look.fill[0]);
		fill.setColorAt(0.45, look.fill[1]);
		fill.setColorAt(1., look.fill[2]);
		p.setBrush(fill);
		p.setPen(RoundPen(White(look.outline), look.line));
		p.drawPath(QTransform::fromScale(side, side).map(KaraokeScene::PetalPath()));
	}
	if (look.blur > 0.) {
		const auto full = image.size();
		auto side = std::max(int(full.width() / (look.blur * ratio)), 4);
		image.setDevicePixelRatio(1.);
		image = image.scaled(side, side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		// Doubling step by step leaves no stairs on the edge, unlike one large step.
		while (side < full.width()) {
			side = std::min(side * 2, full.width());
			image = image.scaled(side, side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		}
		image.setDevicePixelRatio(ratio);
	}
	return Ui::PixmapFromImage(std::move(image));
}

// WHY: with antialiasing on, Qt draws a turned pixmap as a textured path, ten times slower; the pictures have soft edges already.
void PrepareSprites(QPainter &p) {
	p.setRenderHint(QPainter::Antialiasing, false);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
}

} // namespace

KaraokeFlower KaraokeFlowerAt(double progress, bool living) {
	if (!living) {
		return {};
	}
	const auto q = std::clamp(progress, 0., 1.);
	auto result = KaraokeFlower();
	if (q < 0.6) {
		result.open = 0.15 + 0.85 * Between(q, 0., 0.05);
		result.petals = kKaraokePetals - 10. * std::clamp((q - 0.24) / 0.32, 0., 1.);
	} else {
		result.falling = false;
		result.petals = 2. + 10. * std::clamp((q - 0.64) / 0.08, 0., 1.);
		result.open = (q < 0.74) ? (1. - Between(q, 0.6, 0.66)) : Between(q, 0.74, 0.82);
		result.glow = Between(q, 0.76, 0.86);
	}
	return result;
}

std::optional<KaraokeFact> KaraokeFactFor(const QString &line) {
	struct Stem {
		const char *text;
		KaraokeFact fact;
	};
	static constexpr auto kStems = std::array<Stem, 33>{ {
		{ "любов", KaraokeFact::Love },
		{ "любл", KaraokeFact::Love },
		{ "любит", KaraokeFact::Love },
		{ "любим", KaraokeFact::Love },
		{ "сердц", KaraokeFact::Love },
		{ "чувств", KaraokeFact::Love },
		{ "love", KaraokeFact::Love },
		{ "heart", KaraokeFact::Love },
		{ "цвет", KaraokeFact::Petals },
		{ "лепест", KaraokeFact::Petals },
		{ "роза", KaraokeFact::Petals },
		{ "розы", KaraokeFact::Petals },
		{ "ветер", KaraokeFact::Petals },
		{ "ветр", KaraokeFact::Petals },
		{ "увя", KaraokeFact::Petals },
		{ "flower", KaraokeFact::Petals },
		{ "wind", KaraokeFact::Petals },
		{ "поезд", KaraokeFact::Speed },
		{ "скорост", KaraokeFact::Speed },
		{ "мчи", KaraokeFact::Speed },
		{ "машин", KaraokeFact::Speed },
		{ "гонк", KaraokeFact::Speed },
		{ "рельс", KaraokeFact::Speed },
		{ "speed", KaraokeFact::Speed },
		{ "drive", KaraokeFact::Speed },
		{ "далек", KaraokeFact::Distance },
		{ "далёк", KaraokeFact::Distance },
		{ "километр", KaraokeFact::Distance },
		{ "дорог", KaraokeFact::Distance },
		{ "уеха", KaraokeFact::Distance },
		{ "город", KaraokeFact::Distance },
		{ "расстоян", KaraokeFact::Distance },
		{ "away", KaraokeFact::Distance },
	} };
	for (const auto &stem : kStems) {
		const auto text = QString::fromUtf8(stem.text);
		const auto at = line.indexOf(text, 0, Qt::CaseInsensitive);
		if (at >= 0 && (!at || !line[at - 1].isLetter())) {
			return stem.fact;
		}
	}
	return std::nullopt;
}

QPainterPath KaraokeScene::PetalPath() {
	// One petal of length 1 from its base at the origin up, bent like a blade of a fan.
	auto result = QPainterPath(QPointF(0., 0.));
	result.cubicTo(QPointF(-0.24, -0.10), QPointF(-0.60, -0.62), QPointF(-0.20, -0.93));
	result.cubicTo(QPointF(-0.10, -1.01), QPointF(0.02, -1.02), QPointF(0.10, -0.97));
	result.cubicTo(QPointF(0.52, -0.72), QPointF(0.30, -0.20), QPointF(0., 0.));
	result.closeSubpath();
	return result;
}

void KaraokeScene::tick(double dt, double energy, bool playing) {
	_energy += (energy - _energy) * (1. - std::exp(-dt / 0.4));
	_clock += dt;
	_wind += dt * (playing ? (0.35 + 1.3 * _energy) : 0.12);
	const auto loud = (playing && _energy > 0.5) ? 1. : 0.;
	_crackLevel += (loud - _crackLevel) * (1. - std::exp(-dt / (loud ? 0.5 : 2.5)));
}

double KaraokeScene::drive() const {
	return 0.3 + 0.7 * Between(_energy, 0.3, 0.75);
}

void KaraokeScene::preparePetals(double radius, double unit, QColor tone, double glow) {
	const auto step = int(std::ceil(std::clamp(glow, 0., 1.) * 16.));
	const auto key = std::tuple(
		int(std::ceil(radius)),
		int(std::lround(unit * 1000.)),
		tone.rgb(),
		step);
	if (!_shades[0].isNull() && _shadesKey == key) {
		return;
	}
	_shadesKey = key;
	const auto light = step / 16.;
	for (auto i = 0; i != int(_shades.size()); ++i) {
		const auto vary = 0.9 + 0.05 * i;
		const auto shade = [&](double dark) {
			return Shade(tone, std::min((dark + (1. - dark) * light * 0.8) * vary * (1. + 0.1 * light), 1.));
		};
		_shades[i] = PetalSprite({
			.length = std::ceil(radius),
			.line = std::max(2.4 * unit, 0.6),
			.outline = 0.92,
			.fill = { shade(0.34), shade(0.6), shade(0.88) },
		});
	}
}

void KaraokeScene::paintFlower(
		QPainter &p,
		const QRectF &box,
		const KaraokeFlower &flower,
		QColor color,
		double unit,
		double beat) {
	if (box.isEmpty()) {
		return;
	}
	const auto tone = color.isValid() ? color : QColor(236, 236, 238);
	const auto radius = std::min(box.width() / 2.2, box.height() * 0.33);
	const auto closed = 1. - flower.open;
	const auto sway = std::sin(_clock * 0.9) + 0.5 * std::sin(_clock * 1.7 + 1.);
	const auto center = QPointF(
		box.center().x() + radius * (0.035 * sway - 0.05 * closed),
		box.top() + radius * (1.12 + 0.12 * closed));
	const auto foot = QPointF(box.center().x() + radius * 0.22, box.bottom());
	preparePetals(radius, unit, tone, flower.glow);

	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	auto stem = QPainterPath(center);
	const auto tall = foot.y() - center.y();
	stem.cubicTo(
		center + QPointF(-radius * 0.02, tall * 0.4),
		foot + QPointF(radius * 0.2, -tall * 0.35),
		foot);
	p.setBrush(Qt::NoBrush);
	p.setPen(RoundPen(Shade(tone, 0.58), std::max(3.2 * unit, 0.6)));
	p.drawPath(stem);

	if (flower.glow > 0.) {
		const auto reach = radius * (1.5 + 0.1 * beat);
		auto halo = QRadialGradient(center, reach);
		const auto light = [&](double alpha) {
			auto result = tone;
			result.setAlphaF(alpha * flower.glow);
			return result;
		};
		halo.setColorAt(0., light(0.55));
		halo.setColorAt(0.62, light(0.34 + 0.16 * beat));
		halo.setColorAt(1., light(0.));
		p.setPen(Qt::NoPen);
		p.setBrush(halo);
		p.drawEllipse(center, reach, reach);
	}

	p.translate(center);
	const auto opacity = p.opacity();
	const auto scale = 1. + 0.035 * beat;
	const auto petal = [&](int index, double angle, double length) {
		const auto &sprite = _shades[(index * 2) % int(_shades.size())];
		const auto side = sprite.width() / double(sprite.devicePixelRatio());
		p.save();
		p.rotate(angle);
		p.scale(
			scale * length * (1. - 0.3 * closed),
			scale * length * (1. - 0.22 * closed));
		p.drawPixmap(
			QPointF(-side / 2., std::ceil(radius) * kPetalMargin - side),
			sprite);
		p.restore();
	};
	const auto turn = 4. * sway + 14. * closed;
	const auto angleOf = [&](int index) {
		const auto full = index * 360. / kKaraokePetals;
		const auto signedAngle = (full > 180.) ? (full - 360.) : full;
		// A closed flower folds its petals up into a bud.
		return turn + signedAngle * (0.1 + 0.9 * flower.open);
	};
	// A bud hides its outer petals behind the middle one.
	static constexpr auto kAround = std::array{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
	static constexpr auto kFolded = std::array{ 6, 5, 7, 4, 8, 3, 9, 2, 10, 1, 11, 0 };
	static_assert(kAround.size() == kKaraokePetals);
	p.save();
	PrepareSprites(p);
	for (const auto i : (flower.open > 0.5) ? kAround : kFolded) {
		const auto hold = std::clamp(flower.petals - kLeaving[i], 0., 1.);
		if (hold >= 1.) {
			petal(i, angleOf(i), 1.);
		} else if (hold > 0. && !flower.falling) {
			petal(i, angleOf(i), hold);
		}
	}
	if (const auto hold = flower.petals - std::floor(flower.petals)
		; flower.falling && hold > 0.) {
		const auto away = 1. - hold;
		const auto order = int(flower.petals);
		const auto index = int(std::find(begin(kLeaving), end(kLeaving), order) - begin(kLeaving));
		p.setOpacity(opacity * (1. - Between(away, 0.55, 1.)));
		p.translate(-radius * 2.6 * away * away, radius * (1.3 * away * away - 0.35 * away));
		petal(index, angleOf(index) - 170. * away, 1. - 0.35 * away);
	}
	p.restore();
	const auto heart = radius * 0.12 * (0.25 + 0.75 * flower.open);
	p.setPen(QPen(White(0.9), std::max(2.2 * unit, 0.5)));
	p.setBrush(Shade(tone, 0.06 + 0.8 * flower.glow));
	p.drawEllipse(QPointF(), heart, heart);
	p.restore();
}

void KaraokeScene::paintPetals(QPainter &p, const Frame &frame, double strength) {
	if (_petal.isNull() || _petalUnit != frame.unit) {
		_petalUnit = frame.unit;
		const auto unit = frame.unit;
		_petal = PetalSprite({
			.length = std::max(46. * unit, 4.),
			.line = std::max(unit, 0.5),
			.outline = 0.55,
			.fill = { QColor(96, 96, 98), QColor(150, 150, 152), QColor(228, 228, 230) },
		});
		// A petal next to the camera is out of focus.
		_petalNear = PetalSprite({
			.length = std::max(190. * unit, 8.),
			.line = 2.4 * unit,
			.outline = 0.8,
			.fill = { QColor(96, 96, 98), QColor(140, 140, 142), QColor(196, 196, 198) },
			.blur = 5. * std::max(unit, 0.5),
			.margin = 0.3,
		});
	}
	const auto w = frame.size.width();
	const auto h = frame.size.height();
	const auto nearby = int(std::lround(kNearPetals * std::min(strength, 1.5)));
	const auto count = int(std::lround(kPetals * strength * (frame.fast ? 0.5 : 1.)));
	p.save();
	PrepareSprites(p);
	const auto opacity = p.opacity();
	for (auto i = 0; i != nearby + count; ++i) {
		const auto close = (i < nearby);
		const auto seed = std::uint32_t(i + (close ? 400 : 0));
		const auto speed = (close ? 0.16 : 0.09) + 0.13 * Random(seed, 1, 1);
		const auto pass = PassAt(_wind * speed + Random(seed, 2, 1));
		const auto lane = Random(seed, 3, pass.number);
		const auto x = w * (1.14 - 1.28 * pass.way);
		const auto y = h * (lane * 1.1 - 0.12 + 0.16 * pass.way)
			+ h * 0.035 * std::sin(_wind * 1.6 + lane * 20.);
		const auto spin = _wind * (70. + 110. * Random(seed, 4, 1)) + 360. * lane;
		const auto tumble = std::cos(_wind * (1.1 + Random(seed, 5, 1)) + lane * 9.);
		const auto size = close ? 1. : (0.45 + 0.75 * Random(seed, 6, pass.number));
		const auto &sprite = close ? _petalNear : _petal;
		const auto side = sprite.width() / double(sprite.devicePixelRatio());
		p.save();
		p.setOpacity(opacity * (close ? 0.6 : (0.45 + 0.5 * Random(seed, 7, pass.number))));
		p.translate(x, y);
		p.rotate(-spin);
		p.scale(size * (0.35 + 0.65 * std::abs(tumble)), size);
		p.drawPixmap(QPointF(-side / 2., -side / 2.), sprite);
		p.restore();
	}
	p.restore();
}

void KaraokeScene::paintStreak(QPainter &p, QPointF from, QPointF to, double width, bool fade) {
	constexpr auto kLength = 256;
	constexpr auto kHeight = 8;
	if (_streak.isNull()) {
		auto image = QImage(kLength, kHeight, QImage::Format_ARGB32_Premultiplied);
		image.fill(Qt::transparent);
		{
			auto q = QPainter(&image);
			auto ends = QLinearGradient(0., 0., kLength, 0.);
			ends.setColorAt(0., White(0.));
			ends.setColorAt(0.3, White(1.));
			ends.setColorAt(0.7, White(1.));
			ends.setColorAt(1., White(0.));
			q.fillRect(0, kHeight / 4, kLength, kHeight / 2, ends);
		}
		_streak = Ui::PixmapFromImage(std::move(image));
	}
	const auto line = QLineF(from, to);
	p.save();
	p.translate(from);
	p.rotate(-line.angle());
	p.drawPixmap(
		QRectF(0., -width, line.length(), 2. * width),
		_streak,
		fade
			? QRectF(0., 0., kLength, kHeight)
			: QRectF(kLength * 0.35, 0., kLength * 0.3, kHeight));
	p.restore();
}

void KaraokeScene::paintRays(QPainter &p, const Frame &frame, double strength) {
	const auto center = QPointF(frame.size.width() / 2., frame.size.height() / 2.);
	const auto reach = std::hypot(center.x(), center.y());
	const auto count = int(std::lround(kRays * std::min(strength, 1.5) * (frame.fast ? 0.5 : 1.)));
	const auto power = std::min(strength, 1.) * Between(_energy, 0.2, 0.75);
	if (power <= 0.) {
		return;
	}
	p.save();
	PrepareSprites(p);
	const auto opacity = p.opacity();
	for (auto i = 0; i != count; ++i) {
		const auto seed = std::uint32_t(i);
		const auto pass = PassAt(_wind * (0.7 + 0.9 * Random(seed, 1, 9)) + Random(seed, 2, 9));
		const auto angle = 2. * kPi * Random(seed, 3, pass.number);
		const auto from = reach * (0.36 + 0.6 * pass.way * pass.way);
		const auto length = reach * (0.05 + 0.3 * pass.way) * (0.4 + 0.6 * Random(seed, 4, pass.number));
		const auto direction = QPointF(std::cos(angle), std::sin(angle));
		p.setOpacity(opacity
			* power
			* std::sin(kPi * pass.way)
			* (0.25 + 0.45 * Random(seed, 5, pass.number)));
		paintStreak(
			p,
			center + direction * from,
			center + direction * (from + length),
			std::max((1.2 + 2. * pass.way) * frame.unit, 0.8),
			true);
	}
	p.restore();
}

void KaraokeScene::paintSpeedLines(QPainter &p, const Frame &frame, double strength) const {
	const auto w = frame.size.width();
	const auto h = frame.size.height();
	const auto count = int(std::lround(kSpeedLines * std::min(strength, 1.5) * (frame.fast ? 0.5 : 1.)));
	const auto power = std::min(strength, 1.) * drive();
	for (auto i = 0; i != count; ++i) {
		const auto seed = std::uint32_t(i);
		const auto pass = PassAt(_wind * (0.5 + 0.9 * Random(seed, 1, 5)) + Random(seed, 2, 5));
		const auto length = w * (0.06 + 0.3 * Random(seed, 3, pass.number));
		const auto left = w - (w + length) * pass.way;
		const auto top = h * Random(seed, 4, pass.number);
		const auto thick = std::max((1. + 1.8 * Random(seed, 5, pass.number)) * frame.unit, 0.5);
		const auto alpha = (0.1 + 0.34 * Random(seed, 6, pass.number)) * power;
		auto fade = QLinearGradient(left, 0., left + length, 0.);
		fade.setColorAt(0., White(0.));
		fade.setColorAt(0.12, White(alpha));
		fade.setColorAt(1., White(0.));
		p.fillRect(QRectF(left, top, length, thick), fade);
	}
}

void KaraokeScene::paintSparks(QPainter &p, const Frame &frame, double strength) const {
	static const auto star = [] {
		auto result = QPainterPath(QPointF(0., -1.));
		for (const auto &[to, by] : {
				std::pair(QPointF(1., 0.), QPointF(0.16, -0.16)),
				std::pair(QPointF(0., 1.), QPointF(0.16, 0.16)),
				std::pair(QPointF(-1., 0.), QPointF(-0.16, 0.16)),
				std::pair(QPointF(0., -1.), QPointF(-0.16, -0.16)) }) {
			result.quadTo(by, to);
		}
		return result;
	}();
	const auto w = frame.size.width();
	const auto h = frame.size.height();
	const auto count = int(std::lround(kSparks * strength));
	p.save();
	p.setPen(Qt::NoPen);
	for (auto i = 0; i != count; ++i) {
		const auto seed = std::uint32_t(i);
		const auto pass = PassAt(_clock * (0.16 + 0.14 * Random(seed, 1, 7)) + Random(seed, 2, 7));
		const auto shine = std::sin(kPi * pass.way);
		const auto size = (6. + 11. * Random(seed, 3, pass.number)) * frame.unit * (0.6 + 0.4 * shine);
		p.save();
		p.translate(
			w * Random(seed, 4, pass.number),
			h * (Random(seed, 5, pass.number) - 0.04 * pass.way));
		p.rotate(18. * std::sin(_clock + i));
		p.scale(size, size);
		p.setBrush(White(shine * (0.28 + 0.4 * frame.beat)));
		p.drawPath(star);
		p.restore();
	}
	p.restore();
}

void KaraokeScene::growCracks() {
	// Branches run from the edges inside; the numbers are fixed, so the picture is the same every time.
	struct Tip {
		QPointF point;
		double angle = 0.;
		double width = 1.;
		double at = 0.;
		int depth = 0;
	};
	const auto roots = std::array<Tip, kCrackRoots>{ {
		{ { 0.14, 1.02 }, -62., 3.4 },
		{ { 0.36, -0.02 }, 118., 3. },
		{ { 1.02, 0.2 }, 160., 3.2 },
		{ { 0.8, 1.02 }, -118., 2.8 },
	} };
	auto seed = std::uint32_t(1);
	auto tips = std::vector<Tip>(begin(roots), end(roots));
	while (!tips.empty()) {
		auto tip = tips.back();
		tips.pop_back();
		while (tip.at < 1. && tip.width > 0.4) {
			++seed;
			const auto step = 0.024 + 0.03 * Random(seed, 1, 21);
			tip.angle += 46. * (Random(seed, 2, 21) - 0.5);
			const auto radians = tip.angle * kPi / 180.;
			const auto to = tip.point + QPointF(step * std::cos(radians) * 9. / 16., step * std::sin(radians));
			_cracks.push_back({ tip.point, to, tip.width, tip.at });
			tip.point = to;
			tip.at += 0.085;
			tip.width *= 0.88;
			if (tip.depth < 3 && Random(seed, 3, 21) < 0.34) {
				auto branch = tip;
				branch.angle += (Random(seed, 4, 21) < 0.5) ? -42. : 42.;
				branch.width *= 0.7;
				++branch.depth;
				tips.push_back(branch);
			}
		}
	}
}

void KaraokeScene::paintCracks(QPainter &p, const Frame &frame, double strength) {
	if (_cracks.empty()) {
		growCracks();
	}
	const auto w = frame.size.width();
	const auto h = frame.size.height();
	const auto reach = 0.4 + 0.6 * _crackLevel;
	const auto power = std::min(strength, 2.) * (0.2 + 0.28 * _crackLevel + 0.12 * frame.beat);
	p.save();
	PrepareSprites(p);
	const auto opacity = p.opacity();
	for (const auto &crack : _cracks) {
		const auto grown = std::clamp((reach - crack.at) / 0.085, 0., 1.);
		if (grown <= 0.) {
			continue;
		}
		const auto from = QPointF(crack.from.x() * w, crack.from.y() * h);
		const auto to = QPointF(crack.to.x() * w, crack.to.y() * h);
		p.setOpacity(opacity * std::min(power * (1. - 0.5 * crack.at), 1.));
		paintStreak(
			p,
			from,
			from + (to - from) * grown,
			std::max(crack.width * frame.unit, 0.7),
			false);
	}
	p.restore();
}

void PaintKaraokeHeartline(
		QPainter &p,
		const QRectF &rect,
		const std::vector<float> &samples,
		int head,
		double shift,
		QColor color,
		double width,
		bool dot) {
	const auto count = int(samples.size());
	if (count < 3 || rect.isEmpty()) {
		return;
	}
	const auto step = rect.width() / (count - 2);
	const auto middle = rect.top() + rect.height() * 0.72;
	const auto point = [&](int index) {
		const auto value = double(samples[(head + index) % count]);
		// The sensor noise of the widgets would make a screen-wide line tremble.
		const auto clean = std::copysign(std::max(std::abs(value) - 0.07, 0.), value);
		return QPointF(
			rect.left() + step * (index - shift),
			middle - clean * rect.height() * 0.62);
	};
	p.save();
	p.setClipRect(rect.adjusted(0., -rect.height(), width * 4., rect.height()), Qt::IntersectClip);
	p.setBrush(Qt::NoBrush);
	const auto opacity = p.opacity();
	// WHY: one stroke across the window takes Qt several milliseconds, the same line in short parts a fraction of one.
	const auto stroke = [&](QColor solid, double thick) {
		constexpr auto kPart = 16;
		p.setPen(QPen(solid, thick, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
		for (auto from = 0; from < count - 1; from += kPart) {
			const auto till = std::min(from + kPart, count - 1);
			auto part = QPainterPath(point(from));
			for (auto i = from + 1; i <= till; ++i) {
				part.lineTo(point(i));
			}
			// The oldest part of the line fades away.
			p.setOpacity(opacity * std::min((from + kPart) / double(kPart * 3), 1.));
			p.drawPath(part);
		}
	};
	if (dot) {
		// WHY: a solid darker line around instead of a translucent glow, Qt blends translucent strokes five times slower.
		stroke(Shade(color, 0.3), width * 3.2);
	}
	stroke(color, width);
	p.setOpacity(opacity);
	if (dot) {
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawEllipse(point(count - 1), width * 2., width * 2.);
	}
	p.restore();
}

void PaintKaraokeHeart(QPainter &p, QPointF center, double size, QColor color) {
	const auto half = size / 2.;
	auto path = QPainterPath(center + QPointF(0., half * 0.9));
	path.cubicTo(
		center + QPointF(-half * 1.5, -half * 0.1),
		center + QPointF(-half * 0.8, -half * 1.25),
		center + QPointF(0., -half * 0.4));
	path.cubicTo(
		center + QPointF(half * 0.8, -half * 1.25),
		center + QPointF(half * 1.5, -half * 0.1),
		center + QPointF(0., half * 0.9));
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	p.drawPath(path);
}

void PaintKaraokePin(QPainter &p, QPointF center, double size, QColor color) {
	const auto half = size / 2.;
	auto path = QPainterPath(center + QPointF(0., half));
	path.cubicTo(
		center + QPointF(-half * 0.95, half * 0.1),
		center + QPointF(-half * 0.85, -half),
		center + QPointF(0., -half));
	path.cubicTo(
		center + QPointF(half * 0.85, -half),
		center + QPointF(half * 0.95, half * 0.1),
		center + QPointF(0., half));
	path.addEllipse(center + QPointF(0., -half * 0.3), half * 0.26, half * 0.26);
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	p.drawPath(path);
}

} // namespace WhiteUi
