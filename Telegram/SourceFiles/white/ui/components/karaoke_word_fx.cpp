// This is the source code of Whitegram for Desktop.
//
// Copyright @Whitegram, 2026
#include "white/ui/components/karaoke_word_fx.h"

#include "white/ui/components/karaoke_icons.h"
#include "ui/image/image_prepare.h"
#include "ui/ui_utility.h"
#include "styles/style_basic.h"

#include <QtGui/QFontMetricsF>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <array>
#include <cmath>

namespace WhiteUi {
namespace {

namespace Words = ::Whitegram::Music::Words;
using Effect = Words::Effect;

constexpr auto kPi = 3.14159265358979;
// The brightness of a word that is not sung yet.
constexpr auto kDim = 0.34;
constexpr auto kEdgeLayers = 18;
constexpr auto kRainbowSteps = 8;
constexpr auto kNoIcon = KaraokeIcon::Count;

enum class Motion {
	None,
	Float,
	Sway,
	Punch,
	Settle,
	Fade,
};

enum class Sparks {
	None,
	Stars,
	Embers,
	Dust,
	Flakes,
	Rain,
	Drops,
	Sleep,
};

struct Look {
	std::array<QRgb, 3> colors = {};
	KaraokeIcon icon = kNoIcon;
	Sparks sparks = Sparks::None;
	Motion motion = Motion::None;
	double lean = 0.;
	bool sheen = false;
};

constexpr auto kLean = 0.15;

[[nodiscard]] Look LookOf(Effect effect) {
	using Icon = KaraokeIcon;
	static constexpr auto kPearl = std::array<QRgb, 3>{ 0xFFFFFFFF, 0xFFEDE8FF, 0xFFC9C2EE };
	static constexpr auto kSteel = std::array<QRgb, 3>{ 0xFFFFFFFF, 0xFFD9E1EE, 0xFFA3B0C6 };
	static constexpr auto kGold = std::array<QRgb, 3>{ 0xFFFFF1B8, 0xFFFFC766, 0xFFFF9A7A };
	static constexpr auto kRose = std::array<QRgb, 3>{ 0xFFFFD6E7, 0xFFFF93BE, 0xFFFF7BA8 };
	static constexpr auto kRed = std::array<QRgb, 3>{ 0xFFFFC9C0, 0xFFFF8583, 0xFFFF5D6C };
	static constexpr auto kSky = std::array<QRgb, 3>{ 0xFFDDECFF, 0xFFA3C9FF, 0xFF7DB0FF };
	static constexpr auto kNight = std::array<QRgb, 3>{ 0xFFF3EEFF, 0xFFD0BFFF, 0xFFA89AFF };
	static constexpr auto kAsh = std::array<QRgb, 3>{ 0xFFFFFFFF, 0xFFE8E7F0, 0xFFC6C4D8 };
	switch (effect) {
	case Effect::Name: return { .colors = kPearl, .sparks = Sparks::Stars, .sheen = true };
	case Effect::Broken: return { .colors = { 0xFFFFFFFF, 0xFFFFC4D3, 0xFFF0B4D2 }, .icon = Icon::BrokenHeart };
	case Effect::Blood: return { .colors = { 0xFFFFC4BE, 0xFFFF7D84, 0xFFFF5767 }, .sparks = Sparks::Drops };
	case Effect::Love: return { .colors = kRose, .icon = Icon::Heart };
	case Effect::Forever: return { .colors = kPearl, .sparks = Sparks::Stars, .lean = kLean };
	case Effect::Death: return { .colors = kAsh, .sparks = Sparks::Dust, .motion = Motion::Fade };
	case Effect::Grave: return { .colors = kAsh, .motion = Motion::Settle };
	case Effect::Vanish: return { .colors = { 0xFFFFFFFF, 0xFFE3E0F6, 0xFFBDB6E2 }, .sparks = Sparks::Dust, .motion = Motion::Fade };
	case Effect::Tears: return { .colors = kSky, .sparks = Sparks::Drops };
	case Effect::Sad: return { .colors = { 0xFFE6ECFA, 0xFFB4C4EA, 0xFF8CA3DC } };
	case Effect::Snow: return { .colors = { 0xFFF4FAFF, 0xFFCFE8FF, 0xFF9CD0FF }, .sparks = Sparks::Flakes };
	case Effect::Cold: return { .colors = { 0xFFFFFFFF, 0xFFCFF0FF, 0xFF8FD0F5 }, .icon = Icon::Snow, .sheen = true };
	case Effect::Rain: return { .colors = kSky, .sparks = Sparks::Rain };
	case Effect::Bolt: return { .colors = { 0xFFFFFFFF, 0xFFD5E2FF, 0xFF93B6FF }, .icon = Icon::Bolt, .motion = Motion::Punch };
	case Effect::Fire: return { .colors = { 0xFFFFE08A, 0xFFFFA455, 0xFFFF6B4D }, .sparks = Sparks::Embers };
	case Effect::Angel: return { .colors = { 0xFFFFFFFF, 0xFFFFF3D6, 0xFFE3D6FF }, .sparks = Sparks::Stars, .motion = Motion::Float, .sheen = true };
	case Effect::Gold: return { .colors = kGold, .sparks = Sparks::Stars, .sheen = true };
	case Effect::Sun: return { .colors = { 0xFFFFF9DE, 0xFFFFE69A, 0xFFFFC864 }, .icon = Icon::Sun, .sheen = true };
	case Effect::Star: return { .colors = { 0xFFFFFFFF, 0xFFFFF0C2, 0xFFD9C8FF }, .sparks = Sparks::Stars };
	case Effect::Moon: return { .colors = { 0xFFFFFDF0, 0xFFE8DFFF, 0xFFB3A6FF }, .icon = Icon::Moon };
	case Effect::Night: return { .colors = kNight, .sparks = Sparks::Stars };
	case Effect::Sleep: return { .colors = { 0xFFE4F0FF, 0xFFAFCDFF, 0xFF98A8FF }, .sparks = Sparks::Sleep };
	case Effect::Dark: return { .colors = { 0xFFE9E0F8, 0xFFBDA6E6, 0xFF9179CC }, .sparks = Sparks::Dust };
	case Effect::Cut: return { .colors = kSteel, .sheen = true };
	case Effect::Blast: return { .colors = { 0xFFFFFFFF, 0xFFFFE0B0, 0xFFFFA36B }, .motion = Motion::Punch };
	case Effect::Target: return { .colors = kRed };
	case Effect::Anger: return { .colors = kRed, .motion = Motion::Punch };
	case Effect::Crown: return { .colors = kGold, .icon = Icon::Crown, .sheen = true };
	case Effect::Diamond: return { .colors = { 0xFFFFFFFF, 0xFFD2F5FF, 0xFFA0DEF8 }, .icon = Icon::Diamond, .sheen = true };
	case Effect::Money: return { .colors = { 0xFFE8FFE9, 0xFFA2ECB5, 0xFF5CD592 }, .icon = Icon::Banknote };
	case Effect::Sea: return { .colors = { 0xFFE3FBFF, 0xFF97E1F2, 0xFF5BBDEA }, .icon = Icon::Wave };
	case Effect::Fly: return { .colors = { 0xFFFFFFFF, 0xFFD6EEFF, 0xFFA8D8FF }, .motion = Motion::Float, .lean = kLean };
	case Effect::Rocket: return { .colors = kNight, .icon = Icon::Rocket, .motion = Motion::Float };
	case Effect::Butterfly: return { .colors = { 0xFFFFE3F6, 0xFFE4B4FF, 0xFFB3A8FF }, .icon = Icon::Butterfly };
	case Effect::Balloon: return { .colors = { 0xFFFFE0E6, 0xFFFFA6B4, 0xFFFF8AA8 }, .icon = Icon::Balloon, .motion = Motion::Float };
	case Effect::Dance: return { .colors = { 0xFFFFD6EC, 0xFFDDB0FF, 0xFFA5B8FF }, .icon = Icon::Music, .motion = Motion::Sway };
	case Effect::Music: return { .colors = { 0xFFFFD6EC, 0xFFDDB0FF, 0xFFA5B8FF }, .icon = Icon::Music };
	case Effect::Run: return { .colors = kPearl, .lean = kLean };
	case Effect::Leave: return { .colors = kPearl, .lean = kLean };
	case Effect::Flower: return { .colors = { 0xFFFFD3DA, 0xFFFF8FA5, 0xFFF76B90 }, .icon = Icon::Flower };
	case Effect::Skull: return { .colors = kAsh, .icon = Icon::Skull };
	case Effect::Smoke: return { .colors = kAsh, .icon = Icon::Cigarette };
	case Effect::Glass: return { .colors = { 0xFFFFDCE6, 0xFFF29AB8, 0xFFD0709C }, .icon = Icon::Glass };
	case Effect::Pill: return { .colors = kPearl, .icon = Icon::Pill };
	case Effect::Key: return { .colors = { 0xFFFFF4CF, 0xFFF6D68C, 0xFFE0B070 }, .icon = Icon::Key };
	case Effect::Chain: return { .colors = kSteel, .icon = Icon::Chain };
	case Effect::Car: return { .colors = kSteel, .icon = Icon::Car };
	case Effect::Letter: return { .colors = kPearl, .icon = Icon::Envelope };
	case Effect::Phone: return { .colors = kPearl, .icon = Icon::Phone };
	case Effect::Camera: return { .colors = kPearl, .icon = Icon::Camera };
	case Effect::Gift: return { .colors = kRose, .icon = Icon::Gift };
	case Effect::Coffee: return { .colors = { 0xFFFFF0DE, 0xFFEBC9A4, 0xFFD0A078 }, .icon = Icon::Coffee };
	case Effect::Dice: return { .colors = kPearl, .icon = Icon::Dice };
	case Effect::Idea: return { .colors = { 0xFFFFF9DE, 0xFFFFE69A, 0xFFFFC864 }, .icon = Icon::Bulb };
	case Effect::Eye: return { .colors = kPearl, .icon = Icon::Eye };
	case Effect::Ready: return { .colors = { 0xFFE8FFF0, 0xFFB4F0CB, 0xFF7FDDB0 }, .icon = Icon::Check };
	case Effect::Ask: return { .colors = kPearl, .lean = kLean };
	case Effect::Fool: return { .colors = kPearl };
	case Effect::Circle: return { .colors = kPearl };
	case Effect::Number: return { .colors = kPearl };
	case Effect::Underline: return { .colors = kPearl };
	case Effect::None:
	case Effect::Count: break;
	}
	return { .colors = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF } };
}

// WHY: the light colours of the dark scene are lost on white, the same hues go deep there.
[[nodiscard]] QColor Tone(QRgb rgb, bool paper) {
	const auto color = QColor::fromRgb(rgb);
	if (!paper) {
		return color;
	}
	const auto saturation = color.hsvSaturationF();
	return QColor::fromHsvF(
		std::max(color.hsvHueF(), 0.f),
		std::min(saturation * 1.9f + (saturation > 0.03f ? 0.25f : 0.f), 0.92f),
		color.valueF() * (0.3f + 0.42f * std::min(saturation * 3.f, 1.f)));
}

[[nodiscard]] double Smooth(double t) {
	t = std::clamp(t, 0., 1.);
	return t * t * (3. - 2. * t);
}

[[nodiscard]] double Fraction(double value) {
	return value - std::floor(value);
}

[[nodiscard]] double Hash(int seed, int k) {
	auto x = std::uint32_t(seed) * 2654435761u ^ std::uint32_t(k + 1) * 40503u;
	x ^= x >> 13;
	x *= 0x5bd1e995u;
	x ^= x >> 15;
	return (x & 0xFFFFu) / 65535.;
}

// A short hit: up in the first moments, then down for the rest of the second.
[[nodiscard]] double Hit(double seconds, double speed) {
	const auto x = seconds * speed;
	return (x > 0.) ? (x * std::exp(1. - x)) : 0.;
}

[[nodiscard]] QImage EmptyImage(QSizeF size) {
	const auto ratio = style::DevicePixelRatio();
	auto result = QImage(
		QSize(std::max(int(std::ceil(size.width())), 1), std::max(int(std::ceil(size.height())), 1)) * ratio,
		QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(ratio);
	result.fill(Qt::transparent);
	return result;
}

enum class Mote {
	Dot,
	Star,
	Streak,
};

// A white spark that is tinted here once per colour and only scaled later.
[[nodiscard]] const QPixmap &MotePixmap(Mote mote, QRgb color) {
	static auto cache = QHash<quint64, QPixmap>();
	const auto key = (quint64(int(mote)) << 32) | color;
	auto i = cache.constFind(key);
	if (i == cache.cend()) {
		const auto side = (mote == Mote::Dot) ? 14. : 48.;
		const auto center = QPointF(side / 2., side / 2.);
		auto image = EmptyImage({ (mote == Mote::Streak) ? (side / 8.) : side, side });
		auto p = QPainter(&image);
		p.setRenderHint(QPainter::Antialiasing);
		p.setPen(Qt::NoPen);
		auto clear = QColor::fromRgb(color);
		clear.setAlpha(0);
		if (mote == Mote::Dot) {
			auto light = QRadialGradient(center, side / 2.);
			light.setColorAt(0., QColor::fromRgb(color));
			light.setColorAt(0.45, QColor::fromRgb(color));
			light.setColorAt(1., clear);
			p.setBrush(light);
			p.drawEllipse(center, side / 2., side / 2.);
		} else if (mote == Mote::Star) {
			auto star = QPainterPath();
			const auto r = side / 2. - 1.;
			const auto waist = r * 0.13;
			star.moveTo(center - QPointF(0., r));
			star.quadTo(center + QPointF(waist, -waist), center + QPointF(r, 0.));
			star.quadTo(center + QPointF(waist, waist), center + QPointF(0., r));
			star.quadTo(center + QPointF(-waist, waist), center - QPointF(r, 0.));
			star.quadTo(center + QPointF(-waist, -waist), center - QPointF(0., r));
			p.setBrush(QColor::fromRgb(color));
			p.drawPath(star);
		} else {
			auto light = QLinearGradient(0., 0., 0., side);
			light.setColorAt(0., clear);
			light.setColorAt(1., QColor::fromRgb(color));
			p.setBrush(light);
			p.drawRoundedRect(QRectF(1., 0., side / 8. - 2., side - 1.), side / 16. - 1., side / 16. - 1.);
		}
		p.end();
		i = cache.insert(key, Ui::PixmapFromImage(std::move(image)));
	}
	return *i;
}

void PaintMote(QPainter &p, Mote mote, QRgb color, QPointF center, QSizeF size, double opacity) {
	if (opacity <= 0.01 || size.width() <= 0.) {
		return;
	}
	const auto &pixmap = MotePixmap(mote, color);
	const auto was = p.opacity();
	p.setOpacity(was * std::min(opacity, 1.));
	p.drawPixmap(
		QRectF(center - QPointF(size.width() / 2., size.height() / 2.), size),
		pixmap,
		QRectF(pixmap.rect()));
	p.setOpacity(was);
}

[[nodiscard]] double Highest(const std::vector<float> &heights, double from, double till) {
	auto result = 0.f;
	const auto last = int(heights.size()) - 1;
	for (auto x = std::clamp(int(from), 0, std::max(last, 0)); x <= std::min(int(till), last); ++x) {
		result = std::max(result, heights[x]);
	}
	return result;
}

// Draws through rects that grow with t from 0 to 1, the opacity falls smoothly towards the largest one.
// WHY: rects side by side share a pixel on their borders and it shines through, nested ones have no seams.
void Layers(QPainter &p, Fn<QRectF(double)> rect, double opacity, const Fn<void()> &draw) {
	const auto shown = [&](int k) {
		return (k < kEdgeLayers) ? (opacity * (1. - Smooth(double(k) / kEdgeLayers))) : 0.;
	};
	const auto was = p.opacity();
	for (auto k = kEdgeLayers - 1; k >= 0; --k) {
		const auto clip = rect(double(k) / kEdgeLayers);
		if (clip.width() <= 0.) {
			break;
		}
		p.save();
		p.setOpacity(was * (1. - (1. - shown(k)) / (1. - shown(k + 1))));
		p.setClipRect(clip, Qt::IntersectClip);
		draw();
		p.restore();
	}
}

[[nodiscard]] QString TextKey(const KaraokeWord &word) {
	return word.text + QChar(0x1F) + QString::number(word.font.pixelSize()) + QChar(word.font.weight() + 0x20);
}

} // namespace

QImage SafeBlur(QImage &&image, int radius) {
	auto result = Images::BlurLargeImage(std::move(image), radius);
	if (result.format() != QImage::Format_ARGB32_Premultiplied) {
		return result;
	}
	for (auto y = 0; y != result.height(); ++y) {
		auto line = reinterpret_cast<QRgb*>(result.scanLine(y));
		for (auto x = 0; x != result.width(); ++x) {
			const auto pixel = line[x];
			const auto a = qAlpha(pixel);
			line[x] = qRgba(
				std::min(qRed(pixel), a),
				std::min(qGreen(pixel), a),
				std::min(qBlue(pixel), a),
				a);
		}
	}
	return result;
}

void KaraokeWordPainter::clear() {
	_sprites.clear();
}

QBrush KaraokeWordPainter::Gradient(Effect effect, QPointF baseline, double width, double em, bool paper) {
	// The light comes from the top left, so the colour runs along the word and a little down.
	auto result = QLinearGradient(baseline + QPointF(0., -0.72 * em), baseline + QPointF(std::max(width, em), 0.1 * em));
	const auto look = LookOf(effect);
	result.setColorAt(0., Tone(look.colors[0], paper));
	result.setColorAt(0.5, Tone(look.colors[1], paper));
	result.setColorAt(1., Tone(look.colors[2], paper));
	return result;
}

void KaraokeWordPainter::Reveal(QPainter &p, QPointF baseline, double width, double em, double progress, Fn<void()> draw) {
	if (progress <= 0.) {
		return;
	} else if (progress >= 1.) {
		draw();
		return;
	}
	const auto length = width + 0.16 * em;
	const auto feather = std::min(0.75 * em, length);
	const auto solid = baseline.x() - 0.05 * em - feather + (length + feather) * progress;
	const auto top = baseline.y() - 2. * em;
	const auto left = baseline.x() - em;
	Layers(p, [&](double t) {
		return QRectF(left, top, solid + feather * t - left, 3.5 * em);
	}, 1., draw);
}

auto KaraokeWordPainter::makeText(const KaraokeWord &word, Kind kind, int phase) const -> Sprite {
	const auto look = LookOf(word.effect);
	const auto em = double(word.font.pixelSize());
	const auto metrics = QFontMetricsF(word.font);
	const auto pad = std::ceil(em * ((kind == Kind::Glow) ? 0.6 : 0.3));
	const auto baseline = QPointF(pad, pad + metrics.ascent());
	const auto size = QSizeF(word.width + 2. * pad, metrics.ascent() + metrics.descent() + 2. * pad);
	auto image = EmptyImage(size);
	{
		auto q = QPainter(&image);
		q.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
		q.setFont(word.font);
		q.setPen((kind == Kind::Ink) ? QColor(word.ink.rgb()) : QColor(Qt::white));
		q.translate(baseline);
		// The slant turns around the middle of the small letters, so the word keeps its place.
		q.shear(-look.lean, 0.);
		q.translate(-look.lean * em * 0.25, 0.);
		q.drawText(QPointF(), word.text);
		q.resetTransform();
		const auto all = QRectF(QPointF(), size);
		if (kind == Kind::Color || kind == Kind::Glow) {
			q.setCompositionMode(QPainter::CompositionMode_SourceIn);
			if (word.effect == Effect::Forever) {
				auto rainbow = QLinearGradient(baseline, baseline + QPointF(std::max(word.width, em), 0.));
				for (auto k = 0; k <= 8; ++k) {
					const auto hue = Fraction(0.9 - 0.75 * k / 8. + double(phase) / kRainbowSteps);
					rainbow.setColorAt(k / 8., QColor::fromHsvF(hue, word.paper ? 0.75 : 0.36, word.paper ? 0.66 : 1.));
				}
				q.fillRect(all, rainbow);
			} else {
				q.fillRect(all, Gradient(word.effect, baseline, word.width, em, word.paper));
			}
		}
		if (word.effect == Effect::Leave || word.effect == Effect::Grave) {
			// The word goes away at one edge but every letter can still be read.
			const auto leave = (word.effect == Effect::Leave);
			auto fade = leave
				? QLinearGradient(baseline + QPointF(word.width * 0.25, 0.), baseline + QPointF(word.width, 0.))
				: QLinearGradient(baseline - QPointF(0., em * 0.6), baseline + QPointF(0., em * 0.02));
			fade.setColorAt(0., Qt::black);
			fade.setColorAt(1., QColor(0, 0, 0, 125));
			q.setCompositionMode(QPainter::CompositionMode_DestinationIn);
			q.fillRect(all, (kind == Kind::Ink) ? QBrush(Qt::black) : QBrush(fade));
		}
	}
	auto result = Sprite{ .offset = baseline };
	if (kind == Kind::Ink) {
		const auto ratio = style::DevicePixelRatio();
		const auto count = std::max(int(std::ceil(word.width)), 1);
		result.above.assign(count, 0.f);
		result.below.assign(count, 0.f);
		const auto zero = baseline.y() * ratio;
		for (auto y = 0; y != image.height(); ++y) {
			const auto line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
			for (auto x = 0; x != count; ++x) {
				if (qAlpha(line[std::min(int((baseline.x() + x) * ratio), image.width() - 1)]) > 100) {
					result.above[x] = std::max(result.above[x], float((zero - y) / ratio));
					result.below[x] = std::max(result.below[x], float((y + 1 - zero) / ratio));
				}
			}
		}
	} else if (kind == Kind::Glow) {
		constexpr auto kDownscale = 5;
		const auto full = image.size();
		const auto ratio = image.devicePixelRatio();
		auto small = image.scaled(
			std::max(1, full.width() / kDownscale),
			std::max(1, full.height() / kDownscale),
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
		small.setDevicePixelRatio(1.);
		small = SafeBlur(std::move(small), std::max(int(em * ratio * 0.16 / kDownscale), 2));
		image = small.scaled(full, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		image.setDevicePixelRatio(ratio);
	}
	result.pixmap = Ui::PixmapFromImage(std::move(image));
	return result;
}

auto KaraokeWordPainter::makeLine(const KaraokeWord &word, Kind kind) const -> Sprite {
	const auto em = double(word.font.pixelSize());
	const auto &letters = sprite(word, Kind::Ink);
	const auto above = letters.above;
	const auto below = letters.below;
	const auto count = int(above.size());
	const auto top = Highest(above, 0, count);
	const auto bottom = Highest(below, 0, count);
	const auto pad = std::ceil(em * 0.3);
	const auto baseline = QPointF(pad, pad + top + em * 0.1);
	auto image = EmptyImage({ word.width + 2. * pad, baseline.y() + std::max(bottom, em * 0.2) + pad });
	const auto tone = Tone(LookOf(word.effect).colors[word.paper ? 2 : 1], word.paper);
	const auto thin = std::max(em * 0.035, 1.2);
	auto p = QPainter(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.translate(baseline);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(tone, thin, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	switch (kind) {
	case Kind::Brackets: {
		const auto frame = QRectF(QPointF(-em * 0.09, -top - em * 0.1), QPointF(word.width + em * 0.09, bottom + em * 0.1));
		const auto arm = em * 0.17, round = em * 0.05;
		for (const auto &[x, y, dx, dy] : {
				std::array<double, 4>{ frame.left(), frame.top(), 1., 1. },
				std::array<double, 4>{ frame.right(), frame.top(), -1., 1. },
				std::array<double, 4>{ frame.left(), frame.bottom(), 1., -1. },
				std::array<double, 4>{ frame.right(), frame.bottom(), -1., -1. } }) {
			auto corner = QPainterPath(QPointF(x + dx * arm, y));
			corner.lineTo(x + dx * round, y);
			corner.quadTo(x, y, x, y + dy * round);
			corner.lineTo(x, y + dy * arm);
			p.drawPath(corner);
		}
	} break;
	case Kind::Loop: {
		const auto frame = QRectF(QPointF(-em * 0.15, -top - em * 0.12), QPointF(word.width + em * 0.15, bottom + em * 0.11));
		const auto radius = std::min(em * 0.36, frame.height() / 2.);
		p.drawRoundedRect(frame, radius, radius);
	} break;
	case Kind::Line:
	case Kind::Squiggle: {
		// The line steps aside for the tails of the letters.
		const auto y = em * 0.15;
		const auto wave = (kind == Kind::Squiggle);
		if (wave) {
			p.setPen(QPen(Tone(0xFFFF7A85, word.paper), thin, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		} else {
			p.setPen(QPen(tone, em * 0.045, Qt::SolidLine, Qt::RoundCap));
		}
		const auto free = [&](int x) {
			return Highest(below, x - em * 0.07, x + em * 0.07) < y - em * 0.07;
		};
		for (auto from = 0; from < count;) {
			auto till = from;
			while (till < count && free(till)) {
				++till;
			}
			if (till - from > em * 0.2) {
				auto path = QPainterPath();
				for (auto x = from; x != till; ++x) {
					const auto at = QPointF(x, y + (wave ? (em * 0.035 * std::sin(x / (em * 0.045))) : 0.));
					(x == from) ? path.moveTo(at) : path.lineTo(at);
				}
				p.drawPath(path);
			}
			from = till + 1;
		}
	} break;
	case Kind::Drift: {
		// Snow lies on the flat tops of the letters and thins out on their slopes.
		const auto step = std::max(int(em * 0.045), 1);
		const auto smooth = [&](int x) {
			auto sum = 0., weight = 0.;
			for (auto k = std::max(x - step, 0); k <= std::min(x + step, count - 1); ++k) {
				if (std::abs(above[k] - above[x]) < em * 0.08) {
					sum += above[k];
					weight += 1.;
				}
			}
			return sum / weight;
		};
		p.setPen(Qt::NoPen);
		p.setBrush(Tone(0xFFFAFDFF, word.paper));
		for (auto from = 0; from < count;) {
			// A jump of the outline is the side of a letter: the next heap starts there.
			auto till = from;
			while (till + 1 < count && above[till] > em * 0.42 && std::abs(above[till + 1] - above[till]) < em * 0.035) {
				++till;
			}
			if (till - from > em * 0.07) {
				const auto half = (till - from) / 2.;
				const auto round = std::min(half, em * 0.11);
				auto heap = QPainterPath(QPointF(from, -smooth(from) + em * 0.02));
				for (auto x = from; x <= till; ++x) {
					const auto edge = 1. - std::min({ round, double(x - from), double(till - x) }) / round;
					heap.lineTo(x, -smooth(x) - em * 0.062 * std::sqrt(1. - edge * edge));
				}
				for (auto x = till; x >= from; --x) {
					heap.lineTo(x, -smooth(x) + em * 0.02);
				}
				heap.closeSubpath();
				p.drawPath(heap);
			}
			from = till + 1;
		}
	} break;
	default: break;
	}
	p.end();
	return Sprite{ .pixmap = Ui::PixmapFromImage(std::move(image)), .offset = baseline };
}

auto KaraokeWordPainter::sprite(const KaraokeWord &word, Kind kind, int phase) const -> const Sprite & {
	const auto key = TextKey(word)
		+ QChar(int(word.effect) + 0x20)
		+ QChar(int(kind) * kRainbowSteps + phase + 0x20)
		+ QChar(word.paper ? u'p' : u'd');
	if (const auto i = _sprites.constFind(key); i != _sprites.cend()) {
		return *i;
	}
	// shortcut: all go at once, the visible ones come back in the next frame.
	if (_sprites.size() > 160) {
		_sprites.clear();
	}
	auto made = (kind >= Kind::Brackets) ? makeLine(word, kind) : makeText(word, kind, phase);
	return *_sprites.insert(key, std::move(made));
}

void KaraokeWordPainter::draw(QPainter &p, const KaraokeWord &word, Kind kind, double opacity, int phase) const {
	if (opacity <= 0.005) {
		return;
	}
	const auto &picture = sprite(word, kind, phase);
	const auto was = p.opacity();
	p.setOpacity(was * std::min(opacity, 1.));
	p.drawPixmap(word.baseline - picture.offset, picture.pixmap);
	p.setOpacity(was);
}

void KaraokeWordPainter::drawColor(QPainter &p, const KaraokeWord &word, Kind kind, double opacity) const {
	if (word.effect != Effect::Forever) {
		draw(p, word, kind, opacity);
		return;
	}
	const auto place = Fraction(word.time / 9.) * kRainbowSteps;
	const auto phase = int(place) % kRainbowSteps;
	draw(p, word, kind, opacity, phase);
	draw(p, word, kind, opacity * (place - std::floor(place)), (phase + 1) % kRainbowSteps);
}

void KaraokeWordPainter::drawLetters(QPainter &p, const KaraokeWord &word) const {
	if (word.strength < 1.) {
		draw(p, word, Kind::Ink, 1.);
	}
	drawColor(p, word, Kind::Color, word.strength);
}

void KaraokeWordPainter::paintStill(QPainter &p, const KaraokeWord &word, bool sung) const {
	if (sung) {
		drawLetters(p, word);
	} else {
		draw(p, word, Kind::Ink, 1.);
	}
}

void KaraokeWordPainter::paintWord(QPainter &p, const KaraokeWord &word) const {
	const auto look = LookOf(word.effect);
	const auto em = double(word.font.pixelSize());
	const auto strength = std::min(word.strength, 1.);
	const auto after = word.after;
	const auto settled = Smooth(after / 0.7) * strength;
	const auto center = word.baseline + QPointF(word.width / 2., -0.3 * em);
	const auto smooth = p.renderHints().testFlag(QPainter::SmoothPixmapTransform);
	p.save();
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	if (look.motion == Motion::Float) {
		p.translate(0., -0.022 * em * settled * (1. + std::sin(word.time * 1.7 + word.seed)));
	} else if (look.motion == Motion::Sway && settled > 0.) {
		p.translate(center);
		p.rotate(1.1 * settled * std::sin(word.time * 2.8 + word.seed));
		p.translate(-center);
	} else if (look.motion == Motion::Punch) {
		const auto scale = 1. + 0.055 * strength * Hit(word.age, 9.);
		p.translate(center);
		p.scale(scale, scale);
		p.translate(-center);
	} else if (look.motion == Motion::Settle) {
		p.translate(0., 0.035 * em * settled);
	} else if (look.motion == Motion::Fade) {
		p.setOpacity(p.opacity() * (1. - 0.14 * Smooth(after / 1.4) * strength));
	}
	if (word.glow > 0. && !word.paper) {
		auto light = 0.5 * word.glow * strength * Smooth(word.progress);
		if (look.sparks == Sparks::Embers) {
			light *= 1.15 + 0.2 * std::sin(word.time * 5.1) * std::sin(word.time * 3.3 + 1.);
		} else if (look.motion == Motion::Punch) {
			light *= 1. + 0.8 * Hit(word.age, 7.);
		}
		drawColor(p, word, Kind::Glow, light);
	}
	if (word.progress < 1.) {
		draw(p, word, Kind::Ink, kDim);
	}
	Reveal(p, word.baseline, word.width, em, word.progress, [&] { drawLetters(p, word); });
	if (look.motion == Motion::Punch && !word.paper) {
		draw(p, word, Kind::White, 0.75 * strength * Hit(after, 9.));
	}
	if (look.sheen && !word.paper && after > 0.) {
		// A soft glint runs over the letters right after they are sung and comes back from time to time.
		const auto run = std::fmod(after, 5.2) / 1.1;
		if (run < 1.) {
			const auto x = word.baseline.x() - em * 0.5 + (word.width + em) * Smooth(run);
			Layers(p, [&](double t) {
				const auto half = (0.04 + 0.4 * t) * em;
				return QRectF(x - half, word.baseline.y() - 1.2 * em, 2. * half, 1.7 * em);
			}, 0.65 * strength, [&] { draw(p, word, Kind::White, 1.); });
		}
	}
	p.restore();
	p.setRenderHint(QPainter::SmoothPixmapTransform, smooth);
}

void KaraokeWordPainter::paintSign(QPainter &p, const KaraokeWord &word) const {
	const auto look = LookOf(word.effect);
	const auto strength = std::min(word.strength, 1.);
	const auto shown = Smooth((word.age - 0.12) / 0.45) * strength;
	if (shown <= 0.) {
		return;
	}
	const auto em = double(word.font.pixelSize());
	const auto left = word.baseline.x(), base = word.baseline.y(), width = word.width;
	const auto &letters = sprite(word, Kind::Ink);
	const auto above = letters.above;
	const auto below = letters.below;
	const auto light = Tone(look.colors[word.paper ? 2 : 0], word.paper).rgb();
	const auto tone = Tone(look.colors[1], word.paper);
	// The tails of the row above end here.
	const auto ceiling = word.rowHeight - 0.24 * em;
	const auto roof = [&](double x, double half) {
		return Highest(above, x - half - 0.04 * em, x + half + 0.04 * em) + 0.07 * em;
	};
	const auto opacity = p.opacity();
	p.save();
	p.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing);

	// The sign stands over the middle of the word or over the nearest letters that leave it enough room.
	const auto sign = [&](QSizeF size, double hover, auto &&paint) {
		auto best = width / 2., cost = 1e9;
		const auto half = size.width() / 2.;
		for (auto x = std::min(half, width / 2.); x <= std::max(width - half, width / 2.); x += std::max(em * 0.04, 1.)) {
			const auto lack = std::max(0., roof(x, half) + size.height() - ceiling);
			const auto now = 12. * lack + std::abs(x - width / 2.);
			if (now < cost) {
				cost = now;
				best = x;
			}
		}
		const auto bottom = roof(best, half);
		const auto fit = std::clamp((ceiling - bottom) / size.height(), 0.6, 1.);
		const auto scale = fit * (0.7 + 0.3 * shown);
		p.save();
		p.setOpacity(opacity * shown);
		p.translate(left + best, base - bottom - size.height() * fit / 2. - hover * 0.02 * em * (1. + std::sin(word.time * 1.9)));
		p.scale(scale, scale);
		paint(QRectF(-half, -size.height() / 2., size.width(), size.height()));
		p.restore();
	};
	const auto text = [&](const QString &value, double height) {
		auto small = word;
		small.effect = Effect::None;
		small.text = value;
		small.ink = Tone(look.colors[word.paper ? 2 : 0], word.paper);
		small.font.setPixelSize(std::max(int(em * height / 0.72), 6));
		small.width = QFontMetricsF(small.font).horizontalAdvance(value);
		sign({ small.width, height * em }, 0., [&](const QRectF &rect) {
			small.baseline = rect.bottomLeft();
			draw(p, small, Kind::Ink, 1.);
		});
	};

	if (look.icon != kNoIcon) {
		const auto side = std::round(0.4 * em);
		const auto rising = (word.effect == Effect::Rocket || word.effect == Effect::Balloon);
		sign({ side, side }, rising ? 1.4 : 0.5, [&](const QRectF &rect) {
			if (word.effect == Effect::Love) {
				// Two short beats and a rest.
				const auto beat = Fraction(word.time / 1.15) * 1.15;
				const auto scale = 1. + 0.14 * Hit(beat, 14.) + 0.08 * Hit(beat - 0.24, 14.);
				p.scale(scale, scale);
			} else if (word.effect == Effect::Eye) {
				const auto blink = Fraction(word.time / 3.6 + Hash(word.seed, 1)) * 3.6 / 0.24;
				p.scale(1., (blink < 1.) ? (1. - 0.9 * std::sin(kPi * blink)) : 1.);
			} else if (word.effect == Effect::Butterfly) {
				p.scale(0.72 + 0.28 * std::cos(word.time * 5.), 1.);
			} else if (word.effect == Effect::Dance) {
				p.rotate(9. * std::sin(word.time * 2.8));
			}
			PaintKaraokeIcon(p, look.icon, rect, tone);
		});
	}
	switch (word.effect) {
	case Effect::Number: text(QLocale(QLocale::Russian).toString(word.number), 0.26); break;
	case Effect::Ask: text(u"?"_q, 0.32); break;
	case Effect::Target:
	case Effect::Circle:
	case Effect::Fool:
	case Effect::Underline: {
		const auto kind = (word.effect == Effect::Target)
			? Kind::Brackets
			: (word.effect == Effect::Circle)
			? Kind::Loop
			: (word.effect == Effect::Fool)
			? Kind::Squiggle
			: Kind::Line;
		p.setOpacity(opacity * strength);
		if (kind == Kind::Brackets) {
			const auto center = QPointF(left + width / 2., base - 0.3 * em);
			const auto scale = 1. + 0.08 * (1. - shown);
			p.setOpacity(p.opacity() * shown);
			p.translate(center);
			p.scale(scale, scale);
			p.translate(-center);
			draw(p, word, kind, 1.);
		} else {
			Reveal(p, word.baseline - QPointF(0.1 * em, 0.), width + 0.2 * em, em, Smooth(word.age / 0.8), [&] { draw(p, word, kind, 1.); });
		}
	} break;
	default: break;
	}

	p.setOpacity(opacity * shown);
	// Sparks are born again in a new place each time, `turn` tells their lives apart.
	const auto each = [&](int count, double seconds, auto &&paint) {
		for (auto k = 0; k != count; ++k) {
			const auto life = word.time / (seconds * (0.85 + 0.3 * Hash(word.seed, 40 + k))) + double(k) / count;
			const auto turn = int(std::floor(Fraction(life / 4096.) * 4096.));
			paint(k, Fraction(life), Hash(word.seed + k * 131, turn), Hash(word.seed + k * 197 + 7, turn));
		}
	};
	const auto number = [&](double step, int from, int till) {
		return std::clamp(int(std::lround(width / (step * em))), from, till);
	};
	switch (look.sparks) {
	case Sparks::Stars: {
		const auto count = number(1.1, 2, 4);
		each(count, 2.6, [&](int k, double life, double x, double y) {
			const auto r = (0.09 + 0.06 * y) * em;
			const auto at = std::clamp(width * (k + 0.15 + 0.7 * x) / count, r, std::max(width - r, r));
			const auto low = roof(at, r) + r;
			const auto high = std::max(ceiling - r, low);
			PaintMote(p, Mote::Star, light, QPointF(left + at, base - low - (high - low) * y), QSizeF(2., 2.) * r * (0.5 + 0.5 * std::sin(kPi * life)), std::sin(kPi * life));
		});
	} break;
	case Sparks::Embers:
	case Sparks::Dust: {
		const auto ember = (look.sparks == Sparks::Embers);
		const auto color = ember ? Tone(0xFFFFC27A, word.paper).rgb() : light;
		each(number(ember ? 0.42 : 0.34, 4, ember ? 9 : 12), ember ? 1.9 : 3.2, [&](int k, double life, double x, double y) {
			const auto at = width * x;
			const auto low = roof(at, 0.04 * em) - 0.03 * em;
			const auto rise = (std::max(ceiling, low) - low) * (0.6 + 0.4 * y) * life;
			const auto drift = ember ? (0.05 * em * std::sin(life * 5. + k)) : (0.16 * em * life);
			const auto side = (0.045 + 0.035 * y) * em * (ember ? (1. - 0.5 * life) : 1.);
			PaintMote(p, Mote::Dot, color, QPointF(left + at + drift, base - low - rise), QSizeF(side, side), 0.9 * std::sin(kPi * std::sqrt(life)));
		});
	} break;
	case Sparks::Flakes: {
		draw(p, word, Kind::Drift, Smooth(word.after / 1.1));
		each(number(0.55, 3, 7), 3.1, [&](int k, double life, double x, double y) {
			const auto at = width * x;
			const auto low = roof(at, 0.05 * em);
			const auto side = (0.05 + 0.03 * y) * em;
			PaintMote(p, Mote::Dot, light, QPointF(left + at + 0.05 * em * std::sin(life * 4. + k), base - ceiling + (ceiling - low) * life), QSizeF(side, side), std::sin(kPi * life));
		});
	} break;
	case Sparks::Rain:
		each(number(0.4, 4, 9), 0.95, [&](int, double life, double x, double y) {
			const auto at = width * x;
			const auto low = roof(at, 0.02 * em);
			const auto length = (0.15 + 0.07 * y) * em;
			PaintMote(p, Mote::Streak, light, QPointF(left + at, base - ceiling + length / 2. + std::max(ceiling - low - length, 0.) * life), QSizeF(0.038 * em, length), 0.9 * std::sin(kPi * life));
		});
		break;
	case Sparks::Drops:
		each(2, 2.7, [&](int k, double life, double x, double) {
			// A drop hangs under a letter without a tail, then falls and melts above the next row.
			auto at = width * (k ? 0.55 : 0.1) + width * 0.35 * x;
			for (auto step = 0; step != 12 && Highest(below, at - 0.11 * em, at + 0.11 * em) > 0.05 * em; ++step) {
				at = Fraction(at / width + 0.07) * width;
			}
			const auto side = std::round(0.15 * em);
			const auto grow = Smooth(life / 0.35);
			const auto fall = std::pow(std::clamp((life - 0.35) / 0.65, 0., 1.), 2.);
			p.save();
			p.translate(left + at, base + 0.1 * em + 0.2 * em * fall);
			p.scale(grow, grow);
			auto color = Tone(look.colors[1], word.paper);
			color.setAlphaF(1. - Smooth((life - 0.7) / 0.3));
			PaintKaraokeIcon(p, KaraokeIcon::Drop, QRectF(-side / 2., -side / 2., side, side), color);
			p.restore();
		});
		break;
	case Sparks::Sleep: {
		auto letter = word;
		letter.effect = Effect::None;
		letter.text = u"z"_q;
		letter.ink = QColor::fromRgb(light);
		letter.font.setPixelSize(std::max(int(0.36 * em), 6));
		letter.width = QFontMetricsF(letter.font).horizontalAdvance(letter.text);
		const auto from = std::max(width - 0.75 * em, 0.);
		const auto low = roof(from + 0.35 * em, 0.4 * em);
		for (auto k = 0; k != 3; ++k) {
			const auto life = Fraction(word.time / 3.6 + k / 3.);
			const auto scale = 0.55 + 0.45 * life;
			p.save();
			p.translate(left + from + 0.75 * em * life, base - low - std::max(ceiling - low - 0.19 * em, 0.) * life);
			p.scale(scale, scale);
			letter.baseline = QPointF();
			draw(p, letter, Kind::Ink, std::sin(kPi * life));
			p.restore();
		}
	} break;
	case Sparks::None: break;
	}
	p.restore();
}

} // namespace WhiteUi
