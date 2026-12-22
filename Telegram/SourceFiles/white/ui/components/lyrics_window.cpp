// This is the source code of Whitegram for Desktop.
//
// Copyright @Whitegram, 2026
#include "white/ui/components/lyrics_window.h"

#include "white/ui/components/karaoke_demo.h"
#include "white/ui/components/karaoke_girl.h"
#include "white/ui/components/karaoke_icons.h"

#include "white/ui/utils/thread_cpu.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>

#include "white/white_settings.h"
#include "white/features/eye_background/eye_background.h"
#include "white/features/music/karaoke_style.h"
#include "white/features/music/voice_volume.h"
#include "white/features/music/karaoke_effects.h"
#include "settings.h"
#include "base/event_filter.h"
#include "base/invoke_queued.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "lang/lang_instance.h"
#include "media/audio/media_audio.h"
#include "media/media_common.h"
#include "media/player/media_player_instance.h"
#include "ui/gl/gl_surface.h"
#include "ui/image/image_prepare.h"
#include "ui/painter.h"
#include "ui/qt_object_factory.h"
#include "ui/text/format_values.h"
#include "ui/ui_utility.h"
#include "logs.h"
#include "styles/style_basic.h"
#include "styles/style_music_island.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QLocale>
#include <QtCore/QRegularExpression>
#include <QtCore/QTime>
#include <QtGui/QAbstractTextDocumentLayout>
#include <QtGui/QCloseEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QTextDocument>
#include <QtGui/QTextOption>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainterPath>
#include <QtGui/QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <tuple>

namespace WhiteUi {
namespace {

[[nodiscard]] float Percentile(std::vector<float> values, double share) {
	if (values.empty()) {
		return 0.f;
	}
	const auto index = std::min(values.size() - 1, std::size_t(values.size() * share));
	std::nth_element(values.begin(), values.begin() + index, values.end());
	return values[index];
}

using namespace White::Ui;

constexpr auto kShowDuration = crl::time(560);
constexpr auto kHideDuration = crl::time(420);
constexpr auto kScrollLeadMs = 0;
constexpr auto kWordLeadMs = 0;
constexpr auto kSpring = 150.;
constexpr auto kDamping = 24.5;
constexpr auto kEmphasisTime = 0.12;
constexpr auto kManualHoldMs = crl::time(3000);
constexpr auto kToastDuration = crl::time(4200);
constexpr auto kInactiveScale = 1.;
constexpr auto kEcgRate = 60.;
constexpr auto kEcgSamples = 240;
constexpr auto kParticles = 90;
constexpr auto kMaxStrength = 2;
constexpr auto kAlarmHeart = 124.;
constexpr auto kTimerLeadMs = 3600;
constexpr auto kNextLines = 3;
constexpr auto kPi = 3.14159265358979323846;
constexpr auto kInterludeMs = 4000;
// In rows: the space between two lines and what a break adds to it.
constexpr auto kLineGap = 0.28;
constexpr auto kDimWord = 0.34;
constexpr auto kInterludeRoom = 0.5;
constexpr auto kFadeStrips = 14;
constexpr auto kMouseControlsMs = crl::time(2500);
constexpr auto kFactMs = crl::time(8000);
constexpr auto kFactFadeMs = 450.;
constexpr auto kBigSwitchMs = 260.;
constexpr auto kBigLeadMs = 240;
constexpr auto kFilmIntervalMs = crl::time(33);
// Pictures painted ahead of the track, each on a thread of its own.
constexpr auto kFilmAhead = 3;
constexpr auto kFilmAppearMs = 700.;
constexpr auto kFilmLight = 0.62;

const auto kRed = QColor(255, 46, 66);
const auto kOrange = QColor(255, 159, 10);

using Effect = ::Whitegram::Music::KaraokeEffect;

[[nodiscard]] const ::Whitegram::Music::KaraokeStyle &KStyle() {
	return ::Whitegram::Music::Style();
}

// Strength of an effect chosen in the editor: 1 as designed, 0 switched off.
[[nodiscard]] double Strength(Effect effect) {
	return ::Whitegram::Music::EffectFactor(KStyle(), effect);
}

// A white screen: everything drawn straight on the scene turns to dark ink.
[[nodiscard]] bool OnPaper() {
	return KStyle().theme == ::Whitegram::Music::kKaraokePaperTheme;
}

[[nodiscard]] QColor SceneInk(int alpha) {
	return OnPaper() ? QColor(16, 16, 18, alpha) : QColor(255, 255, 255, alpha);
}

[[nodiscard]] QColor LyricsColor() {
	const auto &color = KStyle().lyricsColor;
	return color.isValid() ? color : SceneInk(255);
}

// How much of the looks of single words is shown: 0 leaves plain lyrics.
[[nodiscard]] double WordLooks() {
	return WhiteSettings::getInstance().musicLyricsKeyword()
		? std::min(1., Strength(Effect::WordEffects))
		: 0.;
}

// Adds the time a cache rebuild took on the main thread to the frame statistics.
class RebuildTimer final {
public:
	RebuildTimer(double &total, int &count) : _total(total), _count(count) {
		_timer.start();
	}
	~RebuildTimer() {
		_total += _timer.nsecsElapsed() / 1e6;
		++_count;
	}

private:
	QElapsedTimer _timer;
	double &_total;
	int &_count;
};

// A minimized or unmapped window shows nothing, so its frames and physics are skipped.
[[nodiscard]] bool Exposed(not_null<const QWidget*> widget) {
	const auto window = widget->window();
	const auto handle = window->windowHandle();
	return handle && handle->isExposed() && !window->isMinimized();
}

// The four faint arches of the dark mood at full strength; frames draw them with the mood as opacity.
[[nodiscard]] QImage BuildArches(QSize size, int ratio, double unit) {
	auto result = QImage(size * ratio, QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(ratio);
	result.fill(Qt::transparent);
	auto p = QPainter(&result);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(QPen(QColor(150, 100, 180, 32), 2. * unit));
	p.setBrush(Qt::NoBrush);
	const auto width = double(size.width());
	const auto height = double(size.height());
	for (auto i = 0; i != 4; ++i) {
		const auto x = width * (i + 0.5) / 4.;
		const auto half = width * 0.095;
		auto arch = QPainterPath(QPointF(x - half, height));
		arch.lineTo(x - half, height * 0.5);
		arch.quadTo(x - half, height * 0.3, x, height * 0.17);
		arch.quadTo(x + half, height * 0.3, x + half, height * 0.5);
		arch.lineTo(x + half, height);
		p.drawPath(arch);
	}
	return result;
}

void PaintSlowLayers(
		QPainter &q,
		const QRectF &full,
		const QImage &light,
		const QImage &arches,
		const LyricsBackdropState &layers) {
	if (layers.light > 0.) {
		q.setOpacity(layers.light);
		q.drawImage(0, 0, light);
		q.setOpacity(1.);
	}
	if (layers.tint.alpha() > 0) {
		q.fillRect(full, layers.tint);
	}
	if (layers.arches > 0.) {
		q.setOpacity(layers.arches);
		q.drawImage(0, 0, arches);
		q.setOpacity(1.);
	}
}

// Lets the cover colour through, weaker than its own background does.
[[nodiscard]] KaraokeFilmColor FilmTint(QColor tone) {
	const auto top = std::max({ tone.red(), tone.green(), tone.blue(), 1 });
	const auto channel = [&](int value) {
		return 0.72f + 0.28f * float(value) / float(top);
	};
	return { channel(tone.red()), channel(tone.green()), channel(tone.blue()) };
}

// The background with the slow layers blended in, in the order a frame draws them; safe off the main thread.
[[nodiscard]] QImage BlendBackdrop(
		const QImage &background,
		const QImage &light,
		const QImage &arches,
		const LyricsBackdropState &layers) {
	auto result = QImage(background.size(), QImage::Format_RGB32);
	result.setDevicePixelRatio(background.devicePixelRatio());
	auto q = QPainter(&result);
	q.drawImage(0, 0, background);
	PaintSlowLayers(q, QRectF(QPointF(), background.deviceIndependentSize()), light, arches, layers);
	q.end();
	return result;
}

[[nodiscard]] QString Tr(const char *ru, const char *en) {
	const auto &lang = Lang::GetInstance();
	const auto russian = lang.id().startsWith(u"ru"_q) || lang.baseId().startsWith(u"ru"_q);
	return QString::fromUtf8(russian ? ru : en);
}

[[nodiscard]] double Smooth(double t) {
	t = std::clamp(t, 0., 1.);
	return t * t * (3. - 2. * t);
}

[[nodiscard]] double Hash01(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
	auto h = a * 2654435761u ^ (b + 0x9e3779b9u + (a << 6) + (a >> 2));
	h ^= c * 0x85ebca6bu;
	h ^= h >> 15;
	h *= 0x2c1b3c6du;
	h ^= h >> 12;
	return (h % 10000) / 10000.;
}

[[nodiscard]] QColor Mix(QColor a, QColor b, double t) {
	t = std::clamp(t, 0., 1.);
	return QColor(
		int(a.red() + (b.red() - a.red()) * t),
		int(a.green() + (b.green() - a.green()) * t),
		int(a.blue() + (b.blue() - a.blue()) * t),
		int(a.alpha() + (b.alpha() - a.alpha()) * t));
}

void DrawToFill(QPainter &p, const QRectF &target, const QPixmap &pixmap, double zoom = 1.) {
	if (pixmap.isNull()) {
		return;
	}
	const auto source = QSizeF(pixmap.size());
	const auto scaled = source.scaled(target.size() * zoom, Qt::KeepAspectRatioByExpanding);
	p.drawPixmap(
		QRectF(target.center() - QPointF(scaled.width() / 2., scaled.height() / 2.), scaled),
		pixmap,
		QRectF(QPointF(), source));
}

void DrawImageToFill(QPainter &p, const QRectF &target, const QImage &image) {
	if (image.isNull()) {
		return;
	}
	const auto source = QSizeF(image.size());
	const auto scaled = source.scaled(target.size(), Qt::KeepAspectRatioByExpanding);
	p.drawImage(
		QRectF(target.center() - QPointF(scaled.width() / 2., scaled.height() / 2.), scaled),
		image,
		QRectF(QPointF(), source));
}

[[nodiscard]] QRgb SampleBilinear(const QImage &image, double x, double y) {
	x = std::clamp(x, 0., image.width() - 1.001);
	y = std::clamp(y, 0., image.height() - 1.001);
	const auto x0 = int(x), y0 = int(y);
	const auto fx = x - x0, fy = y - y0;
	const auto row0 = reinterpret_cast<const QRgb*>(image.constScanLine(y0));
	const auto row1 = reinterpret_cast<const QRgb*>(image.constScanLine(y0 + 1));
	const auto mix = [&](int shift) {
		const auto channel = [&](QRgb pixel) { return double((pixel >> shift) & 0xFF); };
		const auto top = channel(row0[x0]) * (1. - fx) + channel(row0[x0 + 1]) * fx;
		const auto bottom = channel(row1[x0]) * (1. - fx) + channel(row1[x0 + 1]) * fx;
		return int(top * (1. - fy) + bottom * fy);
	};
	return qRgb(mix(16), mix(8), mix(0));
}

// Liquid glass after https://github.com/dashersw/liquid-glass-js: the rim pulls the backdrop outward
// along the shape normal like a lens edge, colour channels split slightly there, a top-lit tint.
[[nodiscard]] QImage RefractedGlass(
		const QImage &frost,
		QSize window,
		const QRectF &rect,
		double radius,
		double unit,
		int ratio,
		bool lens) {
	auto result = QImage(rect.size().toSize() * ratio, QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(ratio);
	result.fill(Qt::transparent);
	if (frost.isNull() || window.isEmpty()) {
		return result;
	}
	const auto scaleX = double(frost.width()) / window.width();
	const auto scaleY = double(frost.height()) / window.height();
	const auto half = QPointF(rect.width() / 2., rect.height() / 2.);
	const auto edge = 14. * unit;
	const auto rim = 4. * unit;
	for (auto y = 0; y != result.height(); ++y) {
		auto line = reinterpret_cast<QRgb*>(result.scanLine(y));
		const auto py = (y + 0.5) / ratio;
		for (auto x = 0; x != result.width(); ++x) {
			const auto px = (x + 0.5) / ratio;
			const auto dx = px - half.x(), dy = py - half.y();
			const auto qx = std::abs(dx) - (half.x() - radius);
			const auto qy = std::abs(dy) - (half.y() - radius);
			const auto outside = std::hypot(std::max(qx, 0.), std::max(qy, 0.));
			const auto inside = std::min(std::max(qx, qy), 0.);
			const auto distance = outside + inside - radius;
			const auto coverage = std::clamp(0.5 - distance * ratio, 0., 1.);
			if (coverage <= 0.) {
				continue;
			}
			const auto depth = std::max(0., -distance);
			const auto length = std::max(1e-6, std::hypot(dx / half.x(), dy / half.y()));
			const auto nx = dx / half.x() / length, ny = dy / half.y() / length;
			const auto corner = (qx > 0. && qy > 0.) ? 1.6 : 1.;
			const auto pull = lens
				? ((22. * unit * std::exp(-depth / edge) + 8. * unit * std::exp(-depth / rim)) * corner)
				: 0.;
			const auto sample = [&](double factor) {
				return SampleBilinear(
					frost,
					(rect.left() + px + nx * pull * factor) * scaleX,
					(rect.top() + py + ny * pull * factor) * scaleY);
			};
			const auto red = sample(1.), green = sample(1.07), blue = sample(1.14);
			const auto tint = 255. - 70. * (py / rect.height());
			const auto mixed = [&](int channel) {
				return int(channel + (tint - channel) * 0.08);
			};
			const auto alpha = int(255 * coverage);
			const auto premultiply = [&](int channel) {
				return std::clamp(mixed(channel), 0, 255) * alpha / 255;
			};
			line[x] = qRgba(
				premultiply(qRed(red)),
				premultiply(qGreen(green)),
				premultiply(qBlue(blue)),
				alpha);
		}
	}
	return result;
}

struct Backdrop {
	QImage background;
	QImage frost;
	QImage glow;
	QImage light;
};

// The cover's colours: a monochrome cover gives a grey scene, a coloured one tints it.
struct CoverTone {
	QColor main;
	QColor second;
	bool mono = false;
};

[[nodiscard]] QColor Shade(QColor color, double saturation, double value, int alpha = 255) {
	const auto hue = std::max(0., double(color.hsvHueF()));
	auto result = QColor::fromHsvF(
		hue,
		std::clamp(saturation, 0., 1.),
		std::clamp(value, 0., 1.));
	result.setAlpha(alpha);
	return result;
}

// Moves a colour around the hue circle toward another one, the short way.
[[nodiscard]] QColor TowardHue(QColor color, QColor target, double t) {
	const auto from = std::max(0., double(color.hsvHueF()));
	const auto to = std::max(0., double(target.hsvHueF()));
	auto delta = to - from;
	if (delta > 0.5) {
		delta -= 1.;
	} else if (delta < -0.5) {
		delta += 1.;
	}
	const auto hue = from + delta * t;
	const auto saturation = color.hsvSaturationF() + (target.hsvSaturationF() - color.hsvSaturationF()) * t;
	const auto value = color.valueF() + (target.valueF() - color.valueF()) * t;
	return QColor::fromHsvF(
		hue - std::floor(hue),
		std::clamp(double(saturation), 0., 1.),
		std::clamp(double(value), 0., 1.));
}

[[nodiscard]] CoverTone ExtractTone(const QImage &source) {
	auto result = CoverTone();
	if (source.isNull()) {
		return result;
	}
	constexpr auto kBins = 18;
	const auto image = source.scaled(
		24,
		24,
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
	auto weight = std::array<double, kBins>{};
	auto saturation = std::array<double, kBins>{};
	auto value = std::array<double, kBins>{};
	auto colorful = 0.;
	for (auto y = 0; y != image.height(); ++y) {
		for (auto x = 0; x != image.width(); ++x) {
			const auto color = QColor::fromRgb(image.pixel(x, y));
			const auto h = double(color.hsvHueF());
			const auto s = double(color.hsvSaturationF());
			const auto v = double(color.valueF());
			colorful += s * v;
			if (h < 0. || s < 0.15 || v < 0.12) {
				continue;
			}
			const auto bin = std::min(kBins - 1, int(h * kBins));
			const auto w = s * v * (0.4 + v);
			weight[bin] += w;
			saturation[bin] += s * w;
			value[bin] += v * w;
		}
	}
	const auto pixels = double(image.width() * image.height());
	if (colorful / pixels < 0.08) {
		result.mono = true;
		result.main = QColor(72, 72, 80);
		result.second = QColor(160, 160, 172);
		return result;
	}
	const auto best = int(std::max_element(weight.begin(), weight.end()) - weight.begin());
	auto other = best;
	for (auto i = 0; i != kBins; ++i) {
		const auto distance = std::min(std::abs(i - best), kBins - std::abs(i - best));
		if (distance >= 3 && weight[i] > weight[best] * 0.15
			&& (other == best || weight[i] > weight[other])) {
			other = i;
		}
	}
	const auto make = [&](int bin) {
		return QColor::fromHsvF(
			(bin + 0.5) / kBins,
			std::clamp(saturation[bin] / weight[bin], 0.35, 0.85),
			std::clamp(value[bin] / weight[bin], 0.45, 0.9));
	};
	result.main = make(best);
	result.second = make(other);
	return result;
}

void PaintPaper(QPainter &p, const QRectF &full) {
	auto light = QRadialGradient(QPointF(full.width() * 0.4, full.height() * 0.42), full.width() * 0.75);
	light.setColorAt(0., QColor(248, 247, 246));
	light.setColorAt(0.55, QColor(232, 231, 230));
	light.setColorAt(1., QColor(190, 188, 188));
	p.fillRect(full, light);
}

[[nodiscard]] Backdrop BuildBackdrop(
		QSize size,
		int ratio,
		bool purple,
		bool blue,
		const QImage &blurred,
		const CoverTone &tone,
		bool bleeding,
		int dim,
		int saturation,
		int glassBlur,
		bool paper) {
	auto result = Backdrop();
	const auto width = size.width();
	const auto height = size.height();
	const auto toned = tone.main.isValid();
	const auto inner = !toned
		? (purple ? QColor(74, 48, 120) : blue ? QColor(44, 62, 112) : QColor(62, 62, 70))
		: tone.mono
		? QColor(58, 58, 64)
		: Shade(tone.main, tone.main.hsvSaturationF() * 0.8, 0.42);
	const auto outer = !toned
		? (purple ? QColor(22, 14, 48) : blue ? QColor(14, 22, 48) : QColor(30, 30, 35))
		: tone.mono
		? QColor(16, 16, 19)
		: Shade(tone.main, tone.main.hsvSaturationF() * 0.9, 0.11);
	const auto cornerColor = !toned
		? (purple ? QColor(200, 90, 255, 70) : blue ? QColor(90, 70, 220, 70) : QColor(170, 18, 34, 60))
		: tone.mono
		? QColor(200, 200, 215, 36)
		: Shade(tone.second, tone.second.hsvSaturationF(), 0.85, 70);
	auto background = QImage(size * ratio, QImage::Format_RGB32);
	background.setDevicePixelRatio(ratio);
	{
		auto q = QPainter(&background);
		auto hq = PainterHighQualityEnabler(q);
		const auto full = QRectF(QPointF(), QSizeF(size));
		const auto side = std::max(width, height);
		if (paper) {
			PaintPaper(q, full);
		} else {
			auto base = QRadialGradient(QPointF(width * 0.35, height * 0.35), side * 0.9);
			base.setColorAt(0., inner);
			base.setColorAt(1., outer);
			q.fillRect(full, base);
			if (!blurred.isNull()) {
				q.setOpacity(toned ? 0.34 : 0.28);
				DrawImageToFill(q, full, blurred);
				q.setOpacity(1.);
			}
			if (toned) {
				// Soft light pools in the cover's colours sit behind the cards, so the glass has something to bend.
				const auto blob = [&](QPointF center, double radius, QColor color) {
					auto gradient = QRadialGradient(center, radius);
					gradient.setColorAt(0., color);
					color.setAlpha(0);
					gradient.setColorAt(1., color);
					q.fillRect(full, gradient);
				};
				const auto main = tone.mono
					? QColor(200, 200, 212, 70)
					: Shade(tone.main, tone.main.hsvSaturationF(), 0.8, 150);
				const auto second = tone.mono
					? QColor(150, 150, 165, 60)
					: Shade(tone.second, tone.second.hsvSaturationF(), 0.75, 130);
				const auto light = tone.mono
					? QColor(255, 255, 255, 45)
					: Shade(tone.main, tone.main.hsvSaturationF() * 0.5, 1., 90);
				blob(QPointF(width * 0.2, height * 0.68), side * 0.26, main);
				blob(QPointF(width * 0.06, height * 0.18), side * 0.2, second);
				blob(QPointF(width * 0.4, height * 0.95), side * 0.16, light);
				blob(QPointF(width * 0.78, height * 0.3), side * 0.24, Shade(second, second.hsvSaturationF(), 0.5, 70));
			}
			auto corner = QRadialGradient(QPointF(width * 0.92, height * 1.05), side * 0.55);
			corner.setColorAt(0., cornerColor);
			corner.setColorAt(1., QColor(0, 0, 0, 0));
			q.fillRect(full, corner);
			auto vignette = QRadialGradient(full.center(), side * 0.72);
			vignette.setColorAt(0.5, QColor(0, 0, 0, 0));
			vignette.setColorAt(1., QColor(0, 0, 0, 150));
			q.fillRect(full, vignette);
		}
		if (dim > 0) {
			q.fillRect(full, QColor(0, 0, 0, std::clamp(dim, 0, 80) * 255 / 100));
		}
	}
	if (saturation != 100) {
		// The cover photo carries its own colours, so the user's saturation is applied to the finished scene.
		const auto factor = std::clamp(saturation, 0, 160) / 100.;
		for (auto y = 0; y != background.height(); ++y) {
			auto line = reinterpret_cast<QRgb*>(background.scanLine(y));
			for (auto x = 0; x != background.width(); ++x) {
				const auto pixel = line[x];
				const auto luma = 0.3 * qRed(pixel) + 0.59 * qGreen(pixel) + 0.11 * qBlue(pixel);
				const auto shift = [&](int channel) {
					return std::clamp(int(luma + (channel - luma) * factor), 0, 255);
				};
				line[x] = qRgb(shift(qRed(pixel)), shift(qGreen(pixel)), shift(qBlue(pixel)));
			}
		}
	}
	{
		auto small = background.scaled(
			std::max(1, background.width() / 5),
			std::max(1, background.height() / 5),
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
		small.setDevicePixelRatio(1.);
		result.frost = (glassBlur > 0)
			? Images::BlurLargeImage(std::move(small), std::min(glassBlur, 12))
			: std::move(small);
	}
	result.background = std::move(background);

	const auto glowSize = size * ratio;
	auto glow = QImage(glowSize, QImage::Format_ARGB32_Premultiplied);
	glow.fill(Qt::transparent);
	{
		auto q = QPainter(&glow);
		const auto full = QRectF(QPointF(), QSizeF(glowSize));
		const auto side = std::max(glowSize.width(), glowSize.height());
		// The red glow belongs to the health scene; any other track glows in its cover's colour.
		const auto own = toned && !bleeding;
		auto red = QRadialGradient(QPointF(full.width() * 0.5, full.height() * 1.15), side * 1.05);
		red.setColorAt(0., own
			? (tone.mono ? QColor(220, 220, 235, 110) : Shade(tone.main, tone.main.hsvSaturationF(), 0.95, 150))
			: purple ? QColor(210, 100, 255, 150) : blue ? QColor(90, 120, 255, 150) : QColor(200, 20, 38, 160));
		red.setColorAt(0.6, own
			? (tone.mono ? QColor(150, 150, 165, 40) : Shade(tone.main, tone.main.hsvSaturationF(), 0.7, 60))
			: purple ? QColor(130, 60, 220, 60) : blue ? QColor(60, 60, 200, 60) : QColor(140, 10, 26, 60));
		red.setColorAt(1., QColor(0, 0, 0, 0));
		q.fillRect(full, red);
		auto corner = QRadialGradient(QPointF(full.width() * 0.92, full.height() * 1.05), side * 0.55);
		corner.setColorAt(0., own
			? (tone.mono ? QColor(235, 235, 245, 80) : Shade(tone.second, tone.second.hsvSaturationF(), 1., 120))
			: purple ? QColor(255, 120, 220, 120) : blue ? QColor(150, 110, 255, 120) : QColor(190, 20, 38, 120));
		corner.setColorAt(1., QColor(0, 0, 0, 0));
		q.fillRect(full, corner);
	}
	glow.setDevicePixelRatio(ratio);
	result.glow = std::move(glow);

	// Energetic passages warm the scene; baked once, then only its opacity changes per frame.
	auto light = QImage(glowSize, QImage::Format_ARGB32_Premultiplied);
	light.fill(Qt::transparent);
	{
		auto q = QPainter(&light);
		const auto full = QRectF(QPointF(), QSizeF(glowSize));
		auto gradient = QRadialGradient(
			QPointF(full.width() * 0.3, full.height()),
			double(std::max(glowSize.width(), glowSize.height())));
		const auto warm = (toned && !tone.mono)
			? Shade(tone.second, tone.second.hsvSaturationF(), 1., 70)
			: QColor(255, 120, 35, 70);
		gradient.setColorAt(0., warm);
		gradient.setColorAt(1., QColor(0, 0, 0, 0));
		q.fillRect(full, gradient);
	}
	light.setDevicePixelRatio(ratio);
	result.light = std::move(light);
	return result;
}

QString OffsetsPath() {
	return cWorkingDir() + u"tdata/whitegram/lyrics_offsets.json"_q;
}

QJsonObject &Offsets() {
	static auto result = [] {
		auto file = QFile(OffsetsPath());
		return file.open(QIODevice::ReadOnly)
			? QJsonDocument::fromJson(file.readAll()).object()
			: QJsonObject();
	}();
	return result;
}

QString OffsetKey(const QString &artist, const QString &title) {
	return (artist.trimmed() + u" - "_q + title.trimmed()).toLower();
}

void SaveOffsets() {
	QDir().mkpath(cWorkingDir() + u"tdata/whitegram"_q);
	auto file = QFile(OffsetsPath());
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		file.write(QJsonDocument(Offsets()).toJson(QJsonDocument::Compact));
	}
}

[[nodiscard]] std::vector<Lyrics::Word> SplitWords(const QString &text) {
	auto result = std::vector<Lyrics::Word>();
	const auto parts = text.split(QChar(u' '), Qt::SkipEmptyParts);
	for (auto i = 0; i != parts.size(); ++i) {
		auto word = Lyrics::Word();
		word.text = parts[i] + ((i + 1 < parts.size()) ? u" "_q : QString());
		result.push_back(std::move(word));
	}
	return result;
}

[[nodiscard]] QString Time(std::int64_t ms) {
	return Ui::FormatDurationText(std::max<std::int64_t>(ms, 0) / 1000);
}

[[nodiscard]] std::vector<float> HeartbeatPattern() {
	return {
		0.05f, 0.10f, 0.06f, 0.f, 0.f, -0.14f, 1.f, 0.55f, -0.38f, -0.1f,
		0.f, 0.03f, 0.10f, 0.18f, 0.22f, 0.17f, 0.08f, 0.02f,
	};
}

void FillProgress(QPainter &p, const QRectF &rect, double progress, QColor active) {
	const auto radius = rect.height() / 2.;
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 46));
	p.drawRoundedRect(rect, radius, radius);
	if (progress > 0.) {
		p.setBrush(active);
		p.drawRoundedRect(
			QRectF(rect.left(), rect.top(), std::max(rect.height(), rect.width() * progress), rect.height()),
			radius,
			radius);
	}
}

using ::Whitegram::Music::Words::FindCategory;
namespace Words = ::Whitegram::Music::Words;

constexpr auto kSceneHoldMs = std::int64_t(6000);
constexpr auto kSceneTailMs = std::int64_t(1500);

// The topic of every word of a line; a number counts when nothing better is sung there.
[[nodiscard]] std::vector<int> LineCategories(const QStringList &words) {
	auto normalized = QStringList();
	normalized.reserve(words.size());
	for (const auto &word : words) {
		normalized.push_back(Lyrics::NormalizedWord(word));
	}
	auto result = std::vector<int>(words.size(), Words::kNoCategory);
	for (auto i = 0; i != int(words.size()); ++i) {
		result[i] = Words::LineWordCategory(normalized, i);
		if (!result[i] && Words::NumberValue(normalized[i]) > 2) {
			result[i] = Words::kNumber;
		}
	}
	return result;
}

struct SceneLook {
	KaraokeIcon icon = KaraokeIcon::Music;
	QColor color;
	const char *ru = "";
	const char *en = "";
};

[[nodiscard]] SceneLook LookOf(int category) {
	switch (category) {
	case Words::kSnow: return { KaraokeIcon::Snow, QColor(80, 160, 250), "Зима", "Winter" };
	case Words::kAlone: return { KaraokeIcon::Radar, QColor(90, 120, 220), "Одиночество", "Loneliness" };
	case Words::kNight: return { KaraokeIcon::Moon, QColor(110, 90, 230), "Ночь", "Night" };
	case Words::kWords: return { KaraokeIcon::Message, QColor(64, 190, 100), "Слова", "Words" };
	case Words::kFriends: return { KaraokeIcon::People, QColor(255, 110, 170), "Друзья", "Friends" };
	case Words::kAnger: return { KaraokeIcon::Flame, QColor(255, 69, 78), "Злость", "Anger" };
	case Words::kQueen: return { KaraokeIcon::Crown, QColor(240, 170, 40), "Корона", "Crown" };
	case Words::kFace: return { KaraokeIcon::Face, QColor(255, 110, 160), "Взгляд", "Look" };
	case Words::kSwear: return { KaraokeIcon::Mic, QColor(255, 69, 78), "Крепкие слова", "Strong words" };
	case Words::kLove: return { KaraokeIcon::Heart, QColor(255, 80, 140), "Любовь", "Love" };
	case Words::kHealth: return { KaraokeIcon::Pill, QColor(245, 80, 90), "Боль", "Pain" };
	case Words::kRain: return { KaraokeIcon::Rain, QColor(70, 130, 240), "Дождь", "Rain" };
	case Words::kTears: return { KaraokeIcon::Drop, QColor(80, 140, 240), "Грусть", "Sadness" };
	case Words::kMemory: return { KaraokeIcon::Camera, QColor(230, 130, 90), "Память", "Memory" };
	case Words::kEnemy: return { KaraokeIcon::Target, QColor(235, 70, 70), "Враги", "Enemies" };
	case Words::kGrave: return { KaraokeIcon::Hourglass, QColor(130, 130, 150), "Конец", "The end" };
	case Words::kRoad: return { KaraokeIcon::Route, QColor(50, 170, 120), "Дорога", "Road" };
	case Words::kForever: return { KaraokeIcon::Infinity, QColor(230, 80, 200), "Вечность", "Eternity" };
	case Words::kSleep: return { KaraokeIcon::Bed, QColor(90, 90, 210), "Сон", "Sleep" };
	case Words::kMorning: return { KaraokeIcon::Sunrise, QColor(255, 150, 60), "Утро", "Morning" };
	case Words::kWish: return { KaraokeIcon::Star, QColor(250, 180, 40), "Мечты", "Dreams" };
	case Words::kNear: return { KaraokeIcon::Pin, QColor(255, 100, 150), "Близость", "Closeness" };
	case Words::kLost: return { KaraokeIcon::Search, QColor(120, 130, 150), "Поиск", "Searching" };
	case Words::kCalls: return { KaraokeIcon::Phone, QColor(52, 190, 90), "Звонки", "Calls" };
	case Words::kRun: return { KaraokeIcon::Steps, QColor(52, 190, 90), "Движение", "Running" };
	case Words::kDance: return { KaraokeIcon::Music, QColor(250, 70, 110), "Музыка", "Music" };
	case Words::kNumber: return { KaraokeIcon::Hash, QColor(255, 140, 60), "Счёт", "Count" };
	case Words::kDate: return { KaraokeIcon::Calendar, QColor(255, 80, 90), "Даты", "Dates" };
	case Words::kTime: return { KaraokeIcon::Clock, QColor(255, 150, 40), "Время", "Time" };
	case Words::kMoney: return { KaraokeIcon::Card, QColor(46, 180, 100), "Деньги", "Money" };
	case Words::kSpeed: return { KaraokeIcon::Gauge, QColor(60, 140, 240), "Скорость", "Speed" };
	case Words::kFire: return { KaraokeIcon::Flame, QColor(255, 120, 40), "Огонь", "Fire" };
	case Words::kSecret: return { KaraokeIcon::Lock, QColor(150, 120, 70), "Тайны", "Secrets" };
	case Words::kMoon: return { KaraokeIcon::Moon, QColor(110, 90, 230), "Космос", "Space" };
	case Words::kSun: return { KaraokeIcon::Sun, QColor(255, 170, 40), "Солнце", "Sun" };
	case Words::kSea: return { KaraokeIcon::Wave, QColor(40, 160, 210), "Море", "Sea" };
	case Words::kDark: return { KaraokeIcon::Ghost, QColor(120, 80, 190), "Тьма", "Darkness" };
	case Words::kTired: return { KaraokeIcon::Battery, QColor(200, 130, 70), "Усталость", "Tiredness" };
	}
	return { KaraokeIcon::Music, QColor(250, 70, 110), "Музыка", "Music" };
}

// "Завтра", "в пятницу", "сентябрь": the day the song is about, today when it names none.
[[nodiscard]] QDate SungDate(const QString &text) {
	const auto today = QDate::currentDate();
	const auto word = Lyrics::NormalizedWord(text.section(QChar(u' '), -1));
	const auto is = [&](const char *ru, const char *en) {
		return word.startsWith(QString::fromUtf8(ru)) || word.startsWith(QString::fromUtf8(en));
	};
	if (is("завтра", "tomorrow")) {
		return today.addDays(1);
	} else if (is("вчера", "yesterday")) {
		return today.addDays(-1);
	}
	static const auto days = std::array<std::pair<const char*, const char*>, 7>{ {
		{ "понедельник", "monday" }, { "вторник", "tuesday" }, { "сред", "wednesday" }, { "четверг", "thursday" },
		{ "пятниц", "friday" }, { "суббот", "saturday" }, { "воскресен", "sunday" } } };
	static const auto months = std::array<std::pair<const char*, const char*>, 12>{ {
		{ "январ", "january" }, { "феврал", "february" }, { "март", "march" }, { "апрел", "april" }, { "май", "may" }, { "июн", "june" },
		{ "июл", "july" }, { "август", "august" }, { "сентябр", "september" }, { "октябр", "october" }, { "ноябр", "november" }, { "декабр", "december" } } };
	for (auto k = 0; k != 7; ++k) {
		if (is(days[k].first, days[k].second)) {
			return today.addDays((k + 1 - today.dayOfWeek() + 7) % 7);
		}
	}
	for (auto k = 0; k != 12; ++k) {
		if (is(months[k].first, months[k].second)) {
			return (today.month() == k + 1) ? today : QDate(today.year() + (k + 1 < today.month() ? 1 : 0), k + 1, 1);
		}
	}
	return today;
}

} // namespace

std::pair<QColor, QColor> CoverTones(const QImage &cover) {
	const auto tone = ExtractTone(cover);
	return { tone.main, tone.second };
}

QColor LyricsLineTone(const QString &line) {
	for (const auto category : LineCategories(line.split(QChar(u' '), Qt::SkipEmptyParts))) {
		const auto info = FindCategory(category);
		if (info && info->accent.isValid() && info->id != Words::kSwear) {
			return info->accent;
		}
	}
	return QColor();
}

LyricsWindow::LyricsWindow(not_null<QWidget*> parent)
: RpWidget(parent)
, _ecg(kEcgSamples, 0.f)
, _ecgPattern(HeartbeatPattern()) {
	_appliedStyle = KStyle();
	setMouseTracking(true);
	setFocusPolicy(Qt::StrongFocus);
	setAttribute(Qt::WA_OpaquePaintEvent);
	WhiteFeatures::EyeBackground::KeepOut(this);
	hide();
	setGeometry(parent->rect());
	for (auto i = 0; i != kParticles * kMaxStrength; ++i) {
		const auto big = (i % 9 == 0);
		_particles.push_back({
			.x = Hash01(i, 1, 7),
			.y = Hash01(i, 2, 7),
			.radius = big ? (5. + 9. * Hash01(i, 3, 7)) : (0.8 + 1.8 * Hash01(i, 3, 7)),
			.speed = 0.008 + 0.03 * Hash01(i, 4, 7),
			.phase = 6.28 * Hash01(i, 5, 7),
			.alpha = big ? (0.04 + 0.05 * Hash01(i, 6, 7)) : (0.25 + 0.5 * Hash01(i, 6, 7)),
		});
	}
	base::install_event_filter(this, parent, [=](not_null<QEvent*> event) {
		if (event->type() == QEvent::Resize) {
			if (!isWindow()) {
				setGeometry(parentWidget()->rect());
			}
			_layoutSize = QSize();
		}
		return base::EventFilterResult::Continue;
	});
	_animation.init([=](crl::time now) {
		if (Exposed(this)) {
			tick(now);
		}
		return isVisible();
	});
	_frameTimer.setCallback([=] {
		if (isVisible() && Exposed(this)) {
			tick(crl::now());
			requestFrame();
		}
	});
	sizeValue(
	) | rpl::on_next([=](QSize) {
		syncGpu();
	}, lifetime());
	WhiteSettings::getInstance().musicKaraokeCoverPathValue(
	) | rpl::on_next([=](const QString &path) {
		loadCustomCover(path);
	}, lifetime());
	WhiteSettings::getInstance().musicLyricsTranslateChanges(
	) | rpl::on_next([=](bool) {
		_translation = {};
		requestTranslation();
		_layoutSize = QSize();
		update();
	}, lifetime());
	WhiteSettings::getInstance().musicWeatherCityChanges(
	) | rpl::on_next([=](const QString &) {
		if (_demo) {
			return;
		}
		_weather = {};
		requestWeather(true);
	}, lifetime());
	rpl::merge(
		WhiteSettings::getInstance().musicLyricsFontScaleChanges() | rpl::to_empty,
		WhiteSettings::getInstance().musicLyricsKeywordChanges() | rpl::to_empty
	) | rpl::on_next([=] {
		_layoutSize = QSize();
		update();
	}, lifetime());
	::Whitegram::Music::StyleChanges(
	) | rpl::on_next([=] {
		applyStyle();
	}, lifetime());
}

void LyricsWindow::applyStyle() {
	auto changed = std::exchange(_appliedStyle, KStyle());
	const auto glassChanged = !std::equal(
		begin(changed.elements),
		end(changed.elements),
		begin(_appliedStyle.elements),
		[](const auto &a, const auto &b) {
			return (a.transparency == b.transparency) && (a.frost == b.frost) && (a.edge == b.edge);
		});
	const auto looksWere = ::Whitegram::Music::EffectFactor(changed, Effect::WordEffects);
	if (const auto looks = Strength(Effect::WordEffects); looks != looksWere) {
		for (auto &line : _lines) {
			line.sungSharp = line.sungBlurred = QPixmap();
			if (!looks != !looksWere) {
				line.sharp = line.blurred = QPixmap();
			}
		}
	}
	changed.elements = _appliedStyle.elements;
	changed.effects = _appliedStyle.effects;
	if (changed == _appliedStyle) {
		// WHY: a drag in the editor changes places and strengths many times a second, the text and background caches survive it.
		const auto was = _geometry;
		computeGeometry();
		if (was.lyrics.size() != _geometry.lyrics.size()) {
			_layoutSize = QSize();
		}
		if (was.nowCard.size() != _geometry.nowCard.size()) {
			_cardArt = QPixmap();
		}
		if (was.toast != _geometry.toast) {
			_toastCache = QPixmap();
		}
		if (glassChanged) {
			_glassCache.clear();
			_toastCache = QPixmap();
			refreshLayers();
		}
		const auto &g = _geometry;
		const auto used = std::array{
			g.nowCard,
			g.playerCard,
			g.leftCard,
			g.rightCard,
			g.pulseStrip,
			g.factCard,
			g.trackBar,
		};
		std::erase_if(_glassCache, [&](const auto &entry) {
			return std::find(used.begin(), used.end(), entry.first) == used.end();
		});
		update();
		return;
	}
	_glassCache.clear();
	_cardArt = QPixmap();
	_toastCache = QPixmap();
	_widgetFrameKind = { Widget::None, Widget::None };
	refreshLayers();
	_layoutSize = QSize();
	_rotationAt = 0;
	updateTone();
	requestBackdrop(false);
	if (_shown) {
		// The choice between the video card and the processor works at once.
		createGpu();
	}
	syncGpu();
	update();
}

const std::vector<LyricsWindow::WidgetInfo> &LyricsWindow::Widgets() {
	// Groups: 0 health, 1 time, 2 people, 3 places, 4 music, 5 things.
	static const auto result = std::vector<WidgetInfo>{
		{ int(Widget::Pulse), "Пульс", "Heart rate", 0 },
		{ int(Widget::Pills), "Лекарства", "Medications", 0 },
		{ int(Widget::Sleep), "Сон", "Sleep", 0 },
		{ int(Widget::Battery), "Заряд", "Battery", 0 },
		{ int(Widget::Paleness), "О чём песня", "Song topics", 4 },
		{ int(Widget::Rings), "Кольца активности", "Activity rings", 0 },
		{ int(Widget::Steps), "Шаги", "Steps", 0 },
		{ int(Widget::Heat), "Температура", "Temperature", 0 },
		{ int(Widget::Clock), "Часы", "Clock", 1 },
		{ int(Widget::StoppedClock), "Остановленные часы", "Stopped clock", 1 },
		{ int(Widget::Alarm), "Будильник", "Alarm", 1 },
		{ int(Widget::Stopwatch), "Секундомер", "Stopwatch", 1 },
		{ int(Widget::Infinity), "Бесконечность", "Infinity", 1 },
		{ int(Widget::ScreenTime), "Экранное время", "Screen time", 1 },
		{ int(Widget::Calendar), "Календарь", "Calendar", 1 },
		{ int(Widget::Moon), "Фаза луны", "Moon phase", 1 },
		{ int(Widget::Messages), "Сообщения", "Messages", 2 },
		{ int(Widget::Friends), "Друзья", "Friends", 2 },
		{ int(Widget::FaceId), "Face ID", "Face ID", 2 },
		{ int(Widget::Emblem), "Знак темы", "Topic sign", 5 },
		{ int(Widget::Ring), "Любовь", "Love", 2 },
		{ int(Widget::MissedList), "Пропущенные", "Missed calls", 2 },
		{ int(Widget::Phone), "Телефон", "Phone", 2 },
		{ int(Widget::Target), "Цель", "Target", 2 },
		{ int(Widget::Block), "Блокировка", "Block", 2 },
		{ int(Widget::Weather), "Погода", "Weather", 3 },
		{ int(Widget::Radar), "Радар", "Radar", 3 },
		{ int(Widget::Route), "Маршрут", "Route", 3 },
		{ int(Widget::Geo), "Расстояние", "Distance", 3 },
		{ int(Widget::Compass), "Компас", "Compass", 3 },
		{ int(Widget::Speed), "Спидометр", "Speedometer", 3 },
		{ int(Widget::Recorder), "Диктофон", "Voice memo", 4 },
		{ int(Widget::Spectrum), "Спектр", "Spectrum", 4 },
		{ int(Widget::Rhythm), "Ритм", "Rhythm", 4 },
		{ int(Widget::Note), "Заметка с припевом", "Chorus note", 4 },
		{ int(Widget::Counter), "Счётчик слова", "Word counter", 5 },
		{ int(Widget::Dots), "Точки", "Dots", 5 },
		{ int(Widget::Reminders), "Напоминания", "Reminders", 5 },
		{ int(Widget::Search), "Поиск", "Search", 5 },
		{ int(Widget::Wallet), "Кошелёк", "Wallet", 5 },
		{ int(Widget::Lock), "Замок", "Locked note", 5 },
	};
	return result;
}

void LyricsWindow::toggle(bool shown) {
	if (_shown == shown) {
		return;
	}
	_shown = shown;
	if (shown) {
		// WHY: a window chooses how it reaches the screen when it is made, so the surface must exist before that.
		createGpu();
	}
	_transitionSharp = QPixmap();
	_transitionBlur = QPixmap();
	setAttribute(Qt::WA_OpaquePaintEvent, false);
	if (shown) {
		if (!_home) {
			_home = parentWidget();
			// WHY: while it is a separate window the old parent no longer owns it.
			connect(_home, &QObject::destroyed, this, &QObject::deleteLater);
		}
		const auto main = _home ? _home->window() : nullptr;
		_focusBefore = main ? main->focusWidget() : nullptr;
		const auto windowed = main
			&& !main->isMaximized()
			&& !main->isFullScreen();
		if (windowed) {
			// WHY: a small Telegram window would squeeze the karaoke, so it opens over
			// the whole screen while the Telegram window keeps its own place and size.
			const auto screen = main->screen();
			setParent(nullptr, Qt::Window | Qt::FramelessWindowHint);
			setWindowTitle(Tr("Караоке", "Karaoke"));
			setGeometry(screen ? screen->geometry() : main->geometry());
		} else if (isWindow() && _home) {
			setParent(_home);
			setGeometry(_home->rect());
		} else {
			setGeometry(parentWidget()->rect());
		}
		if (!_everShown) {
			_everShown = true;
			requestTranslation();
		}
		prewarm();
		refreshLayers();
		if (isWindow()) {
			setWindowOpacity(0.);
		}
		show();
		raise();
		if (isWindow()) {
			activateWindow();
		}
		setFocus();
		_lastTick = 0;
		_statsAt = 0;
		_stats = {};
		if (!_animation.animating()) {
			_animation.start();
		}
		requestWeather(false);
		showToast(
			ToastKind::Music,
			Tr("МУЗЫКА", "MUSIC"),
			Tr("Сейчас играет", "Now playing"),
			_artist.isEmpty() ? _title : (_artist + QString::fromUtf8(" — ") + _title));
	}
	if (isWindow()) {
		setWindowOpacity(shown ? 0. : 1.);
	}
	_showAnimation.start([=] {
		update();
		if (isWindow()) {
			setWindowOpacity(_showAnimation.value(_shown ? 1. : 0.));
		}
		if (_showAnimation.animating()) {
			return;
		} else if (_shown) {
			setAttribute(Qt::WA_OpaquePaintEvent, true);
			_transitionSharp = QPixmap();
			_transitionBlur = QPixmap();
			syncGpu();
		} else {
			if (!isWindow() && _home && window()->focusWidget() == this) {
				// Qt hands the focus of a hidden widget to the chats search field.
				const auto before = _focusBefore.data();
				((before && before->isVisible()) ? before : _home.data())->setFocus();
			}
			hide();
			_animation.stop();
			_frameTimer.cancel();
			if (isWindow() && _home) {
				setWindowOpacity(1.);
				setParent(_home);
				setGeometry(_home->rect());
				hide();
				if (const auto main = _home->window()) {
					main->activateWindow();
				}
			}
		}
	}, shown ? 0. : 1., shown ? 1. : 0., shown ? kShowDuration : kHideDuration, anim::easeOutCubic);
	syncGpu();
}

bool LyricsWindow::shown() const {
	return _shown;
}

void LyricsWindow::startDemo(const KaraokeDemo &demo) {
	_demo = true;
	_duration = demo.duration;
	setAttribute(Qt::WA_TransparentForMouseEvents);
	setFocusPolicy(Qt::NoFocus);
	setTrack(demo.artist, demo.title);
	setCover(demo.cover, demo.blurred, demo.accent);
	setLyrics(demo.lyrics, false);
	setAnalysis(demo.analysis);
	_weather = demo.weather;
	createGpu();
	_shown = true;
	show();
	syncGpu();
	_animation.start();
}

void LyricsWindow::showDemoToast() {
	switch (_demoToast++ % 3) {
	case 0:
		showToast(
			ToastKind::Music,
			Tr("МУЗЫКА", "MUSIC"),
			Tr("Сейчас играет", "Now playing"),
			_artist + QString::fromUtf8(" — ") + _title);
		break;
	case 1:
		showToast(
			ToastKind::Health,
			Tr("ЗДОРОВЬЕ", "HEALTH"),
			Tr("Любовь падает", "Love is falling"),
			QString::fromUtf8("100% → 12% за пару секунд"));
		break;
	case 2:
		showToast(
			ToastKind::Message,
			Tr("СООБЩЕНИЯ", "MESSAGES"),
			Tr("Ты", "You"),
			Tr("Так выглядят уведомления по словам песни", "This is how the song's notifications look"));
		break;
	}
}

void LyricsWindow::setTrack(const QString &rawArtist, const QString &rawTitle) {
	// A file without tags shows its name: drop the extension and lift "(prod. X)" into the artist line.
	static const auto extension = QRegularExpression(
		uR"(\.(mp3|m4a|flac|ogg|opus|wav|aac)$)"_q,
		QRegularExpression::CaseInsensitiveOption);
	static const auto producer = QRegularExpression(
		uR"(\s*[\(\[]\s*(prod\.?\s+[^\)\]]+)[\)\]])"_q,
		QRegularExpression::CaseInsensitiveOption);
	auto title = rawTitle.trimmed();
	title.remove(extension);
	auto artist = rawArtist.trimmed();
	if (artist.isEmpty()) {
		const auto match = producer.match(title);
		if (match.hasMatch() && match.capturedStart() > 0) {
			artist = match.captured(1).trimmed();
			title.remove(match.capturedStart(), match.capturedLength());
		}
	}
	const auto changed = (artist != _artist) || (title != _title);
	_artist = artist;
	_title = title;
	if (changed) {
		_lyricsOffset = std::int64_t(Offsets().value(OffsetKey(artist, title)).toDouble());
		_moodEnergy = _moodRain = _moodDark = 0.;
		dropFilm();
	}
	if (changed && _shown && !title.isEmpty()) {
		showToast(
			ToastKind::Music,
			Tr("МУЗЫКА", "MUSIC"),
			Tr("Сейчас играет", "Now playing"),
			artist.isEmpty() ? title : (artist + QString::fromUtf8(" — ") + title));
	}
	update();
}

void LyricsWindow::setCover(QPixmap art, QPixmap blurred, QColor accent) {
	if (art.cacheKey() == _art.cacheKey()
		&& blurred.cacheKey() == _blurred.cacheKey()
		&& accent == _accent) {
		return;
	}
	_art = std::move(art);
	_blurred = std::move(blurred);
	_accent = accent;
	updateTone();
	_cardArt = QPixmap();
	requestBackdrop(false);
	update();
}

void LyricsWindow::setLyrics(const Lyrics::Data &data, bool loading) {
	const auto same = (data.hasData == _data.hasData)
		&& (data.synced == _data.synced)
		&& (data.revision == _data.revision)
		&& (data.autoSynced == _data.autoSynced)
		&& (data.title == _data.title)
		&& (data.artist == _data.artist)
		&& (data.source == _data.source)
		&& (data.lines.size() == _data.lines.size())
		&& (data.lines.empty()
			|| (data.lines.front().text == _data.lines.front().text
				&& data.lines.front().ms == _data.lines.front().ms
				&& data.lines.back().text == _data.lines.back().text));
	if (same && loading == _loading) {
		return;
	}
	_data = data;
	_loading = loading;
	_film.planned = false;
	_scroll = 0.;
	_velocity = 0.;
	_manualOffset = 0.;
	_active = -1;
	_interlude = 0.;
	_interludeNext = -1;
	_layoutSize = QSize();
	detectTheme();
	buildScenes();
	updateTone();
	_translation = {};
	requestTranslation();
	requestBackdrop(false);
	scheduleHiddenLayout();
	update();
}

void LyricsWindow::setAnalysis(std::shared_ptr<const Analysis::Result> analysis) {
	_analysis = std::move(analysis);
	_wasChorus = false;
	_lastBeatMs = -1;
	update();
}

void LyricsWindow::setPlayback(
		std::int64_t positionMs,
		std::int64_t durationMs,
		bool playing,
		double speed) {
	_basePosition = positionMs;
	_baseAt = crl::now();
	_duration = durationMs;
	_playing = playing;
	_speed = (speed > 0.) ? speed : 1.;
}

void LyricsWindow::setSeekCallback(Fn<void(std::int64_t)> callback) {
	_seek = std::move(callback);
}

void LyricsWindow::setPositionCallback(Fn<std::int64_t()> callback) {
	_positionCallback = std::move(callback);
}

void LyricsWindow::setSaveCallbacks(Fn<int()> state, Fn<void()> toggle) {
	_profileState = std::move(state);
	_toggleProfile = std::move(toggle);
}

std::int64_t LyricsWindow::position() const {
	if (_positionCallback) {
		return _positionCallback();
	}
	if (!_playing || !_baseAt) {
		return _basePosition;
	}
	const auto elapsed = std::min<crl::time>(crl::now() - _baseAt, 2000);
	return _basePosition + std::int64_t(elapsed * _speed);
}

int LyricsWindow::activeIndex(std::int64_t position) const {
	return _data.synced ? Lyrics::ActiveLineIndex(_data, position) : -1;
}

bool LyricsWindow::interludeAt(std::int64_t position, double *progress, int *next) const {
	if (!_data.synced || _data.lines.empty()) {
		return false;
	}
	const auto active = activeIndex(position);
	const auto following = active + 1;
	if (following >= int(_data.lines.size())) {
		return false;
	}
	const auto from = (active >= 0)
		? std::max(_data.lines[active].endMs, _data.lines[active].ms)
		: std::int64_t(0);
	const auto till = _data.lines[following].ms;
	if (till - from < kInterludeMs || position < from + 300 || position >= till - 150) {
		return false;
	}
	if (progress) {
		*progress = std::clamp(double(position - from) / double(till - from), 0., 1.);
	}
	if (next) {
		*next = following;
	}
	return true;
}

double LyricsWindow::lineTop(int index) const {
	const auto room = (_interludeNext > 0 && index >= _interludeNext && Strength(Effect::Interlude) > 0.)
		? (_rowHeight * kInterludeRoom * _interlude)
		: 0.;
	return _lines[index].top + room;
}

void LyricsWindow::paintInterlude(QPainter &p, double y) {
	const auto strength = std::min(1., Strength(Effect::Interlude));
	if (strength <= 0. || _interlude < 0.01 || _interludeNext < 0 || _interludeNext >= int(_lines.size())) {
		return;
	}
	const auto &area = _geometry.lyrics;
	const auto radius = _rowHeight * 0.1;
	const auto breath = 1. + 0.14 * std::sin(crl::now() / 1000. * 2. * kPi * 0.7);
	// The dots fill one by one across the break and shrink away just before the next line.
	const auto closing = std::clamp((1. - _interludeProgress) / 0.08, 0., 1.);
	p.setPen(Qt::NoPen);
	for (auto k = 0; k != 3; ++k) {
		const auto fill = std::clamp(_interludeProgress * 3. - k, 0., 1.);
		const auto r = radius * breath * (0.55 + 0.45 * closing);
		p.setOpacity(strength * _interlude * (0.28 + 0.72 * fill) * (0.3 + 0.7 * closing));
		p.setBrush(LyricsColor());
		p.drawEllipse(QPointF(area.left() + radius * 1.3 + k * radius * 3.4, y), r, r);
	}
	p.setOpacity(1.);
}

QFont LyricsWindow::makeFont(double size, int weight) const {
	const auto pixel = std::max(_demo ? 4 : 8, int(std::round(size)));
	const auto key = (pixel << 10) | (weight & 0x3FF);
	if (const auto i = _fontCache.find(key); i != _fontCache.end()) {
		return i->second;
	}
	if (_fontCache.size() > 512) {
		_fontCache.clear();
	}
	// WHY: a live QFont keeps its engine and glyph cache referenced, so Qt's
	// global font cache cannot evict them between frames in a busy client.
	auto result = st::normalFont->f;
	result.setFamilies({
		u"SF Pro Display"_q,
		u"Segoe UI"_q,
		u"Helvetica Neue"_q,
		result.family(),
	});
	result.setPixelSize(pixel);
	result.setWeight(QFont::Weight(weight));
	_fontCache.emplace(key, result);
	return result;
}

QFont LyricsWindow::lyricFont() const {
	const auto &style = KStyle();
	const auto scale = WhiteSettings::getInstance().musicLyricsFontScale() / 100. * style.lyricsScale / 100.;
	const auto narrow = !_geometry.wide;
	const auto size = narrow
		? std::clamp(_geometry.lyrics.width() * 0.08, 24., 64.)
		: 72. * _geometry.unit;
	// Display type is set tight, like SF Pro Display in the reference players.
	auto result = makeFont(size * scale, QFont::Bold);
	if (!style.lyricsFont.isEmpty()) {
		result.setFamilies(QStringList(style.lyricsFont) + result.families());
	}
	result.setLetterSpacing(QFont::PercentageSpacing, 96.);
	return result;
}

double LyricsWindow::anchorY() const {
	return _geometry.lyrics.top() + (!_geometry.wide
		? _geometry.lyrics.height() * 0.18
		: _geometry.lyrics.height() * 0.3);
}

bool LyricsWindow::inChorus(std::int64_t position) const {
	return _analysis && _analysis->inChorus(position);
}

bool LyricsWindow::alarm() const {
	return _heart >= kAlarmHeart;
}

std::int64_t LyricsWindow::nextChorusStart(std::int64_t position) const {
	if (!_analysis) {
		return -1;
	}
	for (const auto &section : _analysis->chorus) {
		if (section.startMs > position) {
			return section.startMs;
		}
	}
	return -1;
}

float LyricsWindow::pulse(std::int64_t position) const {
	if (!_analysis || !_analysis->ok
		|| !WhiteSettings::getInstance().musicLyricsBassPulse()) {
		return 0.f;
	}
	return _analysis->pulseAt(position) * (inChorus(position) ? 1.f : 0.5f);
}

double LyricsWindow::beatSmear(std::int64_t position) const {
	return std::min(1., Smooth((double(pulse(position)) - 0.14) / 0.3) * Strength(Effect::WordPop));
}

KaraokeWord LyricsWindow::karaokeWord(const LineLayout &line, int index, QPointF baseline) const {
	return KaraokeWord{
		.effect = line.look.effect,
		.text = line.words[index].text.trimmed(),
		.font = _font,
		.baseline = baseline,
		.width = line.boxes[index].width(),
		.rowHeight = _rowHeight,
		.strength = WordLooks(),
		.glow = Strength(Effect::WordGlow),
		.ink = LyricsColor(),
		.paper = OnPaper(),
		.number = Words::NumberValue(Lyrics::NormalizedWord(line.words[index].text)),
		.time = crl::now() / 1000.,
	};
}

void LyricsWindow::computeGeometry() {
	auto &g = _geometry;
	const auto w = double(width());
	const auto h = double(height());
	// The editor shows the full-screen layout however small its canvas is.
	const auto s = std::max(_demo ? 0.1 : 0.45, std::min(w / 1920., h / 1080.));
	g.unit = g.base = s;
	g.scale.fill(1.);
	const auto ox = std::max(0., (w - 1920. * s) / 2.);
	const auto oy = std::max(0., (h - 1080. * s) / 2.);
	const auto R = [&](double x, double y, double width, double height) {
		return QRectF(ox + x * s, oy + y * s, width * s, height * s);
	};
	g.close = QRectF(w - 58. * s, 18. * s, 38. * s, 38. * s);
	g.pill = R(960. - 162., 18., 324., 58.);
	g.statusBar = QRectF(ox + 70. * s, oy + 18. * s, g.close.left() - ox - 88. * s, 38. * s);
	g.nowCard = g.playerCard = g.leftCard = g.rightCard = g.wideCard = g.weather = QRectF();
	g.save = g.more = g.seek = g.volumeIcon = g.volume = QRectF();
	g.previous = g.playPause = g.next = g.repeat = g.order = QRectF();
	g.flower = g.pulseStrip = g.factCard = g.trackBar = QRectF();
	// A line across the window ignores the side margins of the canvas.
	g.heartline = QRectF(0., oy + 720. * s, w, 220. * s);
	g.progressLine = QRectF(0., h - 30. * s, w, 30. * s);
	const auto &style = KStyle();
	g.wide = _demo || (w >= 900.);
	const auto slots = ElementOn(style, Element::LeftWidget)
		|| ElementOn(style, Element::RightWidget);
	g.cards = g.wide
		&& (style.layout != 2)
		&& (style.cover || style.player || slots);
	if (g.wide) {
		const auto places = KaraokeCardPlaces(style);
		const auto card = [&](Element element) {
			const auto &place = places[int(element)];
			return place.isEmpty()
				? QRectF()
				: R(place.x(), place.y(), place.width(), place.height());
		};
		g.nowCard = card(Element::NowCard);
		g.playerCard = card(Element::PlayerCard);
		g.leftCard = card(Element::LeftWidget);
		g.rightCard = card(Element::RightWidget);
		g.flower = R(1265., 340., 470., 740.);
		g.pulseStrip = R(60., 52., 470., 150.);
		g.factCard = R(1430., 52., 430., 262.);
		g.trackBar = R(60., 902., 660., 126.);
	}
	const auto mirrored = g.cards && (style.layout == 1);
	if (g.cards) {
		if (mirrored) {
			g.lyrics = QRectF(ox + 100. * s, oy + 168. * s, 925. * s, h - oy - 168. * s);
		} else {
			const auto left = ox + 895. * s;
			g.lyrics = QRectF(left, oy + 168. * s, w - left - 60. * s, h - oy - 168. * s);
		}
	} else if (g.wide) {
		const auto column = std::min(w - 120. * s, 1100. * s);
		g.lyrics = QRectF((w - column) / 2., oy + 168. * s, column, h - oy - 168. * s);
	} else {
		g.lyrics = QRectF(40. * s, oy + 168. * s, w - 80. * s, h - oy - 168. * s);
	}
	{
		const auto toastWidth = !g.cards
			? std::min(w - 60. * s, 640. * s)
			: mirrored
			? std::min(660. * s, g.lyrics.width())
			: std::min(660. * s, w - g.lyrics.left() - 40. * s);
		const auto left = !g.cards
			? (w - toastWidth) / 2.
			: mirrored
			? g.lyrics.left()
			: (w - 70. * s - toastWidth);
		g.toast = QRectF(left, g.lyrics.top() - 96. * s, toastWidth, 112. * s);
	}

	// A place chosen in the editor replaces the automatic one; a narrow window keeps its own layout.
	const auto target = [&](Element element) {
		const auto &rect = ElementLook(style, element).rect;
		return (g.wide && !rect.isEmpty())
			? QRectF(rect.x() * w, rect.y() * h, rect.width() * w, rect.height() * h)
			: QRectF();
	};
	const auto scaled = [&](Element element, QRectF &rect, bool keepRatio) {
		const auto to = target(element);
		if (to.isEmpty() || rect.isEmpty()) {
			return;
		}
		const auto scale = std::min(to.width() / rect.width(), to.height() / rect.height());
		const auto size = keepRatio ? (rect.size() * scale) : to.size();
		g.scale[int(element)] = scale;
		rect = QRectF(to.center() - QPointF(size.width(), size.height()) / 2., size);
	};
	scaled(Element::NowCard, g.nowCard, false);
	scaled(Element::PlayerCard, g.playerCard, true);
	scaled(Element::LeftWidget, g.leftCard, true);
	scaled(Element::RightWidget, g.rightCard, true);
	scaled(Element::Island, g.pill, true);
	scaled(Element::Toast, g.toast, true);
	scaled(Element::Flower, g.flower, false);
	scaled(Element::PulseStrip, g.pulseStrip, true);
	scaled(Element::FactCard, g.factCard, true);
	scaled(Element::TrackBar, g.trackBar, true);
	scaled(Element::Heartline, g.heartline, false);
	scaled(Element::ProgressLine, g.progressLine, false);
	if (const auto to = target(Element::StatusBar); !to.isEmpty()) {
		g.scale[int(Element::StatusBar)] = to.height() / g.statusBar.height();
		g.statusBar = to;
	}
	const auto lyrics = target(Element::Lyrics);
	g.lyricsPlaced = !lyrics.isEmpty();
	if (g.lyricsPlaced) {
		g.lyrics = lyrics;
	}
	const auto weather = target(Element::Weather);
	g.weatherPlaced = !weather.isEmpty();
	if (g.weatherPlaced) {
		g.weather = weather;
		g.scale[int(Element::Weather)] = weather.height() / (58. * 0.72 * s);
	} else {
		g.scale[int(Element::Weather)] = g.scale[int(Element::Island)];
	}

	if (!g.playerCard.isEmpty()) {
		const auto &c = g.playerCard;
		const auto k = elementUnit(Element::PlayerCard);
		const auto P = [&](double x, double y, double width, double height) {
			return QRectF(c.left() + x * k, c.top() + y * k, width * k, height * k);
		};
		g.save = P(715. - 84., 26., 46., 46.);
		g.more = QRectF();
		g.seek = P(92., 126., 715. - 184., 6.);
		g.volumeIcon = P(26., 152., 32., 32.);
		g.volume = P(62., 166., 92., 5.);
		g.previous = P(275. - 26., 142., 52., 52.);
		g.playPause = P(357. - 28., 140., 56., 56.);
		g.next = P(432. - 26., 142., 52., 52.);
		g.repeat = P(485. - 22., 146., 44., 44.);
		g.order = P(538. - 22., 146., 44., 44.);
	}
}

double LyricsWindow::elementUnit(Element element) const {
	return _geometry.base * _geometry.scale[int(element)];
}

QRectF LyricsWindow::partRect(Element element) const {
	const auto &g = _geometry;
	switch (element) {
	case Element::NowCard: return g.nowCard;
	case Element::PlayerCard: return g.playerCard;
	case Element::LeftWidget: return g.leftCard;
	case Element::RightWidget: return g.rightCard;
	case Element::Lyrics: {
		// The automatic column is wider than its text, so a part taken from it keeps the width the lines wrap at.
		const auto width = g.lyricsPlaced
			? g.lyrics.width()
			: std::min(g.lyrics.width(), (g.cards ? 640. : 1000.) * g.base);
		const auto left = KStyle().centered
			? (g.lyrics.center().x() - width / 2.)
			: g.lyrics.left();
		return QRectF(left, g.lyrics.top(), width, g.lyrics.height());
	}
	case Element::Island: return g.pill;
	case Element::StatusBar: return g.statusBar;
	case Element::Toast: return g.toast;
	case Element::Weather: return _weatherChip;
	case Element::Flower: return g.flower;
	case Element::PulseStrip: return g.pulseStrip;
	case Element::FactCard: return g.factCard;
	case Element::TrackBar: return g.trackBar;
	case Element::Heartline: return g.heartline;
	case Element::ProgressLine: return g.progressLine;
	}
	return QRectF();
}

template <typename Paint>
void LyricsWindow::paintElement(QPainter &p, Element element, const QRectF &bounds, Paint &&paint, crl::time interval) {
	const auto &style = KStyle();
	const auto opacity = ElementLook(style, element).opacity;
	if (opacity <= 0 || !ElementShown(style, element)) {
		return;
	}
	const auto unit = std::exchange(_geometry.unit, elementUnit(element));
	const auto glass = std::exchange(_glassElement, int(element));
	const auto restore = gsl::finally([&] {
		_geometry.unit = unit;
		_glassElement = glass;
	});
	if (interval > 0) {
		paintLayer(p, element, bounds, interval, 0, paint);
		return;
	} else if (_canvas) {
		_canvas->setGroupOpacity(opacity / 100.);
		paint(p);
		_canvas->setGroupOpacity(1.);
		return;
	} else if (opacity >= 100) {
		paint(p);
		return;
	}
	const auto area = bounds.toAlignedRect().intersected(rect());
	if (area.isEmpty()) {
		return;
	}
	const auto ratio = style::DevicePixelRatio();
	const auto size = area.size() * ratio;
	if (_fadeLayer.width() < size.width() || _fadeLayer.height() < size.height()) {
		_fadeLayer = QImage(size.expandedTo(_fadeLayer.size()), QImage::Format_ARGB32_Premultiplied);
		_fadeLayer.setDevicePixelRatio(ratio);
	}
	{
		const auto local = QRect(QPoint(), area.size());
		auto q = QPainter(&_fadeLayer);
		q.setCompositionMode(QPainter::CompositionMode_Source);
		q.fillRect(local, Qt::transparent);
		q.setCompositionMode(QPainter::CompositionMode_SourceOver);
		q.setRenderHint(QPainter::Antialiasing);
		q.setRenderHint(QPainter::TextAntialiasing);
		q.setClipRect(local);
		q.translate(-area.topLeft());
		paint(q);
	}
	p.save();
	p.setOpacity(p.opacity() * opacity / 100.);
	p.drawImage(area, _fadeLayer, QRect(QPoint(), size));
	p.restore();
}

template <typename Paint>
void LyricsWindow::paintLayer(
		QPainter &p,
		Element element,
		const QRectF &bounds,
		crl::time interval,
		int key,
		Paint &&paint) {
	const auto area = bounds.toAlignedRect().intersected(rect());
	if (area.isEmpty()) {
		return;
	}
	auto &layer = _layers[int(element)];
	const auto ratio = style::DevicePixelRatio();
	const auto size = area.size() * ratio;
	const auto age = crl::now() - layer.paintedAt;
	const auto stale = (layer.image.size() != size) || (layer.key != key);
	if (stale || age >= 2 * interval || (age >= interval && _layersLeft > 0)) {
		--_layersLeft;
		if (layer.image.size() != size) {
			layer.image = QImage(size, QImage::Format_ARGB32_Premultiplied);
			layer.image.setDevicePixelRatio(ratio);
		}
		layer.image.fill(Qt::transparent);
		layer.glass.clear();
		const auto outer = std::exchange(_layerGlass, &layer.glass);
		{
			auto q = QPainter(&layer.image);
			q.setRenderHint(QPainter::Antialiasing);
			q.setRenderHint(QPainter::TextAntialiasing);
			q.translate(-area.topLeft());
			paint(q);
		}
		_layerGlass = outer;
		layer.at = area.topLeft();
		layer.key = key;
		layer.paintedAt = crl::now();
	}
	const auto opacity = ElementLook(KStyle(), element).opacity / 100.;
	if (!_canvas) {
		// The painter has drawn the glass into the picture itself.
		for (auto &spot : _glassSpots) {
			if (area.contains(spot.glass.rect.center().toPoint())) {
				spot.seen = crl::now();
			}
		}
		const auto was = p.opacity();
		p.setOpacity(was * opacity);
		p.drawImage(area.topLeft(), layer.image);
		p.setOpacity(was);
		return;
	}
	const auto dark = (element == Element::Island) || (element == Element::Weather);
	const auto tint = dark ? QColor(0, 0, 0, 0) : beatTint(position());
	_canvas->setGroupOpacity(opacity);
	for (auto plate : layer.glass) {
		// A part being dragged is somewhere else by now.
		plate.rect.translate(area.topLeft() - layer.at);
		plate.tint = tint;
		_canvas->glass(p, plate);
	}
	p.drawImage(area.topLeft(), layer.image);
	_canvas->setGroupOpacity(1.);
}

void LyricsWindow::refreshLayers() {
	for (auto &layer : _layers) {
		layer.paintedAt = 0;
	}
}

void LyricsWindow::relayout() {
	const auto rebuild = RebuildTimer(_stats.rebuild, _stats.rebuilds);
	_layoutSize = size();
	_bigLine = _bigPrevious = BigLine();
	computeGeometry();
	_font = lyricFont();
	const auto metrics = QFontMetricsF(_font);
	_rowHeight = metrics.height() * 1.04;
	_ascent = metrics.ascent();
	const auto maxWidth = (!_geometry.wide || _geometry.lyricsPlaced)
		? _geometry.lyrics.width()
		: std::min(_geometry.lyrics.width(), (_geometry.cards ? 640. : 1000.) * _geometry.unit);
	const auto centered = KStyle().centered;
	const auto gap = _rowHeight * kLineGap;
	_translationFont = makeFont(std::max(13., _font.pixelSize() * 0.36), QFont::Normal);
	_translationChip = std::max(16., _font.pixelSize() * 0.3);
	_lines.clear();
	_lines.reserve(_data.lines.size());
	auto titleNames = QSet<QString>();
	{
		static const auto split = QRegularExpression(uR"([^\p{L}\p{N}]+)"_q);
		const auto parts = _title.split(split, Qt::SkipEmptyParts);
		if (parts.size() <= 3) {
			for (const auto &part : parts) {
				const auto normalized = Lyrics::NormalizedWord(part);
				if (normalized.size() >= 3) {
					titleNames.insert(normalized);
				}
			}
		}
	}
	_blooms.clear();
	_wordPainter.clear();
	_textSprites.clear();
	auto top = 0.;
	for (const auto &source : _data.lines) {
		auto line = LineLayout();
		line.words = source.words.empty() ? SplitWords(source.text) : source.words;
		auto x = 0., y = 0.;
		const auto count = int(line.words.size());
		line.boxes.resize(count);
		for (auto i = 0; i < count;) {
			auto till = i;
			while (till + 1 < count && !line.words[till].text.endsWith(QChar(u' '))) {
				++till;
			}
			auto groupWidth = 0.;
			for (auto k = i; k <= till; ++k) {
				groupWidth += metrics.horizontalAdvance(
					(k == till) ? line.words[k].text.trimmed() : line.words[k].text);
			}
			if (x > 0. && x + groupWidth > maxWidth) {
				x = 0.;
				y += _rowHeight;
			}
			for (auto k = i; k <= till; ++k) {
				const auto visible = metrics.horizontalAdvance(line.words[k].text.trimmed());
				line.boxes[k] = QRectF(x, y, visible, _rowHeight);
				x += metrics.horizontalAdvance(line.words[k].text);
			}
			i = till + 1;
		}
		if (centered) {
			// Each visual row is centred in the lyric column on its own.
			for (auto from = 0; from < count;) {
				auto till = from;
				while (till + 1 < count && line.boxes[till + 1].y() == line.boxes[from].y()) {
					++till;
				}
				const auto shift = (_geometry.lyrics.width() - line.boxes[till].right()) / 2.;
				for (auto k = from; k <= till && shift > 0.; ++k) {
					line.boxes[k].translate(shift, 0.);
				}
				from = till + 1;
			}
		}
		auto normalized = QStringList();
		auto special = std::vector<Words::Effect>(count, Words::Effect::None);
		for (auto k = 0; k != count; ++k) {
			const auto &word = line.words[k];
			const auto trimmed = word.text.trimmed();
			normalized.push_back(Lyrics::NormalizedWord(word.text));
			// WHY: every line begins with a capital letter, only inside of it a capital means a name.
			if (k > 0 && !trimmed.isEmpty() && trimmed.front().isUpper()
				&& trimmed != trimmed.toUpper() && titleNames.contains(normalized[k])) {
				special[k] = Words::Effect::Name;
			} else if (word.keyword) {
				special[k] = (_theme == Theme::Health) ? Words::Effect::Blood : Words::Effect::Underline;
			}
		}
		line.look = Words::ChooseLineEffect(normalized, special);
		// The same sign over two lines in a row says nothing new.
		line.sign = _lines.empty() || !_lines.back().sign || (_lines.back().look.effect != line.look.effect);
		line.top = top;
		line.height = y + _rowHeight;
		const auto index = int(_lines.size());
		if (_translation.ok && index < int(_translation.lines.size())) {
			auto translated = _translation.lines[index].trimmed();
			if (!translated.isEmpty() && translated != source.text.trimmed()) {
				auto stems = QStringList();
				for (const auto &key : _translation.keys) {
					const auto normalized = Lyrics::NormalizedWord(key.section(QChar(u' '), 0, 0));
					if (normalized.size() >= 3) {
						stems.push_back(normalized.left(std::max(3, std::min(5, int(normalized.size()) - 1))));
					}
				}
				auto html = QString();
				auto last = 0;
				static const auto token = QRegularExpression(uR"(\w+)"_q, QRegularExpression::UseUnicodePropertiesOption);
				auto it = token.globalMatch(translated);
				while (it.hasNext()) {
					const auto match = it.next();
					const auto normalized = Lyrics::NormalizedWord(match.captured());
					auto bold = false;
					for (const auto &stem : stems) {
						if (normalized.startsWith(stem)) {
							bold = true;
							break;
						}
					}
					html += translated.mid(last, match.capturedStart() - last).toHtmlEscaped();
					html += bold
						? (u"<b>"_q + match.captured().toHtmlEscaped() + u"</b>"_q)
						: match.captured().toHtmlEscaped();
					last = match.capturedEnd();
				}
				html += translated.mid(last).toHtmlEscaped();
				line.translationHtml = html;
				auto document = QTextDocument();
				document.setDefaultFont(_translationFont);
				document.setDocumentMargin(0.);
				document.setTextWidth(maxWidth - 18. * _geometry.unit);
				document.setHtml(html);
				line.translationTop = line.height + _rowHeight * 0.08;
				line.translationTextTop = line.translationTop + _translationChip + _rowHeight * 0.08;
				line.height = line.translationTextTop + document.size().height();
			}
		}
		top += line.height + gap;
		_lines.push_back(std::move(line));
	}
	_contentHeight = std::max(0., top - gap);
	_emphasis.assign(_lines.size(), 0.);

	_glassCache.clear();
	_cardArt = QPixmap();
	_cardFrame = QImage();
	const auto ratio = style::DevicePixelRatio();
	requestBackdrop(_backgroundCache.isNull()
		|| _backgroundCache.size() != size() * ratio);
}

void LyricsWindow::scheduleHiddenLayout() {
	if (_shown || !_everShown || _hiddenLayoutScheduled) {
		return;
	}
	_hiddenLayoutScheduled = true;
	const auto weak = QPointer<LyricsWindow>(this);
	QTimer::singleShot(400, this, [=] {
		const auto strong = weak.data();
		if (!strong) {
			return;
		}
		strong->_hiddenLayoutScheduled = false;
		if (!strong->_shown && strong->_layoutSize != strong->size()) {
			strong->relayout();
		}
	});
}

void LyricsWindow::setLyricsOffset(std::int64_t offset, bool announce) {
	_lyricsOffset = std::clamp<std::int64_t>(offset, -30000, 30000);
	const auto key = OffsetKey(_artist, _title);
	if (_lyricsOffset) {
		Offsets().insert(key, double(_lyricsOffset));
	} else {
		Offsets().remove(key);
	}
	SaveOffsets();
	LOG(("Karaoke sync: manual offset %1 ms for %2").arg(QString::number(_lyricsOffset), key));
	if (announce) {
		const auto value = (_lyricsOffset > 0 ? u"+"_q : (_lyricsOffset < 0 ? QString::fromUtf8("−") : QString()))
			+ QString::number(std::abs(_lyricsOffset) / 1000., 'f', 1) + QString::fromUtf8(" с");
		showToast(
			ToastKind::Music,
			Tr("СИНХРОНИЗАЦИЯ", "SYNC"),
			_lyricsOffset ? (Tr("Текст сдвинут на ", "Lyrics moved by ") + value) : Tr("Сдвиг текста сброшен", "Lyrics offset is reset"),
			QString::fromUtf8("← → — сдвиг, Ctrl+клик по строке — «звучит сейчас», 0 — сброс"));
	}
	update();
}

std::uint64_t LyricsWindow::backdropKey() const {
	auto result = std::uint64_t(_blurred.isNull() ? 0 : _blurred.cacheKey());
	result = result * 31 + std::uint64_t(_customBlurred.isNull() ? 0 : _customBlurred.cacheKey());
	result = result * 31 + std::uint64_t(width());
	result = result * 31 + std::uint64_t(height());
	result = result * 31 + std::uint64_t(style::DevicePixelRatio());
	result = result * 31 + (_purplePalette ? 1 : 0) + (_bluePalette ? 2 : 0);
	result = result * 31 + (_theme == Theme::Health ? 1 : 0);
	result = result * 31 + (_tone.isValid() ? _tone.rgb() : 0u);
	result = result * 31 + (_toneSecond.isValid() ? _toneSecond.rgb() : 0u);
	const auto &style = KStyle();
	result = result * 31 + std::uint64_t(style.dim * 1000000 + style.saturation * 1000 + style.glassBlur);
	result = result * 31 + (OnPaper() ? 1 : 0);
	return result ? result : 1;
}

void LyricsWindow::requestBackdrop(bool sync) {
	if (width() <= 0 || height() <= 0) {
		return;
	}
	const auto key = backdropKey();
	if (key == _backdropKey || (!sync && key == _backdropPending)) {
		return;
	}
	const auto size = this->size();
	const auto ratio = style::DevicePixelRatio();
	const auto purple = _purplePalette;
	const auto blue = _bluePalette;
	const auto tone = CoverTone{ .main = _tone, .second = _toneSecond, .mono = _toneMono };
	const auto bleeding = (_theme == Theme::Health);
	const auto dim = KStyle().dim;
	const auto saturation = KStyle().saturation;
	const auto glassBlur = KStyle().glassBlur;
	const auto paper = OnPaper();
	auto blurred = !_customBlurred.isNull()
		? _customBlurred
		: _blurred.isNull()
		? QImage()
		: _blurred.toImage();
	if (sync) {
		_backdropPending = 0;
		auto result = BuildBackdrop(size, ratio, purple, blue, blurred, tone, bleeding, dim, saturation, glassBlur, paper);
		applyBackdrop(
			key,
			std::move(result.background),
			std::move(result.frost),
			std::move(result.glow),
			std::move(result.light));
		return;
	}
	_backdropPending = key;
	const auto weak = QPointer<LyricsWindow>(this);
	crl::async([=, blurred = std::move(blurred)] {
		auto result = BuildBackdrop(size, ratio, purple, blue, blurred, tone, bleeding, dim, saturation, glassBlur, paper);
		crl::on_main([=, result = std::move(result)]() mutable {
			const auto strong = weak.data();
			if (!strong || strong->_backdropPending != key) {
				return;
			}
			strong->_backdropPending = 0;
			strong->applyBackdrop(
				key,
				std::move(result.background),
				std::move(result.frost),
				std::move(result.glow),
				std::move(result.light));
		});
	});
}

void LyricsWindow::applyBackdrop(
		std::uint64_t key,
		QImage background,
		QImage frost,
		QImage glow,
		QImage light) {
	const auto rebuild = RebuildTimer(_stats.rebuild, _stats.rebuilds);
	_backgroundCache = Ui::PixmapFromImage(std::move(background));
	_lightCache = Ui::PixmapFromImage(std::move(light));
	_frostImage = frost.convertToFormat(QImage::Format_RGB32);
	_glowCache = Ui::PixmapFromImage(std::move(glow));
	_archCache = Ui::PixmapFromImage(BuildArches(size(), style::DevicePixelRatio(), _geometry.unit));
	_backComposite = QPixmap();
	refreshLayers();
	_backdropKey = key;
	_glassCache.clear();
	_toastCache = QPixmap();
	_widgetFrameKind = { Widget::None, Widget::None };
	update();
}

void LyricsWindow::ensureCache(int index, bool sung) {
	auto &line = _lines[index];
	auto &sharp = sung ? line.sungSharp : line.sharp;
	auto &blurred = sung ? line.sungBlurred : line.blurred;
	if (!sharp.isNull()) {
		return;
	}
	const auto rebuild = RebuildTimer(_stats.rebuild, _stats.rebuilds);
	const auto ratio = style::DevicePixelRatio();
	const auto radius = std::max(3, int(_rowHeight * 0.14));
	const auto pad = radius * 3;
	const auto size = QSize(
		int(std::ceil(_geometry.lyrics.width())) + 2 * pad,
		int(std::ceil(line.height)) + 2 * pad);
	auto image = QImage(size * ratio, QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	image.fill(Qt::transparent);
	{
		auto q = QPainter(&image);
		auto hq = PainterHighQualityEnabler(q);
		q.setFont(_font);
		for (auto i = 0; i != int(line.words.size()); ++i) {
			const auto baseline = QPointF(pad + line.boxes[i].x(), pad + line.boxes[i].y() + _ascent);
			if (line.look.has(i) && WordLooks() > 0.) {
				_wordPainter.paintStill(q, karaokeWord(line, i, baseline), sung);
				continue;
			}
			q.setPen(LyricsColor());
			q.drawText(baseline, line.words[i].text.trimmed());
		}
		if (!line.translationHtml.isEmpty()) {
			renderTranslation(q, line, QPointF(pad, pad + line.translationTextTop), SceneInk(170));
		}
	}
	if (!line.translationHtml.isEmpty() && line.translation.isNull()) {
		const auto height = int(std::ceil(line.height - line.translationTextTop)) + 4;
		auto bright = QImage(QSize(int(std::ceil(_geometry.lyrics.width())) + 4, height) * ratio, QImage::Format_ARGB32_Premultiplied);
		bright.setDevicePixelRatio(ratio);
		bright.fill(Qt::transparent);
		{
			auto q = QPainter(&bright);
			auto hq = PainterHighQualityEnabler(q);
			renderTranslation(q, line, QPointF(), SceneInk(235));
		}
		line.translation = Ui::PixmapFromImage(std::move(bright));
	}
	sharp = Ui::PixmapFromImage(QImage(image));
	constexpr auto kDownscale = 6;
	auto small = image.scaled(
		std::max(1, image.width() / kDownscale),
		std::max(1, image.height() / kDownscale),
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation);
	small.setDevicePixelRatio(1.);
	small = SafeBlur(std::move(small), 2);
	auto soft = small.scaled(image.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	soft.setDevicePixelRatio(ratio);
	blurred = Ui::PixmapFromImage(std::move(soft));
}

bool LyricsWindow::colored(const LineLayout &line) const {
	return (line.look.effect != Words::Effect::None) && WordLooks() > 0.;
}

void LyricsWindow::showToast(ToastKind kind, QString label, QString title, QString text) {
	_toast = Toast{
		.kind = kind,
		.label = std::move(label),
		.title = std::move(title),
		.text = std::move(text),
		.shownAt = crl::now(),
	};
}

void LyricsWindow::tickHeart(double dt, std::int64_t position) {
	const auto analysed = _analysis && _analysis->ok;
	const auto now = crl::now();
	const auto seconds = now / 1000.;

	auto trigger = false;
	auto amplitude = 0.;
	if (_playing && analysed) {
		const auto value = _analysis->pulseAt(position);
		_pulseAverage += (value - _pulseAverage) * (1. - std::exp(-dt / 0.6));
		const auto threshold = std::max(0.3, _pulseAverage * 1.18 + 0.06);
		const auto rising = (value > threshold) && (_lastPulse <= threshold || value > _lastPulse + 0.12);
		if (rising && now - _lastKickAt > 200) {
			_lastKickAt = now;
			_kicks.push_back(now);
			trigger = true;
			amplitude = std::clamp(0.3 + 0.85 * value, 0.3, 1.15);
		}
		_lastPulse = value;
		if (!trigger && now - _lastKickAt > 1300) {
			_lastKickAt = now;
			trigger = true;
			amplitude = 0.3 + 0.1 * Hash01(std::uint32_t(now), 3, 3);
		}
	} else {
		const auto period = crl::time(60000. / std::max(40., _heart));
		if (!_syntheticBeatAt || now - _syntheticBeatAt >= period) {
			_syntheticBeatAt = now;
			trigger = true;
			amplitude = (_playing ? 0.6 : 0.42) + 0.3 * Hash01(std::uint32_t(now), 5, 5);
		}
	}
	while (!_kicks.empty() && now - _kicks.front() > 5000) {
		_kicks.pop_front();
	}

	const auto energy = analysed
		? _analysis->energyAt(position)
		: (0.35 + 0.08 * std::sin(seconds * 0.7));
	auto target = 64. + 50. * energy + (inChorus(position) ? 14. : 0.) + 30. * _redBoost;
	if (_playing && analysed && _kicks.size() >= 3) {
		const auto span = std::max<crl::time>(800, _kicks.back() - _kicks.front());
		auto rate = (_kicks.size() - 1) * 60000. / span;
		while (rate > 175.) {
			rate /= 2.;
		}
		target = 0.6 * std::clamp(rate, 55., 175.) + 0.4 * target;
	}
	if (!_playing) {
		target = 66. + 3. * std::sin(seconds * 0.4);
	}
	if (trigger) {
		target += 4. * amplitude;
	}
	_heart += (target - _heart) * (1. - std::exp(-dt / 0.55));
	_heart = std::clamp(_heart, 52., 178.);

	const auto shown = int(std::round(_heart));
	if (_heartHistory.empty() || now - _heartHistory.back().first >= 100) {
		_heartHistory.emplace_back(now, shown);
	}
	while (!_heartHistory.empty() && now - _heartHistory.front().first > 30000) {
		_heartHistory.pop_front();
	}
	_heartMin = shown;
	_heartMax = shown;
	for (const auto &[at, value] : _heartHistory) {
		_heartMin = std::min(_heartMin, value);
		if (now - at <= 6000) {
			_heartMax = std::max(_heartMax, value);
		}
	}

	if (trigger) {
		const auto pattern = HeartbeatPattern();
		const auto jitter = Hash01(std::uint32_t(now), 7, 1);
		for (auto i = 0; i != int(pattern.size()); ++i) {
			const auto wave = (i >= 11) ? (0.7 + 0.6 * jitter) : 1.;
			_ecgPattern[i] = pattern[i] * float(amplitude * wave);
		}
		_ecgPatternAt = 0;
	}
	_baselinePhase += dt;
	_ecgClock += dt;
	while (_ecgClock >= 1. / kEcgRate) {
		_ecgClock -= 1. / kEcgRate;
		const auto wander = 0.035 * std::sin(_baselinePhase * 1.7) + 0.02 * std::sin(_baselinePhase * 4.3);
		auto value = float(wander + (Hash01(std::uint32_t(_ecgHead), std::uint32_t(seconds * 10), 3) - 0.5) * 0.045);
		if (_ecgPatternAt >= 0) {
			value += _ecgPattern[_ecgPatternAt];
			if (++_ecgPatternAt >= int(_ecgPattern.size())) {
				_ecgPatternAt = -1;
			}
		}
		_ecg[_ecgHead] = value;
		_ecgHead = (_ecgHead + 1) % kEcgSamples;
	}
}

void LyricsWindow::tickParticles(double dt, std::int64_t position) {
	const auto rain = _snowy ? 0.12 : (_theme == Theme::Rain) ? 1. : _moodRain;
	// Embers of a fire track rise; everything else falls.
	const auto rising = (_theme == Theme::Fire) && (rain < 0.3);
	const auto boost = (1. + 1.6 * pulse(position)) * (1. + 8. * rain) * (rising ? -2.5 : 1.);
	const auto seconds = crl::now() / 1000.;
	for (auto &particle : _particles) {
		particle.y += particle.speed * dt * boost;
		particle.x += std::sin(seconds * 0.35 + particle.phase) * 0.0006;
		if (particle.y > 1.05 || particle.y < -0.06) {
			particle.y = rising ? 1.05 : -0.05;
			particle.x = Hash01(std::uint32_t(seconds * 1000), std::uint32_t(particle.phase * 100), 9);
		}
		if (particle.x < -0.05) {
			particle.x += 1.1;
		} else if (particle.x > 1.05) {
			particle.x -= 1.1;
		}
	}
}

void LyricsWindow::tick(crl::time now) {
	auto tickTimer = QElapsedTimer();
	tickTimer.start();
	const auto tickGuard = gsl::finally([&] {
		const auto spent = tickTimer.nsecsElapsed() / 1e6;
		_stats.tick += spent;
		_stats.maxTick = std::max(_stats.maxTick, spent);
		++_stats.ticks;
	});
	if (_lastTick) {
		// Ticks come every 8 ms while the main thread is free, so a long gap is a stall of the whole app.
		_stats.maxTickGap = std::max(_stats.maxTickGap, now - _lastTick);
	}
	const auto dt = _lastTick ? std::clamp((now - _lastTick) / 1000., 0., 0.05) : 0.016;
	_lastTick = now;
	if (_gpuActive && _gpu->failed()) {
		syncGpu();
	}
	if (_layoutSize != size()) {
		relayout();
	}
	const auto current = position();
	const auto moodLine = activeIndex(current + _lyricsOffset);
	const auto mood = (moodLine >= 0 && moodLine < int(_lineMoods.size())) ? _lineMoods[moodLine] : 0;
	auto energy = 0.;
	if (_analysis && _analysis->ok) {
		// Two seconds of audio, then a slow envelope: no frame-to-frame flashing.
		for (auto delta = -1000; delta <= 1000; delta += 100) energy += _analysis->energyAt(std::max<std::int64_t>(0, current + delta));
		energy /= 21.;
	}
	const auto moodBlend = _playing ? (1. - std::exp(-dt / 1.8)) : 0.;
	_moodEnergy += (energy - _moodEnergy) * moodBlend;
	const auto rain = (!_snowy && ((mood & 1) || _theme == Theme::Rain)) ? 1. - 0.65 * energy : 0.;
	const auto dark = (mood & 2) ? 1. : 0.;
	_moodRain += (rain - _moodRain) * moodBlend;
	_moodDark += (dark - _moodDark) * moodBlend;
	_active = activeIndex(current + _lyricsOffset + kScrollLeadMs);
	auto interludeNext = -1;
	const auto interlude = interludeAt(current + _lyricsOffset, &_interludeProgress, &interludeNext)
		&& interludeNext < int(_lines.size());
	if (interlude) {
		_interludeNext = interludeNext;
	}
	_interlude += ((interlude ? 1. : 0.) - _interlude) * (1. - std::exp(-dt / 0.18));
	if (!_lines.empty()) {
		const auto from = std::max(0, _active - 3);
		const auto till = std::min(int(_lines.size()), std::max(_active, 0) + 9);
		for (auto i = from; i < till; ++i) {
			if (_lines[i].sharp.isNull()) {
				ensureCache(i, false);
				break;
			} else if (i == _active && _lines[i].sungSharp.isNull() && colored(_lines[i])) {
				ensureCache(i, true);
				break;
			}
		}
	}
	if (_data.synced) {
		// The colours of a line are kept only while it can be seen next to the sung one.
		for (auto i = 0; i != int(_lines.size()); ++i) {
			if ((i > _active || i < _active - 6) && !_lines[i].sungSharp.isNull()) {
				_lines[i].sungSharp = _lines[i].sungBlurred = QPixmap();
			}
		}
	}
	if (now > _manualUntil) {
		_manualOffset *= std::exp(-dt / 0.25);
	}
	auto target = 0.;
	if (interlude) {
		target = lineTop(_interludeNext) - _rowHeight * 0.9;
	} else if (_active >= 0 && _active < int(_lines.size())) {
		target = lineTop(_active);
	} else if (!_data.synced && _duration > 0 && !_lines.empty()) {
		const auto progress = std::clamp(double(current) / _duration, 0., 1.);
		target = progress * std::max(0., _contentHeight - _lines.back().height);
	}
	target = std::clamp(target + _manualOffset, -_rowHeight * 2., std::max(0., _contentHeight));
	_velocity += (kSpring * (target - _scroll) - kDamping * _velocity) * dt;
	_scroll += _velocity * dt;
	const auto blend = 1. - std::exp(-dt / kEmphasisTime);
	for (auto i = 0; i != int(_emphasis.size()); ++i) {
		_emphasis[i] += (((i == _active && !interlude) ? 1. : 0.) - _emphasis[i]) * blend;
	}

	auto keyword = false;
	if (_active >= 0
		&& _active < int(_lines.size())
		&& WhiteSettings::getInstance().musicLyricsKeyword()) {
		for (const auto &word : _lines[_active].words) {
			if (word.keyword && current + _lyricsOffset >= word.startMs && current + _lyricsOffset < word.endMs + 600) {
				keyword = true;
				break;
			}
		}
	}
	const auto boostTime = keyword ? 0.12 : 0.9;
	_redBoost += ((keyword ? 1. : 0.) - _redBoost) * (1. - std::exp(-dt / boostTime));

	if (_demo && !_toast.shownAt && ElementShown(KStyle(), Element::Toast)) {
		showDemoToast();
	}
	tickHeart(dt, current);
	tickParticles(dt, current);
	if (_playing) {
		_listenedSeconds += dt;
	}
	if (_weatherAt && now - _weatherAt > (_weather.ok ? 15 * 60 * 1000 : 60 * 1000)) {
		requestWeather(false);
	}
	{
		const auto energy = (_analysis && _analysis->ok) ? double(_analysis->energyAt(current)) : 0.3;
		_energySmooth += (energy - _energySmooth) * (1. - std::exp(-dt / 0.5));
	}
	_scene.tick(dt, _energySmooth, _playing);
	if (ElementOn(KStyle(), Element::FactCard)) {
		tickFact(now);
	}
	constexpr auto kEqBars = 28;
	if (int(_eqLevels.size()) != kEqBars) {
		_eqLevels.assign(kEqBars, 0.f);
	}
	const auto analysed = _analysis && _analysis->ok && _analysis->bands > 0;
	for (auto i = 0; i != kEqBars; ++i) {
		auto target = 0.f;
		if (_playing && analysed) {
			const auto position = double(i) * (_analysis->bands - 1) / (kEqBars - 1);
			const auto low = int(position);
			const auto mix = float(position - low);
			const auto a = _analysis->spectrumAt(current, low);
			const auto b = _analysis->spectrumAt(current, std::min(low + 1, _analysis->bands - 1));
			const auto flicker = 0.85f + 0.3f * float(Hash01(std::uint32_t(now / 70), std::uint32_t(i), 13));
			target = std::clamp((a + (b - a) * mix) * flicker, 0.f, 1.f);
		} else if (_playing) {
			target = 0.2f + 0.25f * float(std::abs(std::sin(now / 260. + i * 0.7)));
		} else {
			target = 0.06f;
		}
		auto &level = _eqLevels[i];
		const auto time = (target > level) ? 0.045 : 0.2;
		level += (target - level) * float(1. - std::exp(-dt / time));
	}

	const auto chorus = inChorus(current);
	// WHY: the pulse hovers around the threshold, so leaving the alarm needs a margin.
	const auto alarmed = _wasAlarm ? (_heart >= kAlarmHeart - 8.) : alarm();
	if (alarmed && !_wasAlarm && _playing && now - _alarmToastAt > 60000) {
		_alarmToastAt = now;
		showToast(
			ToastKind::Health,
			Tr("ЗДОРОВЬЕ", "HEALTH"),
			Tr("Тревога: высокий пульс", "Alert: high heart rate"),
			QString::number(int(std::round(_heart)))
				+ Tr(" уд/мин в покое. Вы в порядке?", " bpm at rest. Are you OK?"));
	} else if (!alarmed && _wasAlarm && _playing && _toast.kind == ToastKind::Health) {
		showToast(
			ToastKind::Calm,
			Tr("ЗДОРОВЬЕ", "HEALTH"),
			Tr("Пульс снижается", "Heart rate is going down"),
			QString::number(int(std::round(_heart)))
				+ Tr(" уд/мин. Дышите ровно.", " bpm. Breathe evenly."));
	}
	_wasAlarm = alarmed;
	if (chorus && !_wasChorus && _playing && now - _themeToastAt > 15000) {
		_themeToastAt = now;
		const auto line = chorusLine(current);
		switch (_theme) {
		case Theme::Health:
			break;
		default:
			if (!line.isEmpty()) {
				showToast(ToastKind::Music, Tr("МУЗЫКА", "MUSIC"), Tr("Припев", "Chorus"), line);
			}
			break;
		}
	}
	_wasChorus = chorus;
	updateScene(now, current + _lyricsOffset);
	updateFilm(now, current);
	if (_theme == Theme::Health && _hasPills) {
		const auto taken = pillsTaken(current);
		if (_lastPillsTaken >= 0 && taken == 3 && _lastPillsTaken < 3 && _playing) {
			showToast(
				ToastKind::Pills,
				Tr("ЛЕКАРСТВА", "MEDICATIONS"),
				Tr("Приём завершён", "All doses taken"),
				Tr("Препараты приняты. Улучшений нет.", "The pills are taken. No improvement."));
		}
		_lastPillsTaken = taken;
	}

	const auto next = nextChorusStart(current);
	const auto mode = alarmed
		? PillMode::Alert
		: (_playing && next >= 0 && next - current <= kTimerLeadMs && !chorus)
		? PillMode::Timer
		: PillMode::Track;
	_pillMode = mode;
	const auto pillTarget = ((mode == PillMode::Track) ? 324. : 420.) * elementUnit(Element::Island);
	_pillWidth = _pillWidth
		? (_pillWidth + (pillTarget - _pillWidth) * (1. - std::exp(-dt / 0.12)))
		: pillTarget;
	// A slightly underdamped spring gives the island its soft overshoot.
	const auto pillGoal = _pillHovered ? 1. : 0.;
	_pillVelocity += (260. * (pillGoal - _pillExpand) - 24. * _pillVelocity) * dt;
	_pillExpand += _pillVelocity * dt;
	if (std::abs(_pillExpand - pillGoal) < 0.001 && std::abs(_pillVelocity) < 0.01) {
		_pillExpand = pillGoal;
		_pillVelocity = 0.;
	}
	if (now >= _nextFrameAt) {
		requestFrame();
	}
}

void LyricsWindow::paintEvent(QPaintEvent *e) {
	// With the video card on, its own widget covers the window.
	if (!_gpuActive) {
		auto p = QPainter(this);
		paintFrame(p, e->rect());
	}
}

void LyricsWindow::paintFrame(QPainter &p, QRect clip) {
	_stats.pixels += double(clip.width()) * clip.height();
	const auto started = crl::now();
	auto frameTimer = QElapsedTimer();
	frameTimer.start();
	const auto cpuStarted = White::Ui::ThreadCpuMs();
	const auto rebuildsBefore = _stats.rebuilds;
	const auto guard = gsl::finally([&] {
		++_textFrame;
		if (_textSprites.size() > 1500) {
			for (auto i = _textSprites.begin(); i != _textSprites.end();) {
				if (i->used < _textFrame - 240) {
					i = _textSprites.erase(i);
				} else {
					++i;
				}
			}
		}
		const auto spent = frameTimer.nsecsElapsed() / 1e6;
		_paintCpu += std::max(0., White::Ui::ThreadCpuMs() - cpuStarted);
		_paintTime += crl::time(std::lround(spent));
		++_paintFrames;
		// WHY: a frame that rebuilt caches (track change) is a hitch, not a slow machine, so it does not count.
		if (_stats.rebuilds == rebuildsBefore) {
			const auto sample = std::min(spent, 40.);
			_avgPaint = _avgPaint ? (_avgPaint * 0.9 + sample * 0.1) : std::min(sample, 10.);
		}
		if (!_lowQuality && _avgPaint > 20.) {
			_lowQuality = true;
			_lowQualityAt = started;
		} else if (_lowQuality && !_minimalQuality && _avgPaint > 30. && started - _lowQualityAt > 3000) {
			_minimalQuality = true;
		} else if (_lowQuality && _avgPaint < 12. && started - _lowQualityAt > _lowQualityHold) {
			// WHY: a machine that falls back again stays low twice as long, so the look does not flicker.
			_lowQuality = false;
			_minimalQuality = false;
			_lowQualityHold = std::min(_lowQualityHold * 2, crl::time(300000));
		}
		// WHY: a fifth of the time stays free for the rest of the app; 25 fps while another window is active.
		const auto refresh = screen() ? screen()->refreshRate() : 60.;
		const auto front = std::clamp(crl::time(std::lround(1000. / std::max(refresh, 1.))), crl::time(6), crl::time(16));
		const auto floor = !isActiveWindow() ? crl::time(38) : front;
		// WHY: a partial repaint from outside is no frame, and moving the next whole one away for it tears the picture.
		if (clip.contains(rect())) {
			_nextFrameAt = started + std::max(floor, crl::time(std::lround(spent * 1.25)));
			// WHY: animation ticks restart their 8 ms grid after every paint, so waiting for one cost each frame up to 8 ms.
			_frameTimer.callOnce(std::max(crl::time(1), _nextFrameAt - crl::now()));
		}
		if (_stats.lastPaintAt) {
			const auto gap = started - _stats.lastPaintAt;
			_stats.maxGap = std::max(_stats.maxGap, gap);
			_stats.gaps.push_back(float(gap));
			// Two missed 60 Hz frames; the 25 fps mode behind another window is slow on purpose.
			if (gap > 34 && floor < 34) {
				++_stats.slowGaps;
			}
		}
		_stats.lastPaintAt = started;
		_stats.maxPaint = std::max(_stats.maxPaint, spent);
		_stats.paints.push_back(float(spent));
		if (clip.contains(rect()) && !_film.frame.isNull()) {
			++_film.held;
		}
		if (_lowQuality) {
			++_stats.lowFrames;
		}
		// WHY: the frame reaches the screen after paintEvent returns, a queued call lands right behind that.
		InvokeQueued(this, [=] {
			const auto after = std::max(0., frameTimer.nsecsElapsed() / 1e6 - spent);
			_stats.flush += after;
			_stats.maxFlush = std::max(_stats.maxFlush, after);
			++_stats.flushes;
		});
		if (started - _statsAt >= 3000) {
			if (_statsAt && !_demo) {
				const auto frames = std::max(1, _paintFrames);
				LOG(("Karaoke: %1 fps, %2 ms per frame, %3x%4 x%5%6, back %7 cards %8 widgets %9").arg(
					QString::number(_paintFrames * 1000. / (started - _statsAt), 'f', 1),
					QString::number(double(_paintTime) / frames, 'f', 1),
					QString::number(width()),
					QString::number(height()),
					QString::number(style::DevicePixelRatio()),
					_minimalQuality ? u" minimal"_q : _lowQuality ? u" low"_q : QString(),
					QString::number(_sectionTime[0] / frames, 'f', 1),
					QString::number(_sectionTime[1] / frames, 'f', 1),
					QString::number(_sectionTime[2] / frames, 'f', 1))
					+ u" lyrics "_q + QString::number(_sectionTime[3] / frames, 'f', 1)
					+ u" top "_q + QString::number(_sectionTime[4] / frames, 'f', 1)
					+ u", thread cpu "_q + QString::number(_paintCpu / frames, 'f', 1) + u" ms"_q
					+ u", paint max "_q + QString::number(_stats.maxPaint, 'f', 1)
					+ u" p99 "_q + QString::number(Percentile(_stats.paints, 0.99), 'f', 1)
					+ u" ms, gap p50 "_q + QString::number(Percentile(_stats.gaps, 0.5), 'f', 0)
					+ u" p99 "_q + QString::number(Percentile(_stats.gaps, 0.99), 'f', 0)
					+ u" max "_q + QString::number(_stats.maxGap)
					+ u" ms, gaps over 34 ms "_q + QString::number(_stats.slowGaps)
					+ u", tick avg "_q + QString::number(_stats.tick / std::max(1, _stats.ticks), 'f', 2)
					+ u" max "_q + QString::number(_stats.maxTick, 'f', 1)
					+ u" ms, tick gap max "_q + QString::number(_stats.maxTickGap)
					+ u" ms, after paint avg "_q + QString::number(_stats.flush / std::max(1, _stats.flushes), 'f', 1)
					+ u" max "_q + QString::number(_stats.maxFlush, 'f', 1)
					+ u" ms, rebuilds "_q + QString::number(_stats.rebuilds)
					+ u" in "_q + QString::number(_stats.rebuild, 'f', 1)
					+ u" ms, low frames "_q + QString::number(_stats.lowFrames)
					+ u", layers light "_q + QString::number(_stats.lightFrames)
					+ u" tint "_q + QString::number(_stats.tintFrames)
					+ u" glow "_q + QString::number(_stats.glowFrames)
					+ (isWindow() ? u", own window"_q : u", embedded"_q)
					+ (Ui::GL::WindowUsesRhi(this) ? u" rhi"_q : u" raster"_q)
					+ (_gpuActive ? u", render video card"_q : u", render processor"_q)
					+ u", painted "_q + QString::number(
						_stats.pixels * style::DevicePixelRatio() * style::DevicePixelRatio() / frames / 1e6,
						'f',
						2)
					+ u" Mpx per frame, film "_q + QString::number(_stats.filmFrames)
					+ u" in "_q + QString::number(_stats.filmTime, 'f', 1)
					+ u" ms, shown "_q + QString::number(_stats.filmShown)
					+ u" step "_q + QString::number(_stats.filmStep / std::max(_stats.filmShown, 1), 'f', 1)
					+ u" max "_q + QString::number(_stats.filmStepMax, 'f', 0)
					+ u" late "_q + QString::number(_stats.filmLate / std::max(_stats.filmShown, 1), 'f', 1)
					+ u" max "_q + QString::number(_stats.filmLateMax, 'f', 0)
					+ u" ms, held "_q + QString::number(_stats.holds[0])
					+ u"/"_q + QString::number(_stats.holds[1])
					+ u"/"_q + QString::number(_stats.holds[2])
					+ u"/"_q + QString::number(_stats.holds[3])
					+ u"/"_q + QString::number(_stats.holds[4])
					+ u", text sprites "_q + QString::number(_stats.sprites)
					+ u" in "_q + QString::number(_stats.spriteTime, 'f', 1) + u" ms"_q);
				_stats = FrameStats{ .lastPaintAt = started };
			}
			// WHY: the demo logs nothing and keeps its stats, but the frame times must not pile up.
			_stats.paints.clear();
			_stats.gaps.clear();
			_statsAt = started;
			_paintTime = 0;
			_paintFrames = 0;
			_sectionTime = {};
			_paintCpu = 0.;
		}
	});
	const auto shown = _showAnimation.value(_shown ? 1. : 0.);
	if (shown >= 1. || _canvas) {
		paintContent(p);
		return;
	}
	if (_transitionSharp.isNull()) {
		prepareTransition();
	}
	const auto alone = isWindow();
	if (alone) {
		p.fillRect(rect(), QColor(8, 8, 12));
	} else {
		p.fillRect(rect(), QColor(0, 0, 0, int(170 * shown)));
	}
	// The scene grows out of a soft blur: scale, blur and opacity settle together.
	const auto zoom = (_shown ? 0.92 : 0.96) + (_shown ? 0.08 : 0.04) * shown;
	const auto center = QPointF(width() / 2., height() / 2.);
	p.translate(center);
	p.scale(zoom, zoom);
	p.translate(-center);
	const auto fade = alone ? 1. : shown;
	p.setOpacity(std::min(1., fade * 1.8) * (1. - 0.6 * shown * shown));
	p.drawPixmap(0, 0, _transitionBlur);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.setOpacity(alone ? std::min(1., shown * 1.4) : (shown * shown));
	p.drawPixmap(0, 0, _transitionSharp);
}

void LyricsWindow::paintContent(QPainter &p) {
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	if (_layoutSize != size()) {
		relayout();
	}
	const auto current = position();
	auto timer = QElapsedTimer();
	timer.start();
	auto mark = qint64(0);
	const auto section = [&](int index) {
		const auto now = timer.nsecsElapsed();
		_sectionTime[index] += (now - mark) / 1e6;
		mark = now;
	};
	const auto &style = KStyle();
	_layersLeft = 1;
	paintBackground(p, current);
	if (style.particles) {
		paintParticles(p, false);
	}
	paintSceneEffects(p, current, false);
	if (_canvas) {
		_canvas->snapshot();
	}
	section(0);
	p.save();
	const auto &g = _geometry;
	const auto around = [&](const QRectF &rect, double margin) {
		const auto skip = margin * g.base;
		return rect.marginsAdded(QMarginsF(skip, skip, skip, skip));
	};
	const auto scene = [&](Element element, const QRectF &rect, double margin, auto &&paint, crl::time interval = 33) {
		if (!rect.isEmpty()) {
			paintElement(p, element, around(rect, margin), paint, interval);
		}
	};
	const auto toned = [&](Element element) {
		const auto &color = ElementLook(style, element).color;
		return color.isValid() ? color : QColor(255, 255, 255);
	};
	scene(Element::Heartline, g.heartline, 120., [&](QPainter &p) {
		PaintKaraokeHeartline(
			p,
			g.heartline,
			_ecg,
			_ecgHead,
			_ecgClock * kEcgRate,
			toned(Element::Heartline),
			std::max(2.6 * g.unit, 0.6),
			true);
	});
	scene(Element::Flower, g.flower, 320., [&](QPainter &p) {
		if (ElementLook(style, Element::Flower).kind == ::Whitegram::Music::kKaraokeGirlKind) {
			paintGirl(p, current);
			return;
		}
		_scene.paintFlower(
			p,
			g.flower,
			flowerNow(current),
			ElementLook(style, Element::Flower).color,
			g.unit,
			pulse(current));
	});
	if (!g.nowCard.isEmpty()) {
		paintElement(p, Element::NowCard, around(g.nowCard, 2.), [&](QPainter &p) {
			paintNowCard(p, current);
		}, 24);
	}
	if (!g.playerCard.isEmpty()) {
		paintElement(p, Element::PlayerCard, around(g.playerCard, 2.), [&](QPainter &p) {
			paintPlayerCard(p, current);
		}, (_pressed == Control::None) ? 33 : 1);
	}
	section(1);
	paintElement(p, Element::LeftWidget, around(g.leftCard, 2.), [&](QPainter &p) {
		paintSceneWidget(p, true, g.leftCard, current);
	});
	paintElement(p, Element::RightWidget, around(g.rightCard, 2.), [&](QPainter &p) {
		paintSceneWidget(p, false, g.rightCard, current);
	});
	scene(Element::PulseStrip, g.pulseStrip, 2., [&](QPainter &p) {
		paintPulseStrip(p, current);
	});
	scene(Element::FactCard, g.factCard, 2., [&](QPainter &p) {
		paintFactCard(p, current);
	});
	scene(Element::TrackBar, g.trackBar, 2., [&](QPainter &p) {
		paintTrackBar(p, current);
	});
	section(2);
	paintElement(p, Element::Lyrics, around(g.lyrics, 80.), [&](QPainter &p) {
		if (bigWords()) {
			paintBigWords(p, current + _lyricsOffset);
		} else {
			paintLyrics(p, current + _lyricsOffset);
		}
	});
	section(3);
	p.restore();
	if (style.particles) {
		paintParticles(p, true);
	}
	paintSceneEffects(p, current, true);
	scene(Element::ProgressLine, g.progressLine, 2., [&](QPainter &p) {
		const auto thick = std::min(8. * g.base, g.progressLine.height());
		p.fillRect(
			QRectF(
				g.progressLine.left(),
				g.progressLine.bottom() - thick,
				g.progressLine.width() * trackProgress(current),
				thick),
			toned(Element::ProgressLine));
	}, 0);
	paintElement(p, Element::StatusBar, around(g.statusBar, 24.), [&](QPainter &p) {
		paintStatusBar(p);
	}, 500);
	// The buttons of the window itself come with the mouse, so a look without the status bar can still be closed.
	const auto mouse = _mouseAt && (crl::now() - _mouseAt < kMouseControlsMs);
	if (style.statusBar || mouse) {
		paintIconButton(p, g.close, st::musicIslandIconClose, Control::Close, SceneInk(200));
	}
	paintElement(p, Element::Island, around(pillRect(), 4.), [&](QPainter &p) {
		paintPill(p, current);
	}, (_pillExpand > 0. && _pillExpand != 1.) ? 1 : 33);
	paintElement(p, Element::Weather, around(_weatherChip, 40.), [&](QPainter &p) {
		paintWeatherChip(p);
	});
	if (_canvas && _toast.shownAt) {
		_canvas->snapshot();
	}
	paintElement(p, Element::Toast, around(g.toast, 100.), [&](QPainter &p) {
		paintToast(p);
	});
	section(4);
}

LyricsBackdropState LyricsWindow::backdropState(std::int64_t position) const {
	auto result = LyricsBackdropState();
	if (OnPaper()) {
		// Light and glow are made for a dark scene.
		return result;
	}
	// Every full-screen layer costs milliseconds at 1440p, so each one is skipped while invisible.
	if (_moodEnergy > 0.4 && !_lightCache.isNull() && !_minimalQuality) {
		result.light = std::min(1., (_moodEnergy - 0.4) / 0.6 * Strength(Effect::Light));
	}
	const auto mood = Strength(Effect::MoodTint);
	const auto rainAlpha = (_moodRain > 0.05) ? 55. * _moodRain * mood : 0.;
	const auto darkAlpha = (_moodDark > 0.05) ? 110. * _moodDark * mood : 0.;
	if (rainAlpha + darkAlpha >= 3.) {
		const auto total = rainAlpha + darkAlpha;
		result.tint = QColor(
			int((15 * rainAlpha + 15 * darkAlpha) / total),
			int((35 * rainAlpha + 5 * darkAlpha) / total),
			int((65 * rainAlpha + 25 * darkAlpha) / total),
			int(std::min(160., total)));
	}
	if (_moodDark > 0.05 && !_lowQuality && !_archCache.isNull()) {
		result.arches = std::min(1., _moodDark * Strength(Effect::Arches));
	}
	const auto strength = std::min(1., (std::max(double(pulse(position)) * 0.8, _redBoost * 0.9)
		+ (inChorus(position) ? 0.12 : 0.)
		+ (alarm() ? 0.2 : 0.)) * Strength(Effect::Glow));
	if (!_minimalQuality && strength > (_lowQuality ? 0.3 : 0.05)) {
		result.glow = strength;
	}
	return result;
}

void LyricsWindow::paintBackground(QPainter &p, std::int64_t position) {
	const auto layers = backdropState(position);
	_stats.lightFrames += (layers.light > 0.) ? 1 : 0;
	_stats.tintFrames += (layers.tint.alpha() > 0) ? 1 : 0;
	_stats.glowFrames += (layers.glow > 0.) ? 1 : 0;
	if (_canvas) {
		const auto &back = _film.frame.isNull() ? _backgroundCache : _film.frame;
		const auto layer = [&](const QPixmap &pixmap, double opacity) {
			if (opacity > 0. && !pixmap.isNull()) {
				p.setOpacity(opacity);
				p.drawPixmap(rect(), pixmap);
			}
		};
		layer(back, 1.);
		layer(_lightCache, layers.light);
		p.setOpacity(1.);
		if (layers.tint.alpha() > 0) {
			p.fillRect(rect(), layers.tint);
		}
		layer(_archCache, layers.arches);
		layer(_glowCache, layers.glow);
		p.setOpacity(1.);
		return;
	}
	if (_film.frame.isNull()) {
		p.drawPixmap(0, 0, backComposite(layers));
	} else if (_film.frame.deviceIndependentSize() == QSizeF(size())) {
		p.drawPixmap(0, 0, _film.frame);
	} else {
		p.save();
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		p.drawPixmap(rect(), _film.frame);
		p.restore();
	}
	if (layers.glow > 0.) {
		p.save();
		p.setOpacity(layers.glow);
		p.drawPixmap(0, 0, _glowCache);
		p.restore();
	}
}

const QPixmap &LyricsWindow::backComposite(const LyricsBackdropState &layers) {
	// WHY: light, tint and arches drift over seconds, so one blend per visible step replaces three full-window passes per frame.
	const auto light = std::round(layers.light * 48.) / 48.;
	const auto arches = std::round(layers.arches * 32.) / 32.;
	auto tint = layers.tint;
	if (tint.alpha() > 0) {
		tint.setAlpha(std::min(255, (tint.alpha() + 1) / 3 * 3));
	}
	if ((light <= 0. && arches <= 0. && tint.alpha() <= 0) || _backgroundCache.isNull()) {
		return _backgroundCache;
	}
	const auto key = std::make_tuple(light, arches, tint.rgba());
	const auto steps = LyricsBackdropState{ .light = light, .arches = arches, .tint = tint };
	if (!_backComposite.isNull() && key == _backCompositeKey) {
		return _backComposite;
	}
	const auto now = crl::now();
	if (_backComposite.isNull()) {
		const auto rebuild = RebuildTimer(_stats.rebuild, _stats.rebuilds);
		_backComposite = Ui::PixmapFromImage(BlendBackdrop(
			_backgroundCache.toImage(),
			_lightCache.toImage(),
			_archCache.toImage(),
			steps));
		_backCompositeKey = key;
		_backCompositeAt = now;
	} else if (!_backCompositePending && now - _backCompositeAt >= 100) {
		// shortcut: a fade runs up to about 100 ms behind, invisible at these speeds; drop the limit if a fast fade appears.
		_backCompositePending = true;
		_backCompositeAt = now;
		const auto weak = QPointer<LyricsWindow>(this);
		const auto backdrop = _backdropKey;
		crl::async([=,
				background = _backgroundCache.toImage(),
				lightImage = _lightCache.toImage(),
				archImage = _archCache.toImage()] {
			auto image = BlendBackdrop(background, lightImage, archImage, steps);
			crl::on_main([=, image = std::move(image)]() mutable {
				const auto strong = weak.data();
				if (!strong) {
					return;
				}
				strong->_backCompositePending = false;
				if (strong->_backdropKey != backdrop || strong->_backComposite.isNull()) {
					return;
				}
				strong->_backComposite = Ui::PixmapFromImage(std::move(image));
				strong->_backCompositeKey = key;
			});
		});
	}
	return _backComposite;
}

void LyricsWindow::planFilm() {
	const auto count = std::int64_t(_data.lines.size());
	auto lines = std::vector<KaraokeFilmLine>();
	lines.reserve(count);
	auto last = std::int64_t(0);
	for (auto i = std::int64_t(0); i != count; ++i) {
		const auto &line = _data.lines[i];
		// Lyrics without times are spread evenly, like their scrolling.
		last = std::max(last, _data.synced ? line.ms : (_duration * i / count));
		lines.push_back({ last, line.text });
	}
	_film.cuts = PlanKaraokeFilm(lines, _duration, std::uint32_t(qHash(_artist + '\n' + _title)));
	_film.duration = _duration;
	_film.planned = true;
}

void LyricsWindow::countFilmFrame(std::int64_t at) {
	if (_film.shownAt >= 0 && at > _film.shownAt) {
		const auto late = double(position() + _lyricsOffset - at);
		_stats.filmLate += late;
		_stats.filmLateMax = std::max(_stats.filmLateMax, late);
		const auto step = double(at - _film.shownAt);
		++_stats.holds[std::min(_film.held, 4)];
		_stats.filmStep += step;
		_stats.filmStepMax = std::max(_stats.filmStepMax, step);
		++_stats.filmShown;
	}
	_film.shownAt = at;
	_film.held = 0;
}

void LyricsWindow::dropFilm() {
	++_film.generation;
	_film.shownAt = -1;
	_film.ready.clear();
	_film.smalls.clear();
	_film.spare.clear();
	if (_film.frame.isNull()) {
		return;
	}
	_film.frame = QPixmap();
	_glassCache.clear();
}

void LyricsWindow::updateFilm(crl::time now, std::int64_t position) {
	// A part that stopped drawing its glass no longer frosts what is under it.
	std::erase_if(_glassSpots, [&](const GlassSpot &spot) { return spot.seen < now - 300; });
	const auto strength = Strength(Effect::Film);
	if (strength > 0. && (!_film.planned || _film.duration != _duration)) {
		planFilm();
	}
	if (strength <= 0. || _film.cuts.empty() || _backgroundCache.isNull()) {
		dropFilm();
		return;
	}
	const auto &style = KStyle();
	// The drawn scenes are dark on their own, so the darkening of the background counts by half.
	const auto light = kFilmLight * strength * (1. - std::clamp(style.dim, 0, 80) / 200.);
	const auto tone = _toneMono ? QColor(255, 255, 255) : _tone.isValid() ? _tone : QColor(160, 170, 200);
	// With the video card on, it stretches the small picture and draws the layers itself.
	const auto small = _gpuActive;
	const auto at = position + _lyricsOffset;
	const auto interval = std::int64_t(_lowQuality ? (2 * kFilmIntervalMs) : kFilmIntervalMs);
	const auto look = std::make_tuple(size(), small, light + style.saturation, tone.rgb());
	auto spots = std::size_t(0);
	for (const auto &spot : _glassSpots) {
		const auto &r = spot.glass.rect;
		spots = qHashMulti(spots, r.x(), r.y(), r.width(), r.height(), spot.glass.radius, spot.glass.frost);
	}
	// WHY: while playing, moved glass reaches the next pictures by itself; paused, the moment is painted again.
	const auto repaint = !_playing && (spots != _film.spots) && !_film.pending;
	_film.spots = spots;
	if (look != _film.look || repaint || _film.requested > at + 4 * interval) {
		// The shown picture stays until one with the new look comes.
		_film.look = look;
		++_film.generation;
		_film.ready.clear();
		_film.smalls.clear();
		_film.requested = at - interval;
	}
	// WHY: pictures are painted ahead for exact moments and shown when the track reaches them, so the film moves in even steps.
	auto due = -1;
	for (auto i = 0; i != int(_film.ready.size()); ++i) {
		const auto moment = _film.ready[i].at;
		if (moment <= at + interval / 4 && (due < 0 || moment > _film.ready[due].at)) {
			due = i;
		}
	}
	const auto keep = [&](QImage image) {
		if (!small && !image.isNull() && _film.spare.size() < 4) {
			_film.spare.push_back(std::move(image));
		}
	};
	if (due >= 0) {
		const auto shown = _film.ready[due].at;
		const auto first = _film.frame.isNull();
		auto old = std::exchange(_film.frame, Ui::PixmapFromImage(std::move(_film.ready[due].image)));
		keep(old.toImage());
		old = QPixmap();
		for (auto &frame : _film.ready) {
			if (frame.at <= shown) {
				keep(std::move(frame.image));
			}
		}
		std::erase_if(_film.ready, [&](const FilmFrame &frame) { return frame.at <= shown; });
		countFilmFrame(shown);
		if (first) {
			_glassCache.clear();
		}
	}
	if (_film.frame.isNull() && _film.ready.empty() && !_film.pending) {
		_film.since = now;
	}
	const auto filmLook = KaraokeFilmLook{
		.tint = FilmTint(tone),
		.saturation = float(std::clamp(style.saturation, 0, 160) / 100.),
		.light = float(light),
	};
	const auto layers = small ? LyricsBackdropState() : backdropState(position);
	const auto weak = QPointer<LyricsWindow>(this);
	const auto generation = _film.generation;
	const auto ahead = _playing ? kFilmAhead : 1;
	const auto painted = [&] {
		return int(std::ranges::count(_film.ready, false, &FilmFrame::between));
	};
	while (_film.pending + painted() < ahead) {
		const auto target = std::max(_film.requested + interval, at);
		_film.requested = target;
		const auto appeared = std::clamp(double(now + (target - at) - _film.since) / kFilmAppearMs, 0., 1.);
		// Stretched with the slow layers for the processor and faded in at the start; the blended pictures between come out the same way.
		const auto finish = [=,
				size = size(),
				ratio = style::DevicePixelRatio(),
				background = (appeared < 1. + interval / kFilmAppearMs) ? _backgroundCache.toImage() : QImage(),
				lightImage = (layers.light > 0.) ? _lightCache.toImage() : QImage(),
				archImage = (layers.arches > 0.) ? _archCache.toImage() : QImage()](QImage image, double appeared, QImage canvas) {
			if (!small) {
				const auto reuse = (canvas.size() == size * ratio) && (canvas.format() == QImage::Format_RGB32);
				const auto film = std::exchange(image, reuse ? std::move(canvas) : QImage(size * ratio, QImage::Format_RGB32));
				image.setDevicePixelRatio(ratio);
				auto q = QPainter(&image);
				q.setRenderHint(QPainter::SmoothPixmapTransform);
				q.drawImage(QRect(QPoint(), size), film);
				PaintSlowLayers(q, QRect(QPoint(), size), lightImage, archImage, layers);
			}
			if (appeared < 1. && !background.isNull()) {
				auto q = QPainter(&image);
				q.setOpacity(1. - appeared);
				q.drawImage(QRectF(QPointF(), image.deviceIndependentSize()), background);
			}
			return image;
		};
		auto glass = std::vector<KaraokeFilmGlass>();
		for (const auto &spot : _glassSpots) {
			glass.push_back(spot.glass);
		}
		auto painter = std::make_shared<KaraokeFilm>();
		if (!_film.painters.empty()) {
			painter = std::move(_film.painters.back());
			_film.painters.pop_back();
		}
		++_film.pending;
		auto canvas = QImage();
		if (!_film.spare.empty()) {
			canvas = std::move(_film.spare.back());
			_film.spare.pop_back();
		}
		crl::async([=, size = size(), cuts = _film.cuts, glass = std::move(glass), canvas = std::move(canvas)]() mutable {
			auto timer = QElapsedTimer();
			timer.start();
			auto picture = painter->frame(cuts, target, size, filmLook);
			FrostKaraokeFilm(picture, size, glass);
			auto image = finish(picture, appeared, std::move(canvas));
			const auto spent = timer.nsecsElapsed() / 1e6;
			crl::on_main([=, image = std::move(image)]() mutable {
				const auto strong = weak.data();
				if (!strong) {
					return;
				}
				auto &film = strong->_film;
				--film.pending;
				film.painters.push_back(painter);
				strong->_stats.filmTime += spent;
				++strong->_stats.filmFrames;
				if (film.generation != generation) {
					return;
				}
				film.ready.push_back({ target, std::move(image) });
				// WHY: 30 pictures a second step visibly on a faster screen; one blended between neighbours halves the step for a blend's price.
				for (const auto &other : film.smalls) {
					if (std::abs(other.at - target) != interval) {
						continue;
					}
					const auto middle = std::min(other.at, target) + interval / 2;
					auto canvas = QImage();
					if (!film.spare.empty()) {
						canvas = std::move(film.spare.back());
						film.spare.pop_back();
					}
					crl::async([=, from = (other.at < target) ? other.image : picture, to = (other.at < target) ? picture : other.image, canvas = std::move(canvas)]() mutable {
						auto mixed = from.copy();
						{
							auto q = QPainter(&mixed);
							q.setOpacity(0.5);
							q.drawImage(0, 0, to);
						}
						auto image = finish(std::move(mixed), std::clamp(appeared + (middle - target) / kFilmAppearMs, 0., 1.), std::move(canvas));
						crl::on_main([=, image = std::move(image)]() mutable {
							const auto strong = weak.data();
							if (strong && strong->_film.generation == generation) {
								strong->_film.ready.push_back({ middle, std::move(image), true });
							}
						});
					});
				}
				std::erase_if(film.smalls, [&](const FilmFrame &frame) { return frame.at < target - 2 * interval; });
				film.smalls.push_back({ target, picture });
			});
		});
	}
}

void LyricsWindow::createGpu() {
	if (_gpu) {
		return;
	} else if (KStyle().render == 2 && !_demo) {
		LOG(("Karaoke render: processor, chosen in settings."));
		return;
	}
	// WHY: "Auto" leaves a software adapter to the painter, an explicit "video card" takes any.
	const auto anyAdapter = (KStyle().render == 1);
	_gpu = LyricsBackdrop::Create(this, [=] { return recordFrame(); }, anyAdapter);
	if (!_gpu) {
		LOG(("Karaoke render: processor, no video card path in this build or on this machine."));
		return;
	}
	// It passes the mouse through, so the window keeps handling it as before.
	_gpu->widget()->setAttribute(Qt::WA_TransparentForMouseEvents);
	_gpu->widget()->hide();
}

void LyricsWindow::syncGpu() {
	// WHY: inside another window the show and hide transitions blend the scene with what is behind it, which only the painter can do.
	const auto still = _shown && !_showAnimation.animating();
	const auto active = _gpu
		&& !_gpu->failed()
		&& (KStyle().render != 2)
		&& (still || isWindow());
	if (_gpu) {
		_gpu->widget()->setGeometry(rect());
		_gpu->widget()->setVisible(active);
	}
	if (_gpuActive != active) {
		_gpuActive = active;
		// These keep glass that only one of the two ways draws by itself.
		_toastCache = QPixmap();
		_snapshotsAt = -1;
		refreshLayers();
		LOG(("Karaoke render: %1.").arg(active
			? u"video card"_q
			: !_gpu
			? u"processor"_q
			: _gpu->failed()
			? u"processor after a video card failure"_q
			: (KStyle().render == 2)
			? u"processor, chosen in settings"_q
			: u"processor while the window opens or closes"_q));
		requestFrame();
	}
}

void LyricsWindow::requestFrame() {
	if (_gpuActive) {
		_gpu->widget()->update();
	} else {
		update();
	}
}

KaraokeFrame *LyricsWindow::recordFrame() {
	if (!_recorder) {
		_recorder = std::make_unique<KaraokeCanvas>();
	}
	const auto ratio = style::DevicePixelRatio();
	const auto shown = _showAnimation.value(_shown ? 1. : 0.);
	auto root = QTransform();
	if (shown < 1.) {
		const auto zoom = (_shown ? 0.92 : 0.96) + (_shown ? 0.08 : 0.04) * shown;
		const auto center = QPointF(width(), height()) * ratio / 2.;
		root.translate(center.x(), center.y());
		root.scale(zoom, zoom);
		root.translate(-center.x(), -center.y());
	}
	const auto blur = (4. + 9. * std::max(KStyle().glassBlur, 0)) * _geometry.base * ratio;
	_recorder->start(size(), ratio, blur, root, std::min(1., shown * 1.4));
	_canvas = _recorder.get();
	{
		auto p = QPainter(_recorder.get());
		paintFrame(p, rect());
	}
	_canvas = nullptr;
	return &_recorder->frame();
}

void LyricsWindow::paintParticles(QPainter &p, bool front) {
	if (_lowQuality) {
		return;
	}
	const auto u = _geometry.unit * 1.5;
	const auto paper = OnPaper();
	const auto smear = paper ? beatSmear(position()) : 0.;
	p.setPen(Qt::NoPen);
	const auto count = std::min(int(_particles.size()), int(std::lround(kParticles * Strength(Effect::Particles))));
	for (auto i = 0; i != count; ++i) {
		if ((i % 4 == 0) != front) {
			continue;
		}
		const auto &particle = _particles[i];
		if (paper) {
			// The big faint circles of the dark scene become drops of ink; a beat smears every drop along its fall.
			const auto big = (particle.radius >= 4.);
			const auto r = (big ? particle.radius * 0.45 : particle.radius * 1.4) * u;
			const auto at = QPointF(particle.x * width(), particle.y * height());
			const auto color = QColor(14, 14, 16, int(255 * std::min(1., (big ? 0.85 : 0.35 + particle.alpha)) * (1. - 0.45 * smear)));
			if (smear > 0.04) {
				p.setPen(QPen(color, 2. * r * (1. - 0.3 * smear), Qt::SolidLine, Qt::RoundCap));
				p.drawLine(at, at + QPointF(6. * u, 20. * u) * smear * (0.6 + 0.12 * particle.radius));
				p.setPen(Qt::NoPen);
			} else {
				p.setBrush(color);
				p.drawEllipse(at, r, r);
			}
			continue;
		}
		const auto twinkle = 0.75 + 0.25 * std::sin(crl::now() / 600. + particle.phase);
		const auto alpha = int(255 * particle.alpha * twinkle * (front ? 0.7 : 1.));
		p.setBrush((_theme == Theme::Fire)
			? QColor(255, 170, 90, alpha)
			: (_theme == Theme::Gold)
			? QColor(255, 225, 150, alpha)
			: QColor(255, 255, 255, alpha));
		const auto r = particle.radius * u * ((_snowy && particle.radius < 4.) ? 1.5 : 1.);
		const auto center = QPointF(particle.x * width(), particle.y * height());
		// Behind frosted glass a dot would melt into the blur, so it is not drawn there.
		const auto frosted = [&](const GlassSpot &spot) {
			return spot.glass.frost > 0.5 && spot.glass.rect.contains(center);
		};
		if (!front && !_canvas && std::ranges::any_of(_glassSpots, frosted)) {
			continue;
		}
		if (!_snowy && (_theme == Theme::Rain || _moodRain > 0.3) && particle.radius < 4.) {
			p.setPen(QPen(QColor(200, 215, 255, int(255 * particle.alpha * 0.6)), std::max(1., r * 0.7)));
			p.drawLine(center, center + QPointF(-3. * u, 16. * u * (0.6 + particle.speed * 20.)));
			p.setPen(Qt::NoPen);
		} else {
			p.drawEllipse(center, r, r);
		}
	}
}

bool LyricsWindow::recordGlass(QPainter &p, const KaraokeGlassPlate &plate) {
	if (_layerGlass) {
		_layerGlass->push_back(plate);
	} else if (_canvas) {
		_canvas->glass(p, plate);
	} else {
		return false;
	}
	return true;
}

KaraokeGlassPlate LyricsWindow::glassPlate(const QRectF &rect, double radius, Element element) const {
	const auto &look = KStyle();
	const auto &glass = look.elements[int(element)];
	const auto part = [](int percent) { return std::clamp(percent, 0, 100) / 100.; };
	return {
		.rect = rect,
		.radius = radius,
		.unit = _geometry.unit,
		.dark = 0.8 * (1. - part(glass.transparency)),
		.veil = std::clamp(look.glassTint, 0, 40) / 100.,
		.light = 0.14,
		.frost = part(glass.frost),
		.refraction = look.refraction ? 1. : 0.,
		// The designed rim is at 35 percent.
		.rim = look.rim ? std::min(1., 0.6 * glass.edge / 35.) : 0.,
		.shadow = 0.26,
	};
}

QColor LyricsWindow::beatTint(std::int64_t position) const {
	// Beats light the glass in the track's own colour; red stays with the health scene.
	const auto health = (_theme == Theme::Health);
	const auto beat = Strength(Effect::GlassBeat) * (health
		? std::max(double(pulse(position)) * 0.6, _redBoost)
		: double(pulse(position)) * 0.5);
	if (beat <= 0.03) {
		return QColor(0, 0, 0, 0);
	}
	auto tint = health
		? QColor(210, 22, 40)
		: (_tone.isValid() && !_toneMono) ? Shade(_tone, 0.6, 1.) : QColor(255, 255, 255);
	tint.setAlphaF((health ? 0.215 : 0.135) * std::min(double(kMaxStrength), beat));
	return tint;
}

void LyricsWindow::paintGlass(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	const auto &look = KStyle();
	const auto radius = look.glassRadius * s;
	if (_canvas) {
		auto plate = glassPlate(rect, radius, Element(std::max(_glassElement, 0)));
		plate.tint = beatTint(position);
		recordGlass(p, plate);
		return;
	}
	const auto glass = (_glassElement >= 0) ? look.elements[_glassElement] : ::Whitegram::Music::KaraokeElementLook();
	const auto frost = std::clamp(glass.frost, 0, 100) / 100.;
	// WHY: the film changes many times a second, so it is frosted with each of its pictures and the plate keeps only its own layers.
	const auto film = !_film.frame.isNull();
	if (frost > 0.) {
		const auto spot = GlassSpot{
			.glass = { rect, radius, frost * std::clamp(glass.opacity, 0, 100) / 100. },
			.seen = crl::now(),
		};
		const auto i = std::ranges::find(_glassSpots, rect, [](const GlassSpot &other) { return other.glass.rect; });
		if (i != end(_glassSpots)) {
			*i = spot;
		} else {
			_glassSpots.push_back(spot);
		}
	}
	auto cached = (const QPixmap*)nullptr;
	for (const auto &[area, pixmap] : _glassCache) {
		if (area == rect) {
			cached = &pixmap;
			break;
		}
	}
	if (!cached) {
		const auto rebuild = RebuildTimer(_stats.rebuild, _stats.rebuilds);
		const auto ratio = style::DevicePixelRatio();
		auto image = QImage(rect.size().toSize() * ratio, QImage::Format_ARGB32_Premultiplied);
		image.setDevicePixelRatio(ratio);
		image.fill(Qt::transparent);
		{
			auto q = QPainter(&image);
			auto hq = PainterHighQualityEnabler(q);
			const auto local = QRectF(QPointF(), rect.size());
			auto path = QPainterPath();
			path.addRoundedRect(local, radius, radius);
			q.setClipPath(path);
			// The same plate as on the video card: the backdrop out of focus, bent at the rim.
			if (!film && frost > 0.) {
				q.setOpacity(frost);
				q.drawImage(local, RefractedGlass(_frostImage, size(), rect, radius, s, ratio, look.refraction));
				q.setOpacity(1.);
			}
			// Dark glass that lets the scene through, a light veil, a specular bloom from the top-left and depth at the bottom.
			q.fillRect(local, QColor(8, 8, 10, (100 - std::clamp(glass.transparency, 0, 100)) * 204 / 100));
			q.fillRect(local, QColor(255, 255, 255, std::clamp(look.glassTint, 0, 40) * 255 / 100));
			auto specular = QRadialGradient(
				QPointF(local.width() * 0.18, -local.height() * 0.1),
				std::max(local.width(), local.height()) * 0.8);
			specular.setColorAt(0., QColor(255, 255, 255, 46));
			specular.setColorAt(0.55, QColor(255, 255, 255, 10));
			specular.setColorAt(1., QColor(255, 255, 255, 0));
			q.fillRect(local, specular);
			auto depth = QLinearGradient(local.topLeft(), local.bottomLeft());
			depth.setColorAt(0., QColor(0, 0, 0, 0));
			depth.setColorAt(0.65, QColor(0, 0, 0, 0));
			depth.setColorAt(1., QColor(0, 0, 0, 38));
			q.fillRect(local, depth);
			q.setClipping(false);
			q.setBrush(Qt::NoBrush);
		}
		if (look.rim && glass.edge > 0) {
			auto q = QPainter(&image);
			auto hq = PainterHighQualityEnabler(q);
			const auto local = QRectF(QPointF(), rect.size());
			// The designed rim is at 35 percent.
			const auto white = [&](int alpha) {
				return QColor(255, 255, 255, std::min(255, alpha * glass.edge / 35));
			};
			auto rim = QLinearGradient(local.topLeft(), local.bottomRight());
			rim.setColorAt(0., white(120));
			rim.setColorAt(0.35, white(34));
			rim.setColorAt(0.7, white(14));
			rim.setColorAt(1., white(60));
			q.setPen(QPen(QBrush(rim), 1.5 * s));
			q.drawRoundedRect(local.marginsRemoved(QMarginsF(0.75, 0.75, 0.75, 0.75)), radius, radius);
			auto glow = QLinearGradient(local.topLeft(), local.bottomLeft());
			glow.setColorAt(0., white(34));
			glow.setColorAt(0.25, white(0));
			q.setPen(QPen(QBrush(glow), 3. * s));
			const auto inset = 2.6 * s;
			q.drawRoundedRect(local.marginsRemoved(QMarginsF(inset, inset, inset, inset)), radius - inset, radius - inset);
		}
		_glassCache.emplace_back(rect, Ui::PixmapFromImage(std::move(image)));
		cached = &_glassCache.back().second;
	}
	p.drawPixmap(rect.topLeft().toPoint(), *cached);
	if (const auto tint = beatTint(position); tint.alpha() > 0) {
		p.setPen(Qt::NoPen);
		p.setBrush(tint);
		p.drawRoundedRect(rect, radius, radius);
	}
}

void LyricsWindow::paintGlassCapsule(QPainter &p, const QRectF &rect, double radius, Element element) {
	const auto &look = KStyle();
	const auto &glass = look.elements[int(element)];
	if (_canvas) {
		auto plate = glassPlate(rect, radius, element);
		// The island and the chip sit over the brightest part of the scene, so they stay dark; the slider lightens them by a third.
		plate.dark = 1. - std::clamp(glass.transparency, 0, 100) / 300.;
		plate.veil = 0.;
		plate.light = 0.04;
		recordGlass(p, plate);
		return;
	}
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	// The island and the chip sit over the brightest part of the film, so they stay dark; the slider lightens them by a third.
	p.setBrush(QColor(8, 8, 10, 255 - std::clamp(glass.transparency, 0, 100) * 255 / 300));
	p.drawRoundedRect(rect, radius, radius);
	if (look.rim && glass.edge > 0) {
		auto rim = QLinearGradient(rect.topLeft(), rect.bottomLeft());
		rim.setColorAt(0., QColor(255, 255, 255, std::min(255, 90 * glass.edge / 35)));
		rim.setColorAt(1., QColor(255, 255, 255, std::min(255, 26 * glass.edge / 35)));
		p.setPen(QPen(QBrush(rim), 1.));
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(rect.marginsRemoved(QMarginsF(0.5, 0.5, 0.5, 0.5)), radius, radius);
	}
	p.restore();
}

void LyricsWindow::paintIconButton(
		QPainter &p,
		const QRectF &rect,
		const style::icon &icon,
		Control control,
		QColor color) const {
	if (_hovered == control || _pressed == control) {
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, (_pressed == control) ? 40 : 24));
		p.drawEllipse(rect);
	}
	icon.paintInCenter(p, rect.toRect(), color);
}

void LyricsWindow::paintStar(QPainter &p, const QRectF &rect, bool filled) const {
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, (_hovered == Control::Save) ? 46 : 26));
	p.drawEllipse(rect);
	auto star = QPainterPath();
	const auto center = rect.center();
	const auto outer = rect.width() * 0.27;
	const auto inner = outer * 0.45;
	for (auto i = 0; i != 10; ++i) {
		const auto angle = -kPi / 2. + i * kPi / 5.;
		const auto r = (i % 2) ? inner : outer;
		const auto point = center + QPointF(std::cos(angle) * r, std::sin(angle) * r);
		if (i) {
			star.lineTo(point);
		} else {
			star.moveTo(point);
		}
	}
	star.closeSubpath();
	const auto peak = (_redBoost > 0.35) || alarm();
	const auto color = peak ? kRed : QColor(255, 255, 255, 230);
	if (filled) {
		p.setPen(Qt::NoPen);
		p.setBrush(color);
	} else {
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(color, 1.3 * _geometry.unit, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	}
	p.drawPath(star);
}

void LyricsWindow::paintWeatherChip(QPainter &p) {
	const auto u = _geometry.unit * 1.7;
	const auto &g = _geometry;
	const auto height = 58. * 0.72 * g.unit;
	const auto real = _weather.ok;
	const auto title = real
		? Weather::FormatDegrees(_weather.temperature)
		: (_weatherLoading ? Tr("Погода…", "Weather…") : Tr("Нет связи с погодой", "No weather data"));
	const auto subtitle = real
		? (_weather.city.isEmpty() ? Weather::Describe(_weather.code) : _weather.city)
		: QString();
	const auto titleFont = makeFont(12. * u, QFont::DemiBold);
	const auto subtitleFont = makeFont(8.5 * u);
	const auto icon = height * 0.62;
	const auto textWidth = std::max(
		QFontMetrics(titleFont).horizontalAdvance(title),
		QFontMetrics(subtitleFont).horizontalAdvance(subtitle));
	const auto width = 10. * u + icon + 7. * u + textWidth + 12. * u;
	const auto rect = QRectF(
		g.weatherPlaced ? g.weather.left() : (pillRect().right() + 12. * u),
		(g.weatherPlaced ? g.weather : g.pill).center().y() - height / 2.,
		width,
		height);
	_weatherChip = rect;
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	paintGlassCapsule(p, rect, height / 2., Element::Weather);
	const auto box = QRectF(rect.left() + 10. * u, rect.center().y() - icon / 2., icon, icon);
	const auto sky = real ? Weather::SkyOf(_weather.code) : Weather::Sky::Cloudy;
	const auto c = box.center();
	if (sky == Weather::Sky::Clear) {
		const auto color = _weather.day ? QColor(255, 204, 64) : QColor(220, 225, 255);
		p.setPen(QPen(color, 1.6 * u, Qt::SolidLine, Qt::RoundCap));
		p.setBrush(color);
		if (_weather.day) {
			p.drawEllipse(c, icon * 0.2, icon * 0.2);
			for (auto i = 0; i != 8; ++i) {
				const auto angle = i * 0.7853981633974483;
				const auto dir = QPointF(std::cos(angle), std::sin(angle));
				p.drawLine(c + dir * icon * 0.32, c + dir * icon * 0.45);
			}
		} else {
			auto moon = QPainterPath();
			moon.addEllipse(c, icon * 0.36, icon * 0.36);
			auto bite = QPainterPath();
			bite.addEllipse(c + QPointF(icon * 0.2, -icon * 0.14), icon * 0.32, icon * 0.32);
			p.setPen(Qt::NoPen);
			p.drawPath(moon.subtracted(bite));
		}
	} else {
		const auto cloudColor = real ? QColor(235, 238, 245) : QColor(255, 255, 255, 120);
		auto cloud = QPainterPath();
		cloud.addEllipse(QPointF(c.x() - icon * 0.18, c.y() + icon * 0.02), icon * 0.2, icon * 0.18);
		cloud.addEllipse(QPointF(c.x() + icon * 0.06, c.y() - icon * 0.08), icon * 0.25, icon * 0.24);
		cloud.addRoundedRect(QRectF(c.x() - icon * 0.4, c.y() - icon * 0.02, icon * 0.8, icon * 0.22), icon * 0.11, icon * 0.11);
		cloud.setFillRule(Qt::WindingFill);
		p.setPen(Qt::NoPen);
		p.setBrush(cloudColor);
		p.drawPath(cloud.simplified());
		const auto bottom = c.y() + icon * 0.3;
		if (sky == Weather::Sky::Rain || sky == Weather::Sky::Storm) {
			p.setPen(QPen(QColor(100, 180, 255), 1.4 * u, Qt::SolidLine, Qt::RoundCap));
			for (auto i = -1; i != 2; ++i) {
				const auto x = c.x() + i * icon * 0.22;
				p.drawLine(QPointF(x, bottom), QPointF(x - icon * 0.06, bottom + icon * 0.16));
			}
		} else if (sky == Weather::Sky::Snow) {
			p.setBrush(QColor(255, 255, 255));
			for (auto i = -1; i != 2; ++i) {
				p.drawEllipse(QPointF(c.x() + i * icon * 0.22, bottom + icon * 0.1), 1.3 * u, 1.3 * u);
			}
		} else if (sky == Weather::Sky::Fog) {
			p.setPen(QPen(QColor(255, 255, 255, 150), 1.2 * u, Qt::SolidLine, Qt::RoundCap));
			p.drawLine(QPointF(c.x() - icon * 0.36, bottom + icon * 0.06), QPointF(c.x() + icon * 0.36, bottom + icon * 0.06));
		}
	}
	const auto textLeft = box.right() + 7. * u;
	if (subtitle.isEmpty()) {
		p.setFont(titleFont);
		p.setPen(QColor(255, 255, 255, real ? 255 : 170));
		drawText(p, QRectF(textLeft, rect.top(), textWidth + 2., rect.height()), Qt::AlignLeft | Qt::AlignVCenter, title);
	} else {
		p.setFont(titleFont);
		p.setPen(QColor(255, 255, 255));
		drawText(p, QPointF(textLeft, rect.top() + rect.height() * 0.48), title);
		p.setFont(subtitleFont);
		p.setPen(QColor(255, 255, 255, 150));
		drawText(p, QPointF(textLeft, rect.top() + rect.height() * 0.82), subtitle);
	}
	p.restore();
}

QRectF LyricsWindow::pillRect() const {
	const auto s = elementUnit(Element::Island);
	const auto e = std::max(0., _pillExpand);
	const auto collapsed = std::max(_pillWidth, 200. * s);
	const auto width = collapsed + (600. * s - collapsed) * e;
	const auto height = _geometry.pill.height() + (230. * s - _geometry.pill.height()) * e;
	// An island moved to the lower half of the window opens upwards.
	const auto top = (_geometry.pill.center().y() > this->height() / 2.)
		? (_geometry.pill.bottom() - height)
		: _geometry.pill.top();
	return QRectF(_geometry.pill.center().x() - width / 2., top, width, height);
}

LyricsWindow::PillButtons LyricsWindow::pillButtons(const QRectF &rect) const {
	const auto s = rect.height() / 230.;
	const auto size = 48. * s;
	const auto y = rect.top() + 188. * s - size / 2.;
	const auto cx = rect.center().x();
	return {
		.previous = QRectF(cx - 84. * s - size / 2., y, size, size),
		.play = QRectF(cx - size / 2., y, size, size),
		.next = QRectF(cx + 84. * s - size / 2., y, size, size),
	};
}

void LyricsWindow::paintPillExpanded(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = rect.height() / 230.;
	const auto pad = 22. * s;
	const auto cover = QRectF(rect.left() + pad, rect.top() + pad, 100. * s, 100. * s);
	{
		auto path = QPainterPath();
		path.addRoundedRect(cover, 18. * s, 18. * s);
		p.save();
		p.setClipPath(path);
		paintArt(p, cover, 1., QPointF());
		p.restore();
	}
	const auto bass = pulse(position);
	const auto now = crl::now() / 1000.;
	p.setPen(Qt::NoPen);
	p.setBrush(_tone.isValid() && !_toneMono ? Shade(_tone, 0.55, 1.) : QColor(255, 255, 255, 230));
	for (auto i = 0; i != 5; ++i) {
		const auto level = _playing
			? (0.35 + 0.65 * std::abs(std::sin(now * (2.3 + 0.5 * i) + i * 1.4)) * (0.6 + 0.4 * bass))
			: 0.3;
		const auto h = std::max(4. * s, 26. * s * level);
		const auto x = rect.right() - pad - (5 - i) * 8. * s;
		p.drawRoundedRect(QRectF(x, cover.top() + 22. * s - h / 2., 4.5 * s, h), 2.2 * s, 2.2 * s);
	}
	const auto textLeft = cover.right() + 18. * s;
	const auto textWidth = rect.right() - pad - 50. * s - textLeft;
	const auto titleFont = makeFont(24. * s, QFont::Bold);
	const auto artistFont = makeFont(17. * s);
	p.setFont(titleFont);
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(textLeft, cover.top() + 40. * s), QFontMetrics(titleFont).elidedText(_title, Qt::ElideRight, int(textWidth)));
	p.setFont(artistFont);
	p.setPen(QColor(255, 255, 255, 150));
	drawText(p, QPointF(textLeft, cover.top() + 70. * s), QFontMetrics(artistFont).elidedText(_artist, Qt::ElideRight, int(textWidth)));
	const auto progress = (_duration > 0) ? std::clamp(double(position) / _duration, 0., 1.) : 0.;
	const auto bar = QRectF(rect.left() + pad, rect.top() + 140. * s, rect.width() - 2 * pad, 5. * s);
	FillProgress(p, bar, progress, QColor(255, 255, 255, 235));
	const auto timeFont = makeFont(13. * s, QFont::DemiBold);
	p.setFont(timeFont);
	p.setPen(QColor(255, 255, 255, 140));
	drawText(p, QPointF(bar.left(), bar.bottom() + 20. * s), Time(position));
	drawText(p, QRectF(bar.left(), bar.bottom() + 6. * s, bar.width(), 20. * s), Qt::AlignRight | Qt::AlignVCenter, u"-"_q + Time(_duration - position));
	const auto buttons = pillButtons(rect);
	for (const auto &[area, control, glyph] : {
			std::tuple{ buttons.previous, Control::PillPrevious, Control::Previous },
			std::tuple{ buttons.play, Control::PillPlay, Control::PlayPause },
			std::tuple{ buttons.next, Control::PillNext, Control::Next } }) {
		if (_hovered == control || _pressed == control) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, (_pressed == control) ? 46 : 26));
			p.drawEllipse(area);
		}
		const auto inner = area.marginsRemoved(QMarginsF(area.width() * 0.22, area.width() * 0.22, area.width() * 0.22, area.width() * 0.22));
		paintGlyph(p, glyph, inner, QColor(255, 255, 255));
	}
}

void LyricsWindow::paintPill(QPainter &p, std::int64_t position) {
	const auto u = _geometry.unit * 1.7;
	const auto rect = pillRect();
	const auto width = rect.width();
	const auto e = std::clamp(_pillExpand, 0., 1.);
	const auto radius = std::min(rect.height() / 2., _geometry.pill.height() / 2. + (44. * _geometry.unit - _geometry.pill.height() / 2.) * e);
	paintGlassCapsule(p, rect, radius, Element::Island);
	if (e > 0.3) {
		p.save();
		p.setOpacity((e - 0.3) / 0.7);
		paintPillExpanded(p, rect, position);
		p.restore();
	}
	if (e >= 0.5) {
		return;
	}
	p.save();
	p.setOpacity(1. - e * 2.);
	p.setClipRect(rect.adjusted(4. * u, 0, -4. * u, 0));
	const auto pad = 6. * u;
	if (_pillMode == PillMode::Alert) {
		const auto heart = QRectF(rect.left() + 12. * u, rect.top() + 9. * u, 16. * u, 16. * u);
		p.setFont(makeFont(15. * u, QFont::Bold));
		p.setPen(kRed);
		drawText(p, heart, Qt::AlignCenter, QString::fromUtf8("♥"));
		p.setFont(makeFont(9. * u, QFont::Bold));
		drawText(p, QPointF(heart.right() + 8. * u, rect.top() + 15. * u), Tr("ПУЛЬС", "HEART RATE"));
		p.setFont(makeFont(9. * u));
		p.setPen(QColor(255, 255, 255, 150));
		drawText(p, QPointF(heart.right() + 8. * u, rect.top() + 26. * u), Tr("Тревога", "Alert"));
		p.setFont(makeFont(18. * u, QFont::Bold));
		p.setPen(kRed);
		drawText(p, 
			rect.adjusted(0, 0, -14. * u, 0),
			Qt::AlignRight | Qt::AlignVCenter,
			QString::number(int(std::round(_heart))));
	} else if (_pillMode == PillMode::Timer) {
		const auto next = nextChorusStart(position);
		const auto left = std::max<std::int64_t>(0, next - position);
		const auto ring = QRectF(rect.left() + 10. * u, rect.top() + 8. * u, 18. * u, 18. * u);
		p.setPen(QPen(QColor(255, 159, 10, 70), 2.2 * u));
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(ring);
		p.setPen(QPen(kOrange, 2.2 * u, Qt::SolidLine, Qt::RoundCap));
		p.drawArc(ring, 90 * 16, int(360 * 16 * (double(left) / kTimerLeadMs)));
		p.setFont(makeFont(9. * u, QFont::Bold));
		p.setPen(kOrange);
		drawText(p, QPointF(ring.right() + 8. * u, rect.top() + 15. * u), Tr("ТАЙМЕР", "TIMER"));
		auto subtitle = QString();
		if (_data.synced) {
			const auto index = Lyrics::ActiveLineIndex(_data, next + 50);
			if (index >= 0) {
				subtitle = _data.lines[index].text;
			}
		}
		p.setFont(makeFont(9. * u));
		p.setPen(QColor(255, 255, 255, 150));
		drawText(p, 
			QPointF(ring.right() + 8. * u, rect.top() + 26. * u),
			QFontMetrics(makeFont(9. * u)).elidedText(subtitle, Qt::ElideRight, int(width * 0.45)));
		p.setFont(makeFont(18. * u, QFont::DemiBold));
		p.setPen(QColor(255, 255, 255));
		drawText(p, 
			rect.adjusted(0, 0, -14. * u, 0),
			Qt::AlignRight | Qt::AlignVCenter,
			u"0:0"_q + QString::number(int(std::ceil(left / 1000.))));
	} else {
		const auto cover = QRectF(rect.left() + pad, rect.top() + pad, rect.height() - 2 * pad, rect.height() - 2 * pad);
		auto path = QPainterPath();
		path.addRoundedRect(cover, 6. * u, 6. * u);
		p.save();
		p.setClipPath(path);
		paintArt(p, cover, 1., QPointF());
		p.restore();
		const auto dots = 5;
		const auto now = crl::now() / 1000.;
		const auto bass = pulse(position);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, 230));
		const auto dotsRight = rect.right() - 14. * u;
		for (auto i = 0; i != dots; ++i) {
			const auto level = _playing
				? (0.35 + 0.65 * std::abs(std::sin(now * (2.3 + 0.5 * i) + i * 1.4)) * (0.6 + 0.4 * bass))
				: 0.3;
			const auto h = std::max(3. * u, 14. * u * level);
			const auto x = dotsRight - (dots - i) * 5. * u;
			p.drawRoundedRect(QRectF(x, rect.center().y() - h / 2., 3. * u, h), 1.5 * u, 1.5 * u);
		}
		const auto textLeft = cover.right() + 8. * u;
		const auto textWidth = dotsRight - dots * 5. * u - 8. * u - textLeft;
		p.setFont(makeFont(10.5 * u, QFont::DemiBold));
		p.setPen(QColor(255, 255, 255));
		drawText(p, 
			QPointF(textLeft, rect.top() + 15. * u),
			QFontMetrics(makeFont(10.5 * u, QFont::DemiBold)).elidedText(_title, Qt::ElideRight, int(textWidth)));
		p.setFont(makeFont(9. * u));
		p.setPen(QColor(255, 255, 255, 140));
		drawText(p, 
			QPointF(textLeft, rect.top() + 27. * u),
			QFontMetrics(makeFont(9. * u)).elidedText(_sceneStatus.isEmpty() ? _artist : _sceneStatus, Qt::ElideRight, int(textWidth)));
	}
	p.restore();
}

void LyricsWindow::paintNowCard(QPainter &p, std::int64_t position) {
	const auto s = _geometry.unit;
	const auto rect = _geometry.nowCard;
	const auto radius = KStyle().glassRadius * s;
	const auto &source = !_customCover.isNull() ? _customCover : _art;
	if (_canvas && !KStyle().coverGlass) {
		// The cover is not glass, only its shadow comes from the plate.
		recordGlass(p, { .rect = rect, .radius = radius, .unit = s, .frost = 0., .refraction = 0., .shadow = 0.3 });
	}
	if (KStyle().coverGlass) {
		paintGlass(p, rect, position);
		paintCardContent(p, rect, position);
	} else {
		// WHY: a clip path on the window painter slowed every primitive of the card, so both cases go off-screen.
		const auto generated = source.isNull();
		if (!generated && _cardArt.isNull()) {
			buildCardArt();
		}
		const auto ratio = style::DevicePixelRatio();
		const auto frameSize = (rect.size() * ratio).toSize();
		if (_cardFrame.size() != frameSize || _cardMask.isNull()) {
			_cardFrame = QImage(frameSize, QImage::Format_ARGB32_Premultiplied);
			_cardFrame.setDevicePixelRatio(ratio);
			auto mask = QImage(frameSize, QImage::Format_ARGB32_Premultiplied);
			mask.setDevicePixelRatio(ratio);
			mask.fill(Qt::transparent);
			{
				auto q = QPainter(&mask);
				q.setRenderHint(QPainter::Antialiasing);
				q.setPen(Qt::NoPen);
				q.setBrush(QColor(255, 255, 255));
				q.drawRoundedRect(QRectF(QPointF(), QSizeF(frameSize) / ratio), radius, radius);
			}
			_cardMask = Ui::PixmapFromImage(std::move(mask));
		}
		_cardFrame.fill(Qt::transparent);
		{
			auto q = QPainter(&_cardFrame);
			q.setRenderHint(QPainter::Antialiasing);
			const auto local = QRectF(QPointF(), QSizeF(frameSize) / ratio);
			if (generated) {
				paintGeneratedArt(q, local);
			} else {
				const auto t = crl::now() / 1000.;
				const auto marginX = (_cardArt.width() - frameSize.width()) / 2.;
				const auto marginY = (_cardArt.height() - frameSize.height()) / 2.;
				const auto motion = _lowQuality ? 0. : Strength(Effect::CardMotion);
				const auto dx = int(std::lround(marginX + std::sin(t / 9.) * marginX * std::min(1., 0.8 * motion)));
				const auto dy = int(std::lround(marginY + std::cos(t / 11.) * marginY * std::min(1., 0.5 * motion)));
				q.drawPixmap(local, _cardArt, QRectF(dx, dy, frameSize.width(), frameSize.height()));
				const auto beat = pulse(position) * Strength(Effect::GlassBeat);
				if (beat > 0.02 && !_lowQuality) {
					q.fillRect(local, QColor(255, 255, 255, int(22 * beat)));
				}
			}
			paintCardContent(q, local, position);
			q.setCompositionMode(QPainter::CompositionMode_DestinationIn);
			q.drawPixmap(0, 0, _cardMask);
		}
		p.drawImage(rect.topLeft().toPoint(), _cardFrame);
	}
	const auto edge = KStyle().elements[int(Element::NowCard)].edge;
	auto border = QLinearGradient(rect.topLeft(), rect.bottomLeft());
	border.setColorAt(0., QColor(255, 255, 255, std::min(255, 80 * edge / 35)));
	border.setColorAt(1., QColor(255, 255, 255, std::min(255, 20 * edge / 35)));
	p.setPen(QPen(QBrush(border), 1.4 * s));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(rect.marginsRemoved(QMarginsF(0.7, 0.7, 0.7, 0.7)), radius, radius);

	const auto chipFont = makeFont(16. * s, QFont::DemiBold);
	const auto chipText = QString::fromUtf8("♫  Сейчас играет");
	const auto chip = QRectF(
		rect.left() + 16. * s,
		rect.top() + 16. * s,
		QFontMetricsF(chipFont).horizontalAdvance(chipText) + 30. * s,
		34. * s);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0, 95));
	p.drawRoundedRect(chip, 12. * s, 12. * s);
	p.setFont(chipFont);
	p.setPen(QColor(255, 255, 255, 235));
	drawText(p, chip, Qt::AlignCenter, chipText);
	const auto blink = (std::fmod(crl::now() / 1000., 1.4) < 0.9) ? 235 : 70;
	p.setBrush(QColor(255, 255, 255, _playing ? blink : 90));
	p.setPen(Qt::NoPen);
	p.drawEllipse(QPointF(rect.right() - 27. * s, rect.top() + 30. * s), 5. * s, 5. * s);

	const auto small = makeFont(15. * s, QFont::DemiBold);
	auto spaced = small;
	spaced.setLetterSpacing(QFont::AbsoluteSpacing, 1.4 * s);
	p.setFont(spaced);
	p.setPen(QColor(255, 255, 255, 185));
	const auto frames = int((position % 1000) * 30 / 1000);
	const auto total = position / 1000;
	const auto timecode = QString::asprintf("%02d:%02d:%02d", int(total / 60), int(total % 60), frames);
	const auto timeWidth = QFontMetricsF(spaced).horizontalAdvance(timecode);
	const auto caption = (_artist.isEmpty() ? _title : _artist).toUpper().replace(u", "_q, u" · "_q);
	const auto baseline = rect.bottom() - 26. * s;
	drawText(p, 
		QPointF(rect.left() + 24. * s, baseline),
		QFontMetrics(spaced).elidedText(caption, Qt::ElideRight, int(rect.width() - 80. * s - timeWidth)));
	drawText(p, QPointF(rect.right() - 24. * s - timeWidth, baseline), timecode);
}

void LyricsWindow::buildCardArt() {
	const auto &source = !_customCover.isNull() ? _customCover : _art;
	const auto rect = _geometry.nowCard;
	if (source.isNull() || rect.isEmpty()) {
		return;
	}
	const auto ratio = style::DevicePixelRatio();
	const auto margin = 10. * _geometry.unit;
	const auto size = QSizeF(rect.width() + 2 * margin, rect.height() + 2 * margin);
	auto image = QImage((size * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	image.fill(QColor(20, 20, 24));
	{
		auto q = QPainter(&image);
		q.setRenderHint(QPainter::SmoothPixmapTransform);
		const auto local = QRectF(QPointF(), size);
		DrawToFill(q, local, source, 1.06);
		auto shade = QLinearGradient(local.topLeft(), local.bottomLeft());
		shade.setColorAt(0., QColor(0, 0, 0, 70));
		shade.setColorAt(0.4, QColor(0, 0, 0, 0));
		shade.setColorAt(1., QColor(0, 0, 0, 150));
		q.fillRect(local, shade);
	}
	_cardArt = Ui::PixmapFromImage(std::move(image));
}

void LyricsWindow::paintCardContent(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	if (_customCover.isNull() && _art.isNull()) {
		auto shade = QLinearGradient(rect.topLeft(), rect.bottomLeft());
		shade.setColorAt(0., QColor(0, 0, 0, 70));
		shade.setColorAt(0.4, QColor(0, 0, 0, 0));
		shade.setColorAt(1., QColor(0, 0, 0, 150));
		p.fillRect(rect, shade);
	}
	if (!_lowQuality) {
		p.setPen(Qt::NoPen);
		const auto count = int(std::lround(26 * Strength(Effect::CardMotion)));
		for (auto i = 0; i != count; ++i) {
			const auto speed = 0.03 + 0.06 * Hash01(i, 21, 3);
			const auto y = std::fmod(Hash01(i, 22, 3) + crl::now() / 1000. * speed, 1.);
			const auto x = Hash01(i, 23, 3) + 0.02 * std::sin(crl::now() / 900. + i);
			const auto size = (0.8 + 1.4 * Hash01(i, 25, 3)) * s;
			p.setBrush(QColor(255, 255, 255, int(60 + 140 * Hash01(i, 24, 3))));
			p.drawEllipse(QPointF(rect.left() + rect.width() * x, rect.top() + rect.height() * y), size, size);
		}
	}
	paintEqualizer(
		p,
		QRectF(rect.left() + 24. * s, rect.bottom() - 112. * s, rect.width() - 48. * s, 62. * s),
		position);
}

void LyricsWindow::paintPlayerCard(QPainter &p, std::int64_t position) {
	const auto &g = _geometry;
	const auto s = g.unit;
	const auto rect = g.playerCard;
	paintGlass(p, rect, position);
	const auto pad = 34. * s;
	const auto textWidth = int(g.save.left() - rect.left() - pad - 12. * s);
	const auto titleFont = makeFont(38. * s, QFont::Bold);
	p.setFont(titleFont);
	p.setPen(QColor(255, 255, 255));
	drawText(p, 
		QPointF(rect.left() + pad, rect.top() + 62. * s),
		QFontMetrics(titleFont).elidedText(_title, Qt::ElideRight, textWidth));
	const auto artistFont = makeFont(24. * s);
	p.setFont(artistFont);
	p.setPen(QColor(255, 255, 255, 150));
	drawText(p, 
		QPointF(rect.left() + pad, rect.top() + 100. * s),
		QFontMetrics(artistFont).elidedText(_artist, Qt::ElideRight, textWidth));

	const auto profile = _profileState ? _profileState() : -1;
	if (profile >= 0) {
		paintStar(p, g.save, profile > 0);
	}

	const auto progress = (_pressed == Control::Seek && _dragValue >= 0.)
		? _dragValue
		: (_duration > 0 ? std::clamp(double(position) / _duration, 0., 1.) : 0.);
	FillProgress(p, g.seek, progress, QColor(255, 255, 255, 240));
	const auto knob = ((_hovered == Control::Seek || _pressed == Control::Seek) ? 20. : 16.) * s;
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255));
	p.drawEllipse(QPointF(g.seek.left() + g.seek.width() * progress, g.seek.center().y()), knob / 2., knob / 2.);
	const auto timeFont = makeFont(16. * s);
	p.setFont(timeFont);
	p.setPen(QColor(255, 255, 255, 140));
	const auto shownPosition = std::int64_t(progress * _duration);
	drawText(p, 
		QRectF(rect.left() + pad, g.seek.center().y() - 12. * s, 60. * s, 24. * s),
		Qt::AlignLeft | Qt::AlignVCenter,
		Time(shownPosition));
	drawText(p, 
		QRectF(rect.right() - pad - 70. * s, g.seek.center().y() - 12. * s, 70. * s, 24. * s),
		Qt::AlignRight | Qt::AlignVCenter,
		u"-"_q + Time(_duration - shownPosition));

	const auto hoverDisc = [&](Control control, const QRectF &area) {
		if (_hovered == control || _pressed == control) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, (_pressed == control) ? 40 : 22));
			p.drawEllipse(area);
		}
	};
	const auto white = QColor(255, 255, 255, 240);
	hoverDisc(Control::Previous, g.previous);
	paintGlyph(p, Control::Previous, g.previous, white);
	hoverDisc(Control::PlayPause, g.playPause);
	paintGlyph(p, Control::PlayPause, g.playPause, white);
	hoverDisc(Control::Next, g.next);
	paintGlyph(p, Control::Next, g.next, white);

	const auto &settings = Core::App().settings();
	const auto repeat = settings.playerRepeatMode();
	const auto order = settings.playerOrderMode();
	const auto modeButton = [&](const QRectF &area, const style::icon &, Control control, bool active) {
		const auto chip = area.marginsRemoved(QMarginsF(3. * s, 3. * s, 3. * s, 3. * s));
		p.setPen(Qt::NoPen);
		if (active) {
			p.setBrush(QColor(255, 255, 255, 235));
			p.drawRoundedRect(chip, 10. * s, 10. * s);
		} else if (_hovered == control) {
			p.setBrush(QColor(255, 255, 255, 30));
			p.drawRoundedRect(chip, 10. * s, 10. * s);
		}
		paintModeIcon(
			p,
			control,
			area,
			active ? QColor(30, 30, 36) : QColor(255, 255, 255, 200),
			(control == Control::Repeat) && (repeat == Media::RepeatMode::One) ? true
				: (control == Control::Order) && (order == Media::OrderMode::Shuffle));
	};
	modeButton(
		g.repeat,
		(repeat == Media::RepeatMode::One) ? st::musicIslandIconRepeatOne : st::musicIslandIconRepeat,
		Control::Repeat,
		repeat != Media::RepeatMode::None);
	modeButton(
		g.order,
		(order == Media::OrderMode::Shuffle) ? st::musicIslandIconShuffle : st::musicIslandIconOrder,
		Control::Order,
		order != Media::OrderMode::Default);
	const auto tagFont = makeFont(15. * s, QFont::DemiBold);
	p.setFont(tagFont);
	p.setPen(QColor(255, 255, 255, 110));
	drawText(p, 
		QRectF(g.order.right() + 8. * s, g.order.top(), rect.right() - g.order.right() - 20. * s, g.order.height()),
		Qt::AlignLeft | Qt::AlignVCenter,
		QString::number(_speed, 'g', 3) + u"x · Whitegram"_q);

	const auto volume = (_pressed == Control::Volume && _dragValue >= 0.)
		? _dragValue
		: settings.songVolume();
	const auto &volumeIcon = (volume <= 0.)
		? st::musicIslandIconVolume0
		: (volume < 0.66)
		? st::musicIslandIconVolume1
		: st::musicIslandIconVolume2;
	paintIconButton(p, g.volumeIcon, volumeIcon, Control::VolumeIcon, QColor(255, 255, 255, 170));
	FillProgress(p, g.volume, volume, QColor(255, 255, 255, 220));
}

void LyricsWindow::paintPulseWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto u = _geometry.unit * 2.;
	paintGlass(p, rect, position);
	const auto intensity = std::clamp((_heart - 100.) / 30., 0., 1.);
	const auto pad = 12. * u;
	paintWidgetHeader(p, rect, KaraokeIcon::Heart, QColor(255, 60, 84), Tr("Пульс", "Heart rate"), Tr("сейчас", "now"));

	const auto number = QString::number(int(std::round(_heart)));
	const auto big = makeFont(std::min(40. * u, rect.height() * 0.27), QFont::Bold);
	const auto numberY = rect.top() + pad + 20. * u + QFontMetricsF(big).ascent();
	p.setFont(big);
	p.setPen(Mix(QColor(255, 255, 255), QColor(255, 70, 85), intensity));
	drawText(p, QPointF(rect.left() + pad, numberY), number);
	p.setFont(makeFont(9. * u, QFont::DemiBold));
	p.setPen(Mix(QColor(255, 255, 255, 170), QColor(255, 70, 85), intensity));
	drawText(p, 
		QPointF(rect.left() + pad + QFontMetricsF(big).horizontalAdvance(number) + 5. * u, numberY),
		Tr("уд/мин", "bpm"));

	const auto footer = 22. * u;
	const auto chart = QRectF(
		rect.left() + pad,
		numberY + 6. * u,
		rect.width() - 2 * pad,
		rect.bottom() - numberY - 6. * u - footer - pad * 0.5);
	if (chart.height() > 8.) {
		auto path = QPainterPath();
		const auto mid = chart.center().y() + chart.height() * 0.15;
		const auto point = [&](int i) {
			return QPointF(
				chart.left() + chart.width() * i / (kEcgSamples - 1),
				mid - _ecg[(_ecgHead + i) % kEcgSamples] * chart.height() * 0.55);
		};
		// WHY: stroking a point every 1.6 px took 10 ms a redraw; of each pair the larger swing stays, so the peaks do.
		path.moveTo(point(0));
		for (auto i = 1; i < kEcgSamples - 1; i += 2) {
			const auto swing = [&](int index) { return std::abs(_ecg[(_ecgHead + index) % kEcgSamples]); };
			path.lineTo(point((swing(i) >= swing(i + 1)) ? i : (i + 1)));
		}
		path.lineTo(point(kEcgSamples - 1));
		const auto line = Mix(QColor(255, 255, 255, 190), kRed, std::max(intensity, _redBoost));
		auto glow = line;
		glow.setAlpha(50);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(glow, 4. * u, Qt::SolidLine, Qt::RoundCap, Qt::BevelJoin));
		p.drawPath(path);
		p.setPen(QPen(line, 1.5 * u, Qt::SolidLine, Qt::RoundCap, Qt::BevelJoin));
		p.drawPath(path);
		const auto last = _ecg[(_ecgHead + kEcgSamples - 1) % kEcgSamples];
		p.setPen(Qt::NoPen);
		p.setBrush(line);
		p.drawEllipse(QPointF(chart.right(), mid - last * chart.height() * 0.55), 2.6 * u, 2.6 * u);
	}
	p.setFont(makeFont(7.5 * u));
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p, 
		QPointF(rect.left() + pad, rect.bottom() - 11. * u),
		Tr("Диапазон ", "Range ") + QString::number(_heartMin) + QString::fromUtf8("–") + QString::number(_heartMax));
}

void LyricsWindow::paintLinesWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto u = _geometry.unit * 2.;
	paintGlass(p, rect, position);
	const auto pad = 12. * u;
	const auto synced = _data.synced && !_data.lines.empty();
	const auto lineCount = int(_data.lines.size());
	const auto active = synced ? Lyrics::ActiveLineIndex(_data, position) : -1;
	const auto capacity = std::clamp(int((rect.height() - 70. * u) / (28. * u)), 1, 5);
	const auto perPage = std::max(kNextLines, capacity);
	const auto first = synced
		? std::clamp((std::max(active, 0) / perPage) * perPage, 0, std::max(0, lineCount - perPage))
		: 0;
	const auto rows = synced ? std::min(perPage, lineCount - first) : 0;
	auto done = 0;
	for (auto i = 0; i != rows; ++i) {
		if (position >= _data.lines[first + i].endMs) {
			++done;
		}
	}

	p.setFont(makeFont(10.5 * u, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255, 235));
	drawText(p, QPointF(rect.left() + pad, rect.top() + pad + 10. * u), QString::fromUtf8("✎  Строки"));
	if (rows) {
		p.setFont(makeFont(8.5 * u));
		p.setPen(QColor(255, 255, 255, 120));
		const auto counter = QString::number(done) + QString::fromUtf8(" из ") + QString::number(rows);
		drawText(p, 
			QPointF(rect.right() - pad - QFontMetricsF(makeFont(8.5 * u)).horizontalAdvance(counter), rect.top() + pad + 10. * u),
			counter);
	}

	const auto footer = 22. * u;
	const auto listTop = rect.top() + pad + 20. * u;
	const auto listBottom = rect.bottom() - pad - footer - 4. * u;
	if (!rows) {
		p.setFont(makeFont(9.5 * u));
		p.setPen(QColor(255, 255, 255, 130));
		drawText(p, 
			QRectF(rect.left() + pad, listTop, rect.width() - 2 * pad, listBottom - listTop),
			Qt::AlignCenter | Qt::TextWordWrap,
			_loading
				? Tr("Ищем текст…", "Searching for lyrics…")
				: _data.hasData
				? Tr("Текст без таймингов", "Lyrics without timing")
				: Tr("Текст не найден", "No lyrics found"));
	}
	const auto rowHeight = rows ? std::min(30. * u, (listBottom - listTop) / perPage) : 0.;
	for (auto i = 0; i != rows; ++i) {
		const auto &line = _data.lines[first + i];
		const auto y = listTop + rowHeight * i;
		const auto current = (first + i == active) && position < line.endMs;
		const auto finished = position >= line.endMs;
		const auto icon = QRectF(rect.left() + pad, y + rowHeight / 2. - 8. * u, 16. * u, 16. * u);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, current ? 60 : 30));
		p.drawEllipse(icon);
		p.setFont(makeFont(8. * u, QFont::Bold));
		p.setPen(QColor(255, 255, 255, 220));
		drawText(p, icon, Qt::AlignCenter, QString::fromUtf8("♪"));
		const auto mark = QRectF(rect.right() - pad - 14. * u, y + rowHeight / 2. - 7. * u, 14. * u, 14. * u);
		const auto textLeft = icon.right() + 7. * u;
		const auto textWidth = int(mark.left() - 6. * u - textLeft);
		p.setFont(makeFont(9.5 * u, QFont::DemiBold));
		p.setPen(QColor(255, 255, 255, current ? 255 : 200));
		drawText(p, 
			QPointF(textLeft, y + rowHeight * 0.48),
			QFontMetrics(makeFont(9.5 * u, QFont::DemiBold)).elidedText(line.text, Qt::ElideRight, textWidth));
		p.setFont(makeFont(7.5 * u));
		p.setPen(QColor(255, 255, 255, 105));
		drawText(p, QPointF(textLeft, y + rowHeight * 0.86), Time(line.ms));
		if (finished) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, 235));
			p.drawEllipse(mark);
			auto check = QPainterPath();
			check.moveTo(mark.left() + mark.width() * 0.28, mark.top() + mark.height() * 0.52);
			check.lineTo(mark.left() + mark.width() * 0.45, mark.top() + mark.height() * 0.68);
			check.lineTo(mark.left() + mark.width() * 0.74, mark.top() + mark.height() * 0.36);
			p.setPen(QPen(QColor(25, 25, 30), 1.6 * u, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			p.setBrush(Qt::NoBrush);
			p.drawPath(check);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, current ? 70 : 34));
			p.drawEllipse(mark);
		}
	}

	const auto pill = QRectF(rect.left() + pad, rect.bottom() - pad - footer, rect.width() - 2 * pad, footer);
	auto text = QString();
	auto red = false;
	if (!synced) {
		text = Tr("Ожидание…", "Waiting…");
	} else if (inChorus(position) || _redBoost > 0.35) {
		red = true;
		text = (active >= 0) ? _data.lines[active].text : QString();
	} else if (active < 0) {
		text = Tr("Начало через ", "Starts in ")
			+ Time(_data.lines.front().ms - position);
	} else if (active + 1 < lineCount) {
		const auto wait = _data.lines[active + 1].ms - position;
		text = (wait > 1500)
			? (Tr("Дальше через ", "Next in ") + Time(wait))
			: Tr("Звучит…", "Playing…");
	} else {
		text = Tr("Финал", "The end");
	}
	p.setPen(Qt::NoPen);
	p.setBrush(red ? QColor(225, 30, 48) : QColor(255, 255, 255, 34));
	p.drawRoundedRect(pill, pill.height() / 2., pill.height() / 2.);
	p.setFont(makeFont(8.5 * u, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255, red ? 255 : 190));
	drawText(p, 
		pill,
		Qt::AlignCenter,
		QFontMetrics(makeFont(8.5 * u, QFont::DemiBold)).elidedText(text, Qt::ElideRight, int(pill.width() - 16. * u)));
}

void LyricsWindow::paintToast(QPainter &p) {
	if (!_toast.shownAt) {
		return;
	}
	const auto elapsed = crl::now() - _toast.shownAt;
	if (elapsed > kToastDuration) {
		_toast.shownAt = 0;
		_toastCache = QPixmap();
		return;
	}
	const auto s = _geometry.unit;
	const auto &rect = _geometry.toast;
	const auto w = rect.width();
	const auto h = rect.height();
	const auto pad = 4.;
	if (_toastCacheAt != _toast.shownAt || _toastCache.isNull()) {
		const auto ratio = style::DevicePixelRatio();
		auto image = QImage(
			QSize(int(std::ceil(w + 2 * pad)), int(std::ceil(h + 2 * pad))) * ratio,
			QImage::Format_ARGB32_Premultiplied);
		image.setDevicePixelRatio(ratio);
		image.fill(Qt::transparent);
		{
			auto q = QPainter(&image);
			q.setRenderHint(QPainter::Antialiasing);
			q.setRenderHint(QPainter::TextAntialiasing);
			q.translate(pad - rect.left(), pad - rect.top());
			paintToastContent(q, rect);
		}
		if (!KStyle().saturation) {
			// A grey scene has no coloured icons.
			for (auto y = 0; y != image.height(); ++y) {
				const auto line = reinterpret_cast<QRgb*>(image.scanLine(y));
				for (auto x = 0; x != image.width(); ++x) {
					const auto grey = qGray(line[x]);
					line[x] = qRgba(grey, grey, grey, qAlpha(line[x]));
				}
			}
		}
		_toastCache = Ui::PixmapFromImage(std::move(image));
		_toastCacheAt = _toast.shownAt;
	}
	const auto t = elapsed / 1000.;
	const auto spring = 1. - std::exp(-7.5 * t) * std::cos(11. * t);
	const auto leaving = std::clamp((elapsed - (kToastDuration - 420)) / 420., 0., 1.);
	const auto visible = Smooth(elapsed / 220.) * (1. - Smooth(leaving));
	const auto lift = (1. - spring) * 90. * s + Smooth(leaving) * 60. * s;
	const auto scale = (0.88 + 0.12 * std::min(spring, 1.04)) * (1. - 0.06 * Smooth(leaving));
	p.save();
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.setOpacity(visible);
	p.translate(rect.center().x(), rect.top() - lift);
	p.scale(scale, scale);
	if (_canvas) {
		auto plate = glassPlate(QRectF(-w / 2., 0., w, h), KStyle().glassRadius * s, Element::Toast);
		// It covers the lyrics, so it is a bit denser than the cards.
		plate.dark = std::min(1., plate.dark + 0.12);
		recordGlass(p, plate);
	}
	p.drawPixmap(QPointF(-w / 2. - pad, -pad), _toastCache);
	p.restore();
}

void LyricsWindow::paintToastContent(QPainter &p, const QRectF &rect) {
	const auto s = _geometry.unit;
	const auto h = rect.height();
	const auto radius = KStyle().glassRadius * s;
	p.save();
	if (!_canvas) {
		auto path = QPainterPath();
		path.addRoundedRect(rect, radius, radius);
		p.save();
		p.setClipPath(path);
		const auto &glass = KStyle().elements[int(Element::Toast)];
		// shortcut: the toast is drawn once and then moves, so the scene under it is not frosted; frost it if the owner asks.
		p.fillRect(rect, QColor(8, 8, 10, (100 - std::clamp(glass.transparency, 0, 100)) * 255 / 100));
		// A glass tint below the designed one makes the toast darker too.
		const auto veil = std::min(KStyle().glassTint, 6) / 6.;
		p.fillRect(rect, QColor(255, 255, 255, int(22 * veil)));
		auto sheen = QLinearGradient(rect.topLeft(), rect.bottomLeft());
		sheen.setColorAt(0., QColor(255, 255, 255, int(8 + 22 * veil)));
		sheen.setColorAt(1., QColor(0, 0, 0, 25));
		p.fillRect(rect, sheen);
		p.restore();
		auto border = QLinearGradient(rect.topLeft(), rect.bottomLeft());
		border.setColorAt(0., QColor(255, 255, 255, std::min(255, 80 * glass.edge / 35)));
		border.setColorAt(1., QColor(255, 255, 255, std::min(255, 20 * glass.edge / 35)));
		p.setPen(QPen(QBrush(border), 1.4 * s));
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(rect.marginsRemoved(QMarginsF(0.7, 0.7, 0.7, 0.7)), radius, radius);
	}

	const auto icon = QRectF(rect.left() + 22. * s, rect.top() + (h - 66. * s) / 2., 66. * s, 66. * s);
	const auto light = (_toast.kind == ToastKind::Health || _toast.kind == ToastKind::Calm);
	const auto tile = (_toast.kind == ToastKind::Weather)
		? QColor(60, 140, 255)
		: (_toast.kind == ToastKind::Focus)
		? QColor(110, 90, 255)
		: (_toast.kind == ToastKind::Photo)
		? QColor(255, 255, 255)
		: light
		? QColor(255, 255, 255)
		: QColor(255, 255, 255, 28);
	p.setPen(Qt::NoPen);
	p.setBrush(tile);
	p.drawRoundedRect(icon, 16. * s, 16. * s);
	const auto sign = [&] {
		switch (_toast.kind) {
		case ToastKind::Music: return KaraokeIcon::Music;
		case ToastKind::Saved:
		case ToastKind::Removed: return KaraokeIcon::Star;
		case ToastKind::Pills: return KaraokeIcon::Pill;
		case ToastKind::Message: return KaraokeIcon::Message;
		case ToastKind::Weather: return KaraokeIcon::Cloud;
		case ToastKind::Clock: return KaraokeIcon::Clock;
		case ToastKind::Focus: return KaraokeIcon::Moon;
		case ToastKind::Photo: return KaraokeIcon::Camera;
		case ToastKind::Recorder: return KaraokeIcon::Mic;
		case ToastKind::Search: return KaraokeIcon::Search;
		case ToastKind::Map: return KaraokeIcon::Route;
		case ToastKind::Phone: return KaraokeIcon::Phone;
		case ToastKind::Reminder: return KaraokeIcon::List;
		default: return KaraokeIcon::Heart;
		}
	}();
	PaintKaraokeIcon(
		p,
		sign,
		icon.marginsRemoved(QMarginsF(14. * s, 14. * s, 14. * s, 14. * s)),
		(light || _toast.kind == ToastKind::Recorder)
			? kRed
			: (_toast.kind == ToastKind::Saved)
			? QColor(255, 159, 10)
			: (_toast.kind == ToastKind::Photo)
			? QColor(255, 120, 170)
			: QColor(255, 255, 255));

	const auto textLeft = icon.right() + 22. * s;
	const auto labelFont = makeFont(17. * s, QFont::DemiBold);
	p.setFont(labelFont);
	p.setPen(QColor(255, 255, 255, 150));
	drawText(p, QPointF(textLeft, rect.top() + 34. * s), _toast.label);
	const auto when = Tr("сейчас", "now");
	drawText(p, 
		QPointF(rect.right() - 26. * s - QFontMetricsF(labelFont).horizontalAdvance(when), rect.top() + 34. * s),
		when);
	p.setFont(makeFont(25. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(textLeft, rect.top() + 66. * s), _toast.title);
	const auto textFont = makeFont(20. * s);
	p.setFont(textFont);
	p.setPen(QColor(255, 255, 255, 205));
	drawText(p, 
		QPointF(textLeft, rect.top() + 94. * s),
		QFontMetrics(textFont).elidedText(_toast.text, Qt::ElideRight, int(rect.right() - textLeft - 26. * s)));
	p.restore();
}

void LyricsWindow::paintActiveLine(
		QPainter &p,
		int index,
		QPointF origin,
		double emphasis,
		std::int64_t position) {
	const auto &line = _lines[index];
	const auto synced = _data.synced;
	const auto looks = colored(line);
	const auto popStrength = Strength(Effect::WordPop);
	const auto em = double(_font.pixelSize());
	const auto bright = kDimWord + (1. - kDimWord) * emphasis;
	const auto opacity = p.opacity();
	const auto ink = [&](double alpha) {
		auto result = LyricsColor();
		result.setAlphaF(std::clamp(alpha, 0., 1.));
		return result;
	};
	p.setFont(_font);
	for (auto i = 0; i != int(line.words.size()); ++i) {
		const auto &word = line.words[i];
		const auto &box = line.boxes[i];
		const auto progress = synced ? Lyrics::WordProgress(word, position + kWordLeadMs) : 1.;
		// WHY: the still picture of the line fades out below, a word that rises too early shows up twice.
		const auto lift = -_rowHeight * 0.04 * Smooth(progress) * std::pow(emphasis, 4.) * popStrength;
		const auto baseline = origin + QPointF(box.x(), box.y() + _ascent + lift);
		const auto text = word.text.trimmed();
		const auto singing = (progress > 0. && progress < 1.);
		p.save();
		if (singing) {
			const auto pop = 1. + (0.025 + 0.035 * double(pulse(position))) * std::sin(kPi * progress) * emphasis * popStrength;
			const auto center = QPointF(baseline.x() + box.width() / 2., baseline.y() - _ascent * 0.35);
			p.translate(center);
			p.scale(pop, pop);
			p.translate(-center);
		}
		if (looks && line.look.has(i)) {
			auto drawn = karaokeWord(line, i, baseline);
			drawn.progress = progress;
			drawn.age = synced ? (position - word.startMs) / 1000. : 10.;
			drawn.after = synced ? (position - word.endMs) / 1000. : 10.;
			drawn.seed = index * 31 + i;
			p.setOpacity(opacity * bright);
			_wordPainter.paintWord(p, drawn);
			if (progress > 0. && i == line.look.word && line.sign) {
				p.setOpacity(opacity);
				_wordPainter.paintSign(p, drawn);
			}
		} else if (singing) {
			paintBloom(p, text, baseline, LyricsColor(), 0.22 * emphasis * std::sin(kPi * std::min(1., progress * 1.6)), index * 31 + i);
			p.setPen(ink(kDimWord));
			drawText(p, baseline, text);
			KaraokeWordPainter::Reveal(p, baseline, box.width(), em, progress, [&] {
				p.setPen(ink(bright));
				drawText(p, baseline, text);
			});
		} else {
			p.setPen(ink((progress > 0.) ? bright : kDimWord));
			drawText(p, baseline, text);
		}
		p.restore();
	}
}

double LyricsWindow::trackProgress(std::int64_t position) const {
	return (_duration > 0)
		? std::clamp(double(position) / _duration, 0., 1.)
		: 0.;
}

KaraokeFlower LyricsWindow::flowerNow(std::int64_t position) const {
	const auto living = !ElementLook(KStyle(), Element::Flower).kind;
	return KaraokeFlowerAt(trackProgress(position), living && (_duration > 0));
}

void LyricsWindow::paintGirl(QPainter &p, std::int64_t position) {
	const auto &box = _geometry.flower;
	const auto ratio = style::DevicePixelRatio();
	const auto height = int(std::round(box.height() * ratio));
	const auto skin = !OnPaper();
	if (_girl.height() != height || _girlSkin != skin) {
		const auto rebuild = RebuildTimer(_stats.rebuild, _stats.rebuilds);
		constexpr auto kDownscale = 4;
		_girlSkin = skin;
		auto sharp = KaraokeGirl(height, skin);
		auto small = SafeBlur(sharp.scaled(
			std::max(1, sharp.width() / kDownscale),
			std::max(1, sharp.height() / kDownscale),
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation), 2);
		auto soft = small.scaled(sharp.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		sharp.setDevicePixelRatio(ratio);
		soft.setDevicePixelRatio(ratio);
		_girl = Ui::PixmapFromImage(std::move(sharp));
		_girlSoft = Ui::PixmapFromImage(std::move(soft));
	}
	const auto at = QPointF(box.center().x() - _girl.width() / 2. / ratio, box.y());
	const auto smear = _lowQuality ? 0. : beatSmear(position);
	const auto opacity = p.opacity();
	p.setOpacity(opacity * (1. - 0.5 * smear));
	p.drawPixmap(at, _girl);
	if (smear > 0.04) {
		p.setOpacity(opacity * 0.5 * smear);
		for (const auto side : { -1., 1. }) {
			p.drawPixmap(at + QPointF(4., 12.) * (side * smear * _geometry.unit), _girlSoft);
		}
	}
	p.setOpacity(opacity);
}

void LyricsWindow::paintSceneEffects(QPainter &p, std::int64_t position, bool front) {
	if (_minimalQuality) {
		return;
	}
	const auto frame = KaraokeScene::Frame{
		.size = size(),
		.unit = _geometry.base,
		.beat = double(pulse(position)),
		.fast = _lowQuality,
	};
	const auto paint = [&](Effect effect, auto &&method) {
		if (const auto strength = Strength(effect); strength > 0.) {
			(_scene.*method)(p, frame, strength);
		}
	};
	if (front) {
		paint(Effect::Petals, &KaraokeScene::paintPetals);
		return;
	}
	paint(Effect::Cracks, &KaraokeScene::paintCracks);
	paint(Effect::Rays, &KaraokeScene::paintRays);
	paint(Effect::SpeedLines, &KaraokeScene::paintSpeedLines);
	paint(Effect::Sparks, &KaraokeScene::paintSparks);
}

void LyricsWindow::tickFact(crl::time now) {
	const auto kind = ElementLook(KStyle(), Element::FactCard).kind;
	const auto set = [&](KaraokeFact fact) {
		if (_fact != fact) {
			_factPrevious = std::exchange(_fact, fact);
			_factAt = now;
		}
	};
	if (kind > 0 && kind <= kKaraokeFactCount) {
		set(KaraokeFact(kind - 1));
		return;
	}
	// The words of the line choose the fact, without a hint the facts take turns.
	if (_active != _factLine) {
		_factLine = _active;
		const auto known = (_active >= 0 && _active < int(_data.lines.size()));
		if (const auto fact = known
			? KaraokeFactFor(_data.lines[_active].text)
			: std::nullopt) {
			set(*fact);
			_factAt = std::max(_factAt, now - crl::time(kFactFadeMs));
			return;
		}
	}
	if (_playing && now - _factAt > kFactMs) {
		set(KaraokeFact((int(_fact) + 1) % kKaraokeFactCount));
	}
}

void LyricsWindow::paintPulseStrip(QPainter &p, std::int64_t position) {
	const auto &rect = _geometry.pulseStrip;
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto &color = ElementLook(KStyle(), Element::PulseStrip).color;
	const auto accent = color.isValid() ? color : QColor(255, 255, 255);
	const auto line = rect.top() + 48. * s;
	const auto beat = double(pulse(position));
	PaintKaraokeHeart(
		p,
		QPointF(rect.left() + 42. * s, line),
		(30. + 5. * beat) * s,
		accent);
	const auto rate = int(std::round(_heart));
	const auto number = QString::number(rate);
	const auto big = makeFont(44. * s, QFont::Black);
	p.setFont(big);
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(rect.left() + 72. * s, line + 16. * s), number);
	p.setFont(makeFont(20. * s, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255, 130));
	drawText(
		p,
		QPointF(
			rect.left() + 84. * s + QFontMetricsF(big).horizontalAdvance(number),
			line + 14. * s),
		Tr("уд/мин", "bpm"));

	const auto badge = QString::fromUtf8((rate >= 110)
		? "ТАХИКАРДИЯ"
		: (rate <= 62)
		? "БРАДИКАРДИЯ"
		: "НОРМА");
	const auto small = makeFont(16. * s, QFont::Bold);
	const auto width = QFontMetricsF(small).horizontalAdvance(badge) + 24. * s;
	const auto chip = QRectF(rect.right() - 26. * s - width, line - 16. * s, width, 32. * s);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 30));
	p.drawRoundedRect(chip, 8. * s, 8. * s);
	p.setFont(small);
	p.setPen(QColor(255, 255, 255, 220));
	drawText(p, chip, Qt::AlignCenter, badge);
	PaintKaraokeHeartline(
		p,
		QRectF(rect.left() + 26. * s, rect.top() + 82. * s, rect.width() - 52. * s, 48. * s),
		_ecg,
		_ecgHead,
		_ecgClock * kEcgRate,
		accent,
		std::max(2.4 * s, 0.6),
		false);
}

void LyricsWindow::paintFactCard(QPainter &p, std::int64_t position) {
	paintGlass(p, _geometry.factCard, position);
	const auto shown = Smooth((crl::now() - _factAt) / kFactFadeMs);
	const auto opacity = p.opacity();
	if (shown < 1.) {
		p.setOpacity(opacity * (1. - shown));
		paintFact(p, _factPrevious, position);
	}
	p.setOpacity(opacity * shown);
	paintFact(p, _fact, position);
	p.setOpacity(opacity);
}

void LyricsWindow::paintFact(QPainter &p, KaraokeFact fact, std::int64_t position) {
	const auto &rect = _geometry.factCard;
	const auto s = _geometry.unit;
	const auto left = rect.left() + 28. * s;
	const auto right = rect.right() - 28. * s;
	const auto &color = ElementLook(KStyle(), Element::FactCard).color;
	const auto accent = color.isValid() ? color : QColor(255, 255, 255);
	const auto flower = KaraokeFlowerAt(trackProgress(position), _duration > 0);
	const auto blooming = !flower.falling || (flower.petals >= kKaraokePetals);
	const auto drive = std::clamp((_energySmooth - 0.25) / 0.5, 0., 1.);

	auto title = QString();
	auto number = QString();
	auto unit = QString();
	auto caption = QString();
	auto badge = QString();
	auto ring = -1.;
	const auto icon = QPointF(left + 11. * s, rect.top() + 39. * s);
	switch (fact) {
	case KaraokeFact::Love: {
		const auto love = (flower.petals - 2.) / 10.;
		title = Tr("ЛЮБОВЬ", "LOVE");
		number = QString::number(int(std::round(12. + 88. * love)));
		unit = u"%"_q;
		caption = Tr("к тебе", "for you");
		badge = QString::fromUtf8(blooming ? "ЦВЕТЁТ" : "УВЯДАЕТ");
		ring = 0.12 + 0.88 * love;
		PaintKaraokeHeart(p, icon, 24. * s, accent);
	} break;
	case KaraokeFact::Speed: {
		const auto speed = 40. + 160. * drive;
		title = Tr("СКОРОСТЬ", "SPEED");
		number = QString::number(int(std::round(speed)));
		unit = Tr("км/ч", "km/h");
		caption = Tr("темп трека", "track tempo");
		badge = QString::fromUtf8((drive > 0.5) ? "РАЗГОН" : "ТИХИЙ ХОД");
		ring = speed / 220.;
		p.setPen(QPen(accent, 3.4 * s, Qt::SolidLine, Qt::RoundCap));
		p.setBrush(Qt::NoBrush);
		p.drawArc(QRectF(icon.x() - 11. * s, icon.y() - 9. * s, 22. * s, 22. * s), -30 * 16, 240 * 16);
		p.drawLine(icon + QPointF(0., 2. * s), icon + QPointF(5. * s, -5. * s));
	} break;
	case KaraokeFact::Petals: {
		const auto count = int(std::ceil(flower.petals));
		title = Tr("ЛЕПЕСТКИ", "PETALS");
		number = QString::number(count);
		unit = Tr("из 12", "of 12");
		caption = QString::fromUtf8((count == kKaraokePetals)
			? "раскрыты"
			: blooming
			? "растут"
			: "осталось");
		badge = Tr("ВЕТЕР %1 м/с", "WIND %1 m/s").arg(int(std::round(4. + 20. * drive)));
		p.setPen(Qt::NoPen);
		p.setBrush(accent);
		for (auto i = 0; i != 5; ++i) {
			const auto angle = 2. * kPi * i / 5. - kPi / 2.;
			p.drawEllipse(icon + QPointF(std::cos(angle), std::sin(angle)) * 6.6 * s, 4.6 * s, 4.6 * s);
		}
		static const auto petal = KaraokeScene::PetalPath();
		const auto step = (right - left) / kKaraokePetals;
		for (auto i = 0; i != kKaraokePetals; ++i) {
			p.save();
			p.translate(left + step * (i + 0.5), rect.top() + 184. * s);
			p.rotate(14.);
			p.scale(34. * s, 34. * s);
			auto tone = accent;
			tone.setAlpha((i < count) ? 235 : 36);
			p.setBrush(tone);
			p.drawPath(petal);
			p.restore();
		}
	} break;
	case KaraokeFact::Distance: {
		const auto way = Smooth(trackProgress(position));
		const auto km = 0.4 * std::pow(1807. / 0.4, way);
		title = Tr("ДО ТЕБЯ", "TO YOU");
		if (km < 10.) {
			number = QString::number(km, 'f', 1).replace(QChar('.'), QChar(','));
		} else {
			number = QString::number(int(std::round(km)));
			if (number.size() > 3) {
				number.insert(number.size() - 3, QChar(' '));
			}
		}
		unit = Tr("км", "km");
		caption = Tr("в пути", "on the way");
		badge = QString::fromUtf8((km < 10.) ? "РЯДОМ" : "ДАЛЕКО");
		PaintKaraokePin(p, icon, 26. * s, accent);
		const auto y = rect.top() + 168. * s;
		const auto from = QPointF(left + 18. * s, y);
		const auto till = QPointF(right - 18. * s, y);
		auto faded = accent;
		faded.setAlpha(130);
		p.setPen(QPen(faded, 2.4 * s, Qt::DashLine, Qt::FlatCap));
		p.drawLine(from, till);
		p.setPen(Qt::NoPen);
		p.setBrush(accent);
		p.drawEllipse(from, 7. * s, 7. * s);
		p.drawEllipse(till, 7. * s, 7. * s);
		const auto moving = from + (till - from) * std::fmod(_lastTick / 2600., 1.);
		p.drawEllipse(moving, 4. * s, 4. * s);
		p.setFont(makeFont(16. * s, QFont::DemiBold));
		p.setPen(QColor(255, 255, 255, 130));
		const auto label = QSizeF(60. * s, 24. * s);
		drawText(p, QRectF(from + QPointF(-30. * s, 10. * s), label), Qt::AlignCenter, Tr("я", "me"));
		drawText(p, QRectF(till + QPointF(-30. * s, 10. * s), label), Qt::AlignCenter, Tr("ты", "you"));
	} break;
	}

	p.setFont(makeFont(20. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(left + 34. * s, rect.top() + 46. * s), title);
	p.setFont(makeFont(16. * s, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255, 100));
	drawText(
		p,
		QRectF(right - 120. * s, rect.top() + 26. * s, 120. * s, 26. * s),
		Qt::AlignRight | Qt::AlignVCenter,
		Tr("сейчас", "now"));
	const auto big = makeFont(66. * s, QFont::Black);
	p.setFont(big);
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(left - 2. * s, rect.top() + 124. * s), number);
	p.setFont(makeFont(23. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255, 140));
	drawText(
		p,
		QPointF(
			left + 10. * s + QFontMetricsF(big).horizontalAdvance(number),
			rect.top() + 122. * s),
		unit);
	if (ring >= 0.) {
		const auto side = 84. * s;
		const auto circle = QRectF(right - side - 4. * s, rect.top() + 76. * s, side, side);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(QColor(255, 255, 255, 40), 9. * s));
		p.drawEllipse(circle);
		p.setPen(QPen(accent, 9. * s, Qt::SolidLine, Qt::RoundCap));
		p.drawArc(circle, 90 * 16, -int(std::round(360. * 16. * std::clamp(ring, 0., 1.))));
	}

	p.setFont(makeFont(20. * s));
	p.setPen(QColor(255, 255, 255, 150));
	drawText(p, QPointF(left, rect.bottom() - 28. * s), caption);
	p.setFont(makeFont(17. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255, 230));
	drawText(
		p,
		QRectF(left, rect.bottom() - 50. * s, right - left, 30. * s),
		Qt::AlignRight | Qt::AlignVCenter,
		badge);
}

void LyricsWindow::paintTrackBar(QPainter &p, std::int64_t position) {
	const auto &rect = _geometry.trackBar;
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto &color = ElementLook(KStyle(), Element::TrackBar).color;
	const auto accent = color.isValid() ? color : QColor(255, 255, 255);

	const auto cover = QRectF(rect.left() + 18. * s, rect.top() + 17. * s, 92. * s, 92. * s);
	const auto &art = _customCover.isNull() ? _art : _customCover;
	// The cover follows the colours of the background: a grey scene gets a grey cover.
	const auto saturation = std::min(KStyle().saturation, 100);
	const auto key = std::pair(art.cacheKey(), int(cover.width()) * 1000 + saturation);
	if (_barCover.isNull() || _barCoverKey != key) {
		const auto ratio = style::DevicePixelRatio();
		const auto side = std::max(int(std::ceil(cover.width())), 4);
		auto image = QImage(QSize(side, side) * ratio, QImage::Format_ARGB32_Premultiplied);
		image.setDevicePixelRatio(ratio);
		image.fill(Qt::transparent);
		{
			auto q = QPainter(&image);
			auto hq = PainterHighQualityEnabler(q);
			const auto whole = QRectF(0., 0., side, side);
			auto path = QPainterPath();
			path.addRoundedRect(whole, side * 0.2, side * 0.2);
			q.setClipPath(path);
			if (art.isNull()) {
				paintGeneratedArt(q, whole);
			} else {
				DrawToFill(q, whole, art);
				auto grey = art.toImage().convertToFormat(QImage::Format_Grayscale8);
				grey.setDevicePixelRatio(1.);
				q.setOpacity(1. - saturation / 100.);
				DrawToFill(q, whole, Ui::PixmapFromImage(std::move(grey)));
			}
		}
		_barCover = Ui::PixmapFromImage(std::move(image));
		_barCoverKey = key;
	}
	p.drawPixmap(cover.topLeft(), _barCover);

	const auto left = cover.right() + 24. * s;
	const auto right = rect.right() - 26. * s;
	const auto bars = QRectF(right - 74. * s, rect.top() + 40. * s, 74. * s, 38. * s);
	const auto blink = 0.6 + 0.4 * std::sin(_lastTick / 400.);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), int(255 * blink)));
	p.drawEllipse(QPointF(left + 5. * s, rect.top() + 26. * s), 4.6 * s, 4.6 * s);
	auto label = makeFont(15. * s, QFont::Bold);
	label.setLetterSpacing(QFont::PercentageSpacing, 108.);
	p.setFont(label);
	p.setPen(QColor(255, 255, 255, 220));
	drawText(p, QPointF(left + 18. * s, rect.top() + 31. * s), Tr("СЕЙЧАС ИГРАЕТ", "NOW PLAYING"));

	const auto titleFont = makeFont(30. * s, QFont::Bold);
	const auto metrics = QFontMetricsF(titleFont);
	const auto title = metrics.elidedText(_title, Qt::ElideRight, bars.left() - left - 20. * s);
	const auto baseline = rect.top() + 66. * s;
	p.setFont(titleFont);
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(left, baseline), title);
	// The last word is underlined, like a signature.
	const auto space = title.lastIndexOf(QChar(' ')) + 1;
	const auto from = left + metrics.horizontalAdvance(title.left(space));
	p.fillRect(
		QRectF(from, baseline + 5. * s, metrics.horizontalAdvance(title.mid(space)), std::max(2.2 * s, 0.6)),
		accent);
	const auto artistFont = makeFont(20. * s);
	p.setFont(artistFont);
	p.setPen(QColor(255, 255, 255, 140));
	drawText(
		p,
		QPointF(left, rect.top() + 97. * s),
		QFontMetricsF(artistFont).elidedText(_artist, Qt::ElideRight, right - left));

	constexpr auto kBars = 7;
	const auto step = bars.width() / kBars;
	p.setPen(Qt::NoPen);
	p.setBrush(accent);
	for (auto i = 0; i != kBars; ++i) {
		const auto index = i * 3 + 1;
		const auto level = (index < int(_eqLevels.size())) ? double(_eqLevels[index]) : 0.1;
		const auto thick = step * 0.56;
		const auto height = std::max(bars.height() * std::min(level, 1.), thick);
		p.drawRoundedRect(
			QRectF(bars.left() + step * i, bars.center().y() - height / 2., thick, height),
			thick / 2.,
			thick / 2.);
	}
	const auto track = QRectF(left, rect.bottom() - 18. * s, right - left, std::max(3. * s, 0.8));
	p.fillRect(track, QColor(255, 255, 255, 46));
	p.fillRect(
		QRectF(track.topLeft(), QSizeF(track.width() * trackProgress(position), track.height())),
		accent);
}

bool LyricsWindow::bigWords() const {
	return (KStyle().lyricsMode == 1) && _data.synced && !_lines.empty();
}

void LyricsWindow::buildBigLine(int index) {
	_bigPrevious = std::exchange(_bigLine, BigLine{ .index = index });
	_bigSwitchedAt = crl::now();
	if (index < 0 || index >= int(_lines.size())) {
		return;
	}
	const auto rebuild = RebuildTimer(_stats.rebuild, _stats.rebuilds);
	const auto paper = OnPaper();
	auto words = _lines[index].words;
	if (paper) {
		for (auto &word : words) {
			word.text = word.text.toUpper();
		}
	}
	const auto area = _geometry.lyrics.size();
	auto font = _font;
	font.setWeight(QFont::Black);

	// A long line wraps, and shrinks until its rows fit the box.
	struct Place {
		double x = 0.;
		int row = 0;
	};
	auto places = std::vector<Place>();
	auto widths = std::vector<double>();
	auto rowHeight = 0.;
	auto size = _font.pixelSize() * 1.5;
	for (; ; size *= 0.88) {
		font.setPixelSize(std::max(int(std::round(size)), 4));
		const auto metrics = QFontMetricsF(font);
		const auto space = metrics.horizontalAdvance(QChar(' '));
		rowHeight = metrics.height() * 0.98;
		places.clear();
		widths.assign(1, 0.);
		auto fits = true;
		for (const auto &word : words) {
			const auto width = metrics.horizontalAdvance(word.text.trimmed());
			auto x = widths.back() ? (widths.back() + space) : 0.;
			if (x > 0. && x + width > area.width()) {
				widths.push_back(0.);
				x = 0.;
			}
			fits = fits && (x + width <= area.width());
			places.push_back({ x, int(widths.size()) - 1 });
			widths.back() = x + width;
		}
		if ((fits && widths.size() * rowHeight <= area.height()) || font.pixelSize() <= 12) {
			break;
		}
	}
	const auto metrics = QFontMetricsF(font);
	const auto top = (area.height() - widths.size() * rowHeight) / 2.;
	const auto ratio = style::DevicePixelRatio();
	const auto pad = std::max(int(std::ceil(rowHeight * 0.28)), 4);
	const auto color = LyricsColor();
	for (auto i = 0; i != int(words.size()); ++i) {
		const auto text = words[i].text.trimmed();
		if (text.isEmpty()) {
			continue;
		}
		const auto full = QSize(
			int(std::ceil(metrics.horizontalAdvance(text))) + 2 * pad,
			int(std::ceil(metrics.height())) + 2 * pad) * ratio;
		const auto empty = [&] {
			auto result = QImage(full, QImage::Format_ARGB32_Premultiplied);
			result.setDevicePixelRatio(ratio);
			result.fill(Qt::transparent);
			return result;
		};
		const auto baseline = QPointF(pad, pad + metrics.ascent());
		auto glyphs = empty();
		{
			auto q = QPainter(&glyphs);
			auto hq = PainterHighQualityEnabler(q);
			q.setFont(font);
			if (!paper && colored(_lines[index]) && _lines[index].look.has(i)) {
				q.setPen(QPen(KaraokeWordPainter::Gradient(_lines[index].look.effect, baseline, metrics.horizontalAdvance(text), font.pixelSize(), paper), 1.));
			} else {
				q.setPen(color);
			}
			q.drawText(baseline, text);
			// Light falls from above: the letters darken to the bottom.
			if (!paper) {
				auto shade = QLinearGradient(
					0.,
					baseline.y() - metrics.capHeight(),
					0.,
					baseline.y() + metrics.descent() * 0.4);
				shade.setColorAt(0., QColor(0, 0, 0, 0));
				shade.setColorAt(0.5, QColor(0, 0, 0, 14));
				shade.setColorAt(1., QColor(0, 0, 0, 96));
				q.setCompositionMode(QPainter::CompositionMode_SourceAtop);
				q.fillRect(QRectF(QPointF(), QSizeF(full) / ratio), shade);
			}
		}
		const auto blurred = [&](const QImage &from) {
			constexpr auto kDownscale = 3;
			auto small = from.scaled(
				std::max(1, full.width() / kDownscale),
				std::max(1, full.height() / kDownscale),
				Qt::IgnoreAspectRatio,
				Qt::SmoothTransformation);
			small.setDevicePixelRatio(1.);
			small = SafeBlur(std::move(small), std::max(int(rowHeight * ratio * 0.03), 1));
			auto result = small.scaled(full, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
			result.setDevicePixelRatio(ratio);
			return result;
		};
		const auto soft = blurred(glyphs);
		auto shadow = soft;
		{
			auto q = QPainter(&shadow);
			q.setCompositionMode(QPainter::CompositionMode_SourceIn);
			q.fillRect(QRectF(QPointF(), QSizeF(full) / ratio), QColor(0, 0, 0, 190));
		}
		auto sharp = empty();
		{
			auto q = QPainter(&sharp);
			if (!paper) {
				q.drawImage(QPointF(0., rowHeight * 0.03), shadow);
			}
			q.drawImage(QPointF(), glyphs);
		}
		const auto &place = places[i];
		const auto indent = KStyle().centered ? ((area.width() - widths[place.row]) / 2.) : 0.;
		_bigLine.words.push_back({
			.sharp = Ui::PixmapFromImage(std::move(sharp)),
			.soft = Ui::PixmapFromImage(QImage(soft)),
			.at = QPointF(indent + place.x - pad, top + place.row * rowHeight - pad),
			.start = words[i].startMs,
		});
	}
}

void LyricsWindow::paintBigWords(QPainter &p, std::int64_t position) {
	const auto &area = _geometry.lyrics;
	// The line changes a moment early, so its first word comes into focus in time.
	if (const auto index = activeIndex(position + kBigLeadMs); index != _bigLine.index) {
		buildBigLine(index);
	}
	const auto lift = _font.pixelSize() * 0.3;
	const auto opacity = p.opacity() * (1. - _interlude);
	const auto leaving = std::clamp((crl::now() - _bigSwitchedAt) / kBigSwitchMs, 0., 1.);
	const auto draw = [&](const QPixmap &pixmap, QPointF at, double shown) {
		if (shown > 0.01) {
			p.setOpacity(opacity * std::min(shown, 1.));
			p.drawPixmap(area.topLeft() + at, pixmap);
		}
	};
	p.save();
	if (leaving < 1.) {
		const auto up = QPointF(0., -2. * lift * leaving * leaving);
		for (const auto &word : _bigPrevious.words) {
			draw(word.sharp, word.at + up, 1. - Smooth(leaving * 2.));
			if (!_lowQuality) {
				draw(word.soft, word.at + up, 0.6 * (1. - leaving) * Smooth(leaving * 2.));
			}
		}
	} else if (!_bigPrevious.words.empty()) {
		_bigPrevious = BigLine();
	}
	const auto beat = 0.03 * double(pulse(position)) * Strength(Effect::WordPop);
	const auto smear = OnPaper() ? beatSmear(position) : 0.;
	for (const auto &word : _bigLine.words) {
		// A word shows up out of focus a moment before it is sung and is sharp right after.
		const auto enter = std::clamp((position - word.start + kBigLeadMs) / 460., 0., 1.);
		if (enter <= 0.) {
			continue;
		}
		const auto sharp = Smooth((enter - 0.35) / 0.65);
		const auto at = word.at + QPointF(0., lift * (1. - Smooth(enter)) - lift * beat * 4.);
		if (!_lowQuality && sharp < 1.) {
			draw(word.soft, at, 0.85 * Smooth(enter * 2.) * (1. - sharp));
		}
		if (smear > 0.04 && !_lowQuality) {
			// The beat drags the word out of focus along the fall of the drops.
			for (const auto side : { -1., 1. }) {
				draw(word.soft, at + QPointF(0.25, 0.6) * (side * lift * 0.5 * smear), 0.6 * smear * sharp);
			}
		}
		draw(word.sharp, at, sharp * (1. - 0.6 * smear));
	}
	p.restore();
	paintInterlude(p, area.center().y());
}

void LyricsWindow::paintLyrics(QPainter &p, std::int64_t position) {
	const auto &g = _geometry;
	const auto u = g.unit * 1.8;
	const auto area = g.lyrics;
	const auto labelPoint = QPointF(area.left(), area.top() - 12. * u);
	p.setFont(makeFont(10.5 * u, QFont::DemiBold));
	p.setPen(SceneInk(190));
	const auto label = Tr("Текст песни", "Lyrics");
	drawText(p, labelPoint, label);
	if (_data.synced) {
		const auto labelWidth = QFontMetricsF(makeFont(10.5 * u, QFont::DemiBold)).horizontalAdvance(label);
		const auto liveFont = makeFont(7. * u, QFont::Bold);
		auto live = _data.autoSynced ? Tr("АВТО", "AUTO") : u"LIVE"_q;
		if (_lyricsOffset) {
			live += QString::fromUtf8(" · ") + ((_lyricsOffset > 0) ? u"+"_q : QString::fromUtf8("−"))
				+ QString::number(std::abs(_lyricsOffset) / 1000., 'f', 1) + QString::fromUtf8(" с");
		}
		const auto liveRect = QRectF(
			labelPoint.x() + labelWidth + 6. * u,
			labelPoint.y() - 8. * u,
			QFontMetricsF(liveFont).horizontalAdvance(live) + 8. * u,
			11. * u);
		p.setPen(Qt::NoPen);
		p.setBrush(SceneInk(40));
		p.drawRoundedRect(liveRect, 3. * u, 3. * u);
		p.setFont(liveFont);
		p.setPen(SceneInk(210));
		drawText(p, liveRect, Qt::AlignCenter, live);
	}

	if (!_data.hasData) {
		p.setFont(makeFont(22. * u, QFont::Bold));
		p.setPen(SceneInk(120));
		drawText(p, 
			QRectF(area.left(), area.top() + 30. * u, area.width(), 120. * u),
			Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
			_loading
				? Tr("Ищем текст песни…", "Searching for lyrics…")
				: Tr("Текст для этого трека не найден", "No lyrics found for this track"));
		return;
	}

	const auto anchor = anchorY();
	// A low box chosen in the editor fades over a part of its own height.
	const auto topFade = std::min(60. * u, area.height() * 0.25);
	const auto bottomFade = std::min(140. * u, area.height() * 0.3);
	const auto focus = WhiteSettings::getInstance().musicLyricsBlur() ? Strength(Effect::SoftFocus) : 0.;
	const auto popStrength = Strength(Effect::WordPop);
	p.save();
	p.setClipRect(QRectF(area.left() - 40. * u, area.top() - 4. * u, area.width() + 80. * u, area.height() + 4. * u));
	for (auto i = 0; i != int(_lines.size()); ++i) {
		const auto &line = _lines[i];
		const auto y = anchor + lineTop(i) - _scroll;
		if (y + line.height < area.top() - 10. || y > area.bottom()) {
			continue;
		}
		const auto distance = (_active >= 0) ? std::abs(i - _active) : (i + 1);
		const auto past = (_active >= 0) && (i < _active);
		auto opacity = past
			? 0.32
			: (distance <= 1) ? 0.55 : (distance == 2) ? 0.45 : 0.36;
		const auto fade = std::clamp((y + line.height - area.top()) / topFade, 0., 1.)
			* std::clamp((area.bottom() - y) / bottomFade, 0., 1.);
		if (i == _hoveredLine && _data.synced) {
			opacity = std::min(1., opacity + 0.2);
		}
		const auto emphasis = _emphasis[i];
		// Energetic tracks make the sung line bounce on the kick; calm ones keep it still.
		const auto drive = std::clamp((_energySmooth - 0.3) / 0.4, 0., 1.) * emphasis;
		const auto kick = double(pulse(position)) * drive * popStrength;
		const auto scale = kInactiveScale + (1. - kInactiveScale) * emphasis + 0.035 * kick;
		const auto origin = QPointF(area.left(), y - _rowHeight * 0.06 * kick);
		p.save();
		if (scale != 1.) {
			p.translate(origin);
			p.scale(scale, scale);
			p.translate(-origin);
		}
		if (emphasis < 0.99) {
			// A sung line leaves with the colours it got, the next ones wait without them.
			const auto sung = (past || !_data.synced) && colored(line);
			ensureCache(i, sung);
			const auto &sharp = sung ? line.sungSharp : line.sharp;
			const auto &blurred = sung ? line.sungBlurred : line.blurred;
			const auto ratio = style::DevicePixelRatio();
			const auto pad = (sharp.width() / double(ratio) - area.width()) / 2.;
			const auto at = QPointF(area.left() - pad, y - pad).toPoint();
			// Only the sung line is sharp; its neighbours sit behind a soft focus as in the reference.
			const auto blur = std::min(1., focus * (past
				? std::clamp(0.55 * distance, 0., 1.)
				: std::clamp(0.45 + (distance - 1) * 0.35, 0., 1.))) * (1. - emphasis);
			const auto base = opacity * (1. - emphasis) * std::clamp((area.bottom() - y) / bottomFade, 0., 1.);
			// A line leaves through the top edge strip by strip, so its letters melt instead of being cut.
			const auto draw = [&](const QPixmap &pixmap, double shown) {
				const auto size = pixmap.size() / ratio;
				const auto strip = std::max(int(topFade / kFadeStrips), 1);
				for (auto from = 0; from < size.height();) {
					const auto top = at.y() + from;
					const auto melting = (top < area.top() + topFade);
					const auto height = melting ? std::min(strip, size.height() - from) : (size.height() - from);
					const auto part = melting ? std::clamp((top + height / 2. - area.top()) / topFade, 0., 1.) : 1.;
					if (part > 0.) {
						p.setOpacity(shown * part);
						p.drawPixmap(QPoint(at.x(), top), pixmap, QRect(0, from * ratio, size.width() * ratio, height * ratio));
					}
					from += height;
				}
			};
			if (_lowQuality) {
				draw(sharp, base * (1. - blur * 0.55));
			} else if (blur < 0.99) {
				draw(sharp, base * (1. - blur));
			}
			if (!_lowQuality && blur > 0.01) {
				draw(blurred, base * blur);
			}
		}
		if (emphasis > 0.01) {
			p.setOpacity(fade * emphasis);
			paintActiveLine(p, i, origin, emphasis, position);
			if (!line.translationHtml.isEmpty()) {
				if (line.translation.isNull()) {
					ensureCache(i, false);
				}
				const auto s = _geometry.unit;
				const auto chipFont = makeFont(_translationChip * 0.62, QFont::Bold);
				const auto label = QString::fromUtf8("文A  ") + translationTarget().toUpper() + Tr(" · ПЕРЕВОД", " · TRANSLATION");
				const auto chipWidth = QFontMetricsF(chipFont).horizontalAdvance(label) + 18. * s;
				const auto chip = QRectF(
					origin.x() + (KStyle().centered ? (area.width() - chipWidth) / 2. : 0.),
					origin.y() + line.translationTop,
					chipWidth,
					_translationChip);
				p.setPen(Qt::NoPen);
				p.setBrush(SceneInk(36));
				p.drawRoundedRect(chip, 6. * s, 6. * s);
				p.setFont(chipFont);
				p.setPen(SceneInk(200));
				drawText(p, chip, Qt::AlignCenter, label);
				p.setOpacity(fade * Smooth(emphasis));
				p.drawPixmap(QPointF(origin.x(), origin.y() + line.translationTextTop).toPoint(), line.translation);
			}
		}
		p.restore();
	}
	if (_interludeNext >= 0 && _interludeNext < int(_lines.size())) {
		const auto space = _rowHeight * (kLineGap + kInterludeRoom * _interlude);
		paintInterlude(p, anchor + lineTop(_interludeNext) - _scroll - space / 2.);
	}
	p.restore();
	p.setOpacity(1.);
}

void LyricsWindow::detectTheme() {
	static const auto weights = std::map<int, std::pair<Theme, double>>{
		{ Words::kHealth, { Theme::Health, 1.3 } },
		{ Words::kLove, { Theme::Love, 1. } },
		{ Words::kNight, { Theme::Night, 1. } },
		{ Words::kSleep, { Theme::Night, 1. } },
		{ Words::kMoon, { Theme::Night, 1. } },
		{ Words::kRain, { Theme::Rain, 1. } },
		{ Words::kSnow, { Theme::Rain, 1. } },
		{ Words::kFire, { Theme::Fire, 1. } },
		{ Words::kTears, { Theme::Sad, 1. } },
		{ Words::kAlone, { Theme::Sad, 1. } },
		{ Words::kTired, { Theme::Sad, 1. } },
		{ Words::kDark, { Theme::Dark, 1. } },
		{ Words::kGrave, { Theme::Dark, 1. } },
		{ Words::kMoney, { Theme::Gold, 1. } },
		{ Words::kSun, { Theme::Calm, 1. } },
		{ Words::kSea, { Theme::Calm, 1. } },
		{ Words::kMorning, { Theme::Calm, 1. } },
	};
	auto scores = std::map<Theme, double>();
	for (const auto &line : _data.lines) {
		for (const auto category : LineCategories(line.text.split(QChar(u' '), Qt::SkipEmptyParts))) {
			if (const auto i = weights.find(category); i != weights.end()) {
				scores[i->second.first] += i->second.second;
			}
		}
	}
	auto snowy = 0;
	for (const auto &line : _data.lines) {
		for (const auto category : LineCategories(line.text.split(QChar(u' '), Qt::SkipEmptyParts))) {
			snowy += (category == Words::kSnow) ? 1 : (category == Words::kRain) ? -1 : 0;
		}
	}
	_theme = Theme::Default;
	auto best = 2.9;
	for (const auto &[theme, score] : scores) {
		if (score > best) {
			best = score;
			_theme = theme;
		}
	}
	_snowy = (_theme == Theme::Rain) && (snowy > 0);
	switch (_theme) {
	case Theme::Health:
		_leftWidget = Widget::Pulse;
		_rightWidget = Widget::Pills;
		break;
	case Theme::Love:
		_leftWidget = Widget::Pulse;
		_rightWidget = Widget::Messages;
		break;
	case Theme::Night:
		_leftWidget = Widget::Sleep;
		_rightWidget = Widget::Pulse;
		break;
	case Theme::Rain:
		_leftWidget = Widget::Weather;
		_rightWidget = Widget::Pulse;
		break;
	default:
		_leftWidget = Widget::Pulse;
		_rightWidget = Widget::Clock;
		break;
	}
	_wideWidget = Widget::Lines;
}

QString LyricsWindow::chorusLine(std::int64_t start) const {
	if (!_data.synced) {
		return QString();
	}
	const auto index = Lyrics::ActiveLineIndex(_data, start + 50);
	return (index >= 0) ? _data.lines[index].text : QString();
}

void LyricsWindow::paintWidget(
		QPainter &p,
		Widget kind,
		const QRectF &rect,
		std::int64_t position) {
	if (rect.isEmpty()) {
		return;
	}
	switch (kind) {
	case Widget::Pulse: paintPulseWidget(p, rect, position); break;
	case Widget::Lines: paintLinesWidget(p, rect, position); break;
	case Widget::Pills: paintPillsWidget(p, rect, position); break;
	case Widget::Messages: paintMessagesWidget(p, rect, position); break;
	case Widget::Weather: paintWeatherWidget(p, rect, position); break;
	case Widget::Sleep: paintSleepWidget(p, rect, position); break;
	case Widget::Radar: paintRadarWidget(p, rect, position); break;
	case Widget::Clock: paintClockWidget(p, rect, position); break;
	case Widget::Friends: paintFriendsWidget(p, rect, position); break;
	case Widget::Battery: paintBatteryWidget(p, rect, position); break;
	case Widget::Paleness: paintPalenessWidget(p, rect, position); break;
	case Widget::Emblem: paintEmblemWidget(p, rect, position); break;
	case Widget::FaceId: paintFaceWidget(p, rect, position); break;
	case Widget::Recorder: paintRecorderWidget(p, rect, position); break;
	case Widget::Ring: paintRingWidget(p, rect, position); break;
	case Widget::Spectrum: paintSpectrumWidget(p, rect, position); break;
	case Widget::Rhythm: paintRhythmWidget(p, rect, position); break;
	case Widget::Rings: paintRingsWidget(p, rect, position); break;
	case Widget::ScreenTime: paintScreenTimeWidget(p, rect, position); break;
	case Widget::Target: paintTargetWidget(p, rect, position); break;
	case Widget::Block: paintBlockWidget(p, rect, position); break;
	case Widget::Counter: paintCounterWidget(p, rect, position); break;
	case Widget::Route: paintRouteWidget(p, rect, position); break;
	case Widget::Infinity: paintInfinityWidget(p, rect, position); break;
	case Widget::StoppedClock: paintStoppedClockWidget(p, rect, position); break;
	case Widget::Alarm: paintAlarmWidget(p, rect, position); break;
	case Widget::Reminders: paintRemindersWidget(p, rect, position); break;
	case Widget::Geo: paintGeoWidget(p, rect, position); break;
	case Widget::Compass: paintCompassWidget(p, rect, position); break;
	case Widget::Search: paintSearchWidget(p, rect, position); break;
	case Widget::MissedList: paintMissedListWidget(p, rect, position); break;
	case Widget::Phone: paintPhoneWidget(p, rect, position); break;
	case Widget::Steps: paintStepsWidget(p, rect, position); break;
	case Widget::Dots: paintDotsWidget(p, rect, position); break;
	case Widget::Stopwatch: paintStopwatchWidget(p, rect, position); break;
	case Widget::Calendar: paintCalendarWidget(p, rect, position); break;
	case Widget::Wallet: paintWalletWidget(p, rect, position); break;
	case Widget::Speed: paintSpeedWidget(p, rect, position); break;
	case Widget::Moon: paintMoonWidget(p, rect, position); break;
	case Widget::Heat: paintHeatWidget(p, rect, position); break;
	case Widget::Lock: paintLockWidget(p, rect, position); break;
	case Widget::Note: paintNoteWidget(p, rect, position); break;
	case Widget::None: break;
	}
}

void LyricsWindow::paintWidgetHeader(
		QPainter &p,
		const QRectF &rect,
		KaraokeIcon icon,
		QColor color,
		const QString &title,
		const QString &corner) const {
	const auto s = _geometry.unit;
	const auto baseline = rect.top() + 44. * s;
	const auto badge = QRectF(rect.left() + 20. * s, rect.top() + 20.5 * s, 32. * s, 32. * s);
	auto fill = QLinearGradient(badge.topLeft(), badge.bottomLeft());
	fill.setColorAt(0., Mix(color, QColor(255, 255, 255), 0.18));
	fill.setColorAt(1., Mix(color, QColor(0, 0, 0), 0.16));
	p.setPen(Qt::NoPen);
	p.setBrush(fill);
	p.drawRoundedRect(badge, 10. * s, 10. * s);
	PaintKaraokeIcon(p, icon, badge.marginsRemoved(QMarginsF(6. * s, 6. * s, 6. * s, 6. * s)), QColor(255, 255, 255));
	auto right = rect.right() - 24. * s;
	if (!corner.isEmpty()) {
		const auto font = makeFont(16. * s, QFont::DemiBold);
		p.setFont(font);
		p.setPen(QColor(255, 255, 255, 150));
		right -= QFontMetricsF(font).horizontalAdvance(corner);
		drawText(p, QPointF(right, baseline), corner);
		right -= 10. * s;
	}
	const auto left = badge.right() + 11. * s;
	const auto font = makeFont(20. * s, QFont::DemiBold);
	p.setFont(font);
	p.setPen(QColor(255, 255, 255, 240));
	drawText(p, QPointF(left, baseline), QFontMetrics(font).elidedText(title, Qt::ElideRight, int(right - left)));
}

void LyricsWindow::paintPillsWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto u = _geometry.unit * 2.;
	paintGlass(p, rect, position);
	const auto pad = 12. * u;
	const auto duration = std::max<std::int64_t>(_duration, 1);
	const auto chorus = (_analysis && !_analysis->chorus.empty()) ? _analysis->chorus.front().startMs : -1;
	const auto base = (chorus > 8000) ? chorus : duration / 2;
	struct Dose {
		QString name;
		const char *time;
		std::int64_t at;
	};
	const auto doses = std::array<Dose, 3>{ {
		{ Tr("Утро", "Morning"), "09:00", base / 4 },
		{ Tr("День", "Day"), "14:00", base / 2 },
		{ Tr("Вечер", "Evening"), "21:00", base * 85 / 100 },
	} };
	const auto taken = pillsTaken(position);
	paintWidgetHeader(
		p,
		rect,
		KaraokeIcon::Pill,
		QColor(245, 80, 90),
		Tr("Лекарства", "Medications"),
		QString::number(taken) + Tr(" из 3", " of 3"));
	const auto footer = 22. * u;
	const auto listTop = rect.top() + 31. * u;
	const auto rowHeight = std::min(30. * u, (rect.bottom() - pad - footer - 4. * u - listTop) / 3.);
	for (auto i = 0; i != 3; ++i) {
		const auto y = listTop + rowHeight * i;
		const auto icon = QRectF(rect.left() + pad, y + rowHeight / 2. - 8. * u, 16. * u, 16. * u);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, 34));
		p.drawEllipse(icon);
		PaintKaraokeIcon(p, KaraokeIcon::Pill, icon.marginsRemoved(QMarginsF(3. * u, 3. * u, 3. * u, 3. * u)), QColor(255, 255, 255, 230));
		const auto textLeft = icon.right() + 7. * u;
		p.setFont(makeFont(9.5 * u, QFont::DemiBold));
		p.setPen(QColor(255, 255, 255, 230));
		drawText(p, QPointF(textLeft, y + rowHeight * 0.48), doses[i].name);
		p.setFont(makeFont(7.5 * u));
		p.setPen(QColor(255, 255, 255, 165));
		drawText(p, QPointF(textLeft, y + rowHeight * 0.86), QString::fromUtf8(doses[i].time));
		const auto mark = QRectF(rect.right() - pad - 14. * u, y + rowHeight / 2. - 7. * u, 14. * u, 14. * u);
		const auto age = std::clamp((position - doses[i].at) / 260., 0., 1.);
		if (position >= doses[i].at) {
			const auto pop = 0.7 + 0.3 * Smooth(age) + 0.12 * std::sin(age * kPi);
			const auto scaled = QRectF(mark.center() - QPointF(mark.width() * pop / 2., mark.height() * pop / 2.), mark.size() * pop);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, 235));
			p.drawEllipse(scaled);
			auto check = QPainterPath();
			check.moveTo(scaled.left() + scaled.width() * 0.28, scaled.top() + scaled.height() * 0.52);
			check.lineTo(scaled.left() + scaled.width() * 0.45, scaled.top() + scaled.height() * 0.68);
			check.lineTo(scaled.left() + scaled.width() * 0.74, scaled.top() + scaled.height() * 0.36);
			p.setPen(QPen(QColor(25, 25, 30), 1.6 * u, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			p.setBrush(Qt::NoBrush);
			p.drawPath(check);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, 34));
			p.drawEllipse(mark);
		}
	}
	const auto pill = QRectF(rect.left() + pad, rect.bottom() - pad - footer, rect.width() - 2 * pad, footer);
	const auto failed = (taken == 3) && (inChorus(position) || alarm() || _redBoost > 0.35);
	p.setPen(Qt::NoPen);
	p.setBrush(failed ? QColor(225, 30, 48) : QColor(255, 255, 255, 34));
	p.drawRoundedRect(pill, pill.height() / 2., pill.height() / 2.);
	p.setFont(makeFont(8.5 * u, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255, failed ? 255 : 190));
	drawText(p, 
		pill,
		Qt::AlignCenter,
		failed
			? Tr("Не помогают", "Do not help")
			: (taken == 3)
			? Tr("Эффект: проверяется…", "Effect: checking…")
			: Tr("Эффект: ожидание…", "Effect: waiting…"));
}

void LyricsWindow::paintMessagesWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Message, QColor(64, 190, 100), Tr("Сообщения", "Messages"), QString());
	const auto count = int(_data.lines.size());
	const auto active = !count ? -1 : _data.synced ? std::max(0, Lyrics::ActiveLineIndex(_data, position)) : 0;
	const auto text = (active >= 0) ? _data.lines[active].text : _title;
	const auto age = (active >= 0 && _data.synced) ? std::max(0., (position - _data.lines[active].ms) / 1000.) : 1.;
	const auto typing = (active >= 0) && _data.synced && (position < _data.lines[active].endMs);
	const auto font = makeFont(17. * s, QFont::DemiBold);
	const auto metrics = QFontMetricsF(font);
	const auto limit = rect.width() - 100. * s;
	// A chat: the two lines before are already sent, the sung one is being answered.
	auto top = rect.top() + 70. * s;
	for (auto i = std::max(0, active - 2); i < active; ++i) {
		const auto own = !((active - i) % 2);
		const auto past = QFontMetrics(font).elidedText(_data.lines[i].text, Qt::ElideRight, int(limit));
		const auto width = metrics.horizontalAdvance(past) + 30. * s;
		const auto bubble = QRectF(own ? (rect.right() - 20. * s - width) : (rect.left() + 20. * s), top, width, 38. * s);
		p.setPen(Qt::NoPen);
		p.setBrush(own ? QColor(60, 136, 250, 150) : QColor(255, 255, 255, 42));
		p.drawRoundedRect(bubble, 17. * s, 17. * s);
		p.setFont(font);
		p.setPen(QColor(255, 255, 255, 205));
		drawText(p, bubble, Qt::AlignCenter, past);
		top = bubble.bottom() + 9. * s;
	}
	const auto room = rect.bottom() - 50. * s - top - 20. * s;
	auto shown = text;
	auto size = metrics.boundingRect(QRectF(0., 0., limit, 1000.), Qt::TextWordWrap, shown).size();
	while (shown.size() > 4 && size.height() > room) {
		shown = shown.left(shown.size() - 4).trimmed() + QString::fromUtf8("…");
		size = metrics.boundingRect(QRectF(0., 0., limit, 1000.), Qt::TextWordWrap, shown).size();
	}
	const auto width = std::ceil(size.width()) + 32. * s;
	const auto bubble = QRectF(rect.right() - 20. * s - width, top, width, size.height() + 20. * s);
	const auto pop = std::min(1.04, 1. - std::exp(-9. * age) * std::cos(10. * age));
	p.save();
	p.translate(bubble.bottomRight());
	p.scale(0.9 + 0.1 * pop, 0.9 + 0.1 * pop);
	p.translate(-bubble.bottomRight());
	auto fill = QLinearGradient(bubble.topLeft(), bubble.bottomLeft());
	fill.setColorAt(0., QColor(82, 160, 255));
	fill.setColorAt(1., QColor(40, 116, 246));
	p.setPen(Qt::NoPen);
	p.setBrush(fill);
	p.drawRoundedRect(bubble, 17. * s, 17. * s);
	p.setFont(font);
	p.setPen(QColor(255, 255, 255));
	drawText(p, bubble.adjusted(16. * s, 0., -12. * s, 0.), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap, shown);
	p.restore();
	auto left = rect.left() + 24. * s;
	if (typing) {
		p.setPen(Qt::NoPen);
		for (auto k = 0; k != 3; ++k) {
			const auto bounce = 0.5 + 0.5 * std::sin(crl::now() / 170. - k * 0.9);
			p.setBrush(QColor(255, 255, 255, int(90 + 150 * bounce)));
			p.drawEllipse(QPointF(left + 4. * s + k * 13. * s, rect.bottom() - 27. * s - 3. * s * bounce), 4. * s, 4. * s);
		}
		left += 46. * s;
	}
	p.setFont(makeFont(15. * s));
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p, QPointF(left, rect.bottom() - 22. * s), typing ? Tr("печатает", "typing") : Tr("доставлено", "delivered"));
}

void LyricsWindow::paintWeatherWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	// The song is about snow while it is +5 outside: the card shows the weather that is sung.
	const auto sung = (_sceneCategory == Words::kSnow) || (_sceneCategory == Words::kRain) || (_sceneCategory == Words::kSun);
	const auto real = _weather.ok && !sung;
	const auto sky = real
		? Weather::SkyOf(_weather.code)
		: (_sceneCategory == Words::kSun)
		? Weather::Sky::Clear
		: (_sceneCategory == Words::kSnow || (!sung && _bluePalette))
		? Weather::Sky::Snow
		: Weather::Sky::Rain;
	const auto snowy = (sky == Weather::Sky::Snow);
	const auto clear = (sky == Weather::Sky::Clear);
	const auto energy = (_analysis && _analysis->ok) ? _analysis->energyAt(position) : 0.4f;
	const auto storm = real
		? (sky == Weather::Sky::Storm || _weather.code == 65 || _weather.code == 82 || _weather.code == 75)
		: (inChorus(position) || pulse(position) > 0.6f);
	auto path = QPainterPath();
	path.addRoundedRect(rect, KStyle().glassRadius * s, KStyle().glassRadius * s);
	p.save();
	p.setClipPath(path);
	const auto falling = snowy || sky == Weather::Sky::Rain || sky == Weather::Sky::Storm;
	const auto drops = !falling ? 0 : storm ? 28 : 16;
	for (auto i = 0; i != drops; ++i) {
		const auto speed = (snowy ? 0.18 : 0.6) + (snowy ? 0.15 : 0.6) * Hash01(i, 42, 2);
		const auto y = std::fmod(Hash01(i, 43, 2) + crl::now() / 1000. * speed, 1.);
		const auto x = Hash01(i, 44, 2) + (snowy ? 0.02 * std::sin(crl::now() / 700. + i) : 0.);
		const auto at = QPointF(rect.left() + rect.width() * x, rect.top() + rect.height() * y);
		if (snowy) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, 120));
			p.drawEllipse(at, 1.8 * s, 1.8 * s);
		} else {
			p.setPen(QPen(QColor(190, 210, 255, storm ? 80 : 50), 1.4 * s, Qt::SolidLine, Qt::RoundCap));
			p.drawLine(at, at + QPointF(-2. * s, 10. * s));
		}
	}
	p.restore();
	const auto iconOf = [](Weather::Sky sky, bool day) {
		switch (sky) {
		case Weather::Sky::Snow: return KaraokeIcon::Snow;
		case Weather::Sky::Rain:
		case Weather::Sky::Storm: return KaraokeIcon::Rain;
		case Weather::Sky::Clear: return day ? KaraokeIcon::Sun : KaraokeIcon::Moon;
		default: return KaraokeIcon::Cloud;
		}
	};
	const auto day = !real || _weather.day;
	const auto tint = [](KaraokeIcon icon) {
		return (icon == KaraokeIcon::Sun) ? QColor(255, 214, 100) : QColor(255, 255, 255);
	};
	const auto icon = iconOf(sky, day);
	paintWidgetHeader(
		p,
		rect,
		icon,
		clear && day ? QColor(255, 176, 50) : QColor(70, 150, 255),
		Tr("Погода", "Weather"),
		real ? QFontMetrics(makeFont(16. * s)).elidedText(_weather.city, Qt::ElideRight, int(rect.width() * 0.4)) : Tr("в песне", "in the song"));
	PaintKaraokeIcon(p, icon, QRectF(rect.right() - 98. * s, rect.top() + 72. * s, 72. * s, 72. * s), tint(icon));
	const auto progress = sceneProgress(position, 4000);
	const auto temperature = snowy
		? -int(std::round(9. + 3. * progress + (storm ? 2. : 0.)))
		: clear
		? int(std::round(24. + 4. * progress))
		: int(std::round(9. - 6. * energy - (storm ? 3. : 0.)));
	const auto shownTemperature = real ? int(std::lround(_weather.temperature)) : temperature;
	p.setFont(makeFont(58. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(rect.left() + 22. * s, rect.top() + 124. * s), Weather::FormatDegrees(shownTemperature));
	p.setFont(makeFont(18. * s, QFont::DemiBold));
	drawText(p,
		QPointF(rect.left() + 24. * s, rect.top() + 160. * s),
		real
			? Weather::Describe(_weather.code)
			: snowy
			? Tr("Снегопад", "Snowfall")
			: clear
			? Tr("Солнечно", "Sunny")
			: storm
			? Tr("Ливень", "Heavy rain")
			: Tr("Дождь", "Rain"));
	const auto feels = real ? int(std::lround(_weather.feels)) : (temperature + (snowy ? -6 : clear ? 2 : -4));
	p.setFont(makeFont(15. * s));
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p,
		QPointF(rect.left() + 24. * s, rect.top() + 184. * s),
		Tr("Ощущается как ", "Feels like ") + Weather::FormatDegrees(feels));
	const auto hour = QTime::currentTime().hour();
	const auto columns = 5;
	const auto cell = (rect.width() - 40. * s) / columns;
	for (auto k = 0; k != columns; ++k) {
		const auto x = rect.left() + 20. * s + cell * k;
		const auto realHour = (real && k < int(_weather.hours.size())) ? &_weather.hours[k] : nullptr;
		const auto at = realHour ? realHour->hour : ((hour + k) % 24);
		const auto label = (k == 0) ? Tr("Сейчас", "Now") : QString::number(at).rightJustified(2, QChar(u'0'));
		const auto value = realHour ? int(std::lround(realHour->temperature)) : (temperature - (k + 1) / 2);
		const auto hourIcon = iconOf(realHour ? Weather::SkyOf(realHour->code) : sky, real ? (at >= 7 && at < 21) : true);
		p.setFont(makeFont(13. * s));
		p.setPen(QColor(255, 255, 255, 150));
		drawText(p, QRectF(x, rect.bottom() - 100. * s, cell, 18. * s), Qt::AlignCenter, label);
		PaintKaraokeIcon(p, hourIcon, QRectF(x + cell / 2. - 11. * s, rect.bottom() - 76. * s, 22. * s, 22. * s), tint(hourIcon));
		p.setFont(makeFont(15. * s, QFont::DemiBold));
		p.setPen(QColor(255, 255, 255, 230));
		drawText(p, QRectF(x, rect.bottom() - 46. * s, cell, 20. * s), Qt::AlignCenter, Weather::FormatDegrees(value));
	}
}

void LyricsWindow::paintSleepWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto u = _geometry.unit * 2.;
	paintGlass(p, rect, position);
	const auto pad = 12. * u;
	const auto now = QTime::currentTime();
	const auto late = (now.hour() < 6);
	const auto soon = (now.hour() >= 21);
	paintWidgetHeader(p, rect, KaraokeIcon::Bed, QColor(90, 90, 210), Tr("Сон", "Sleep"), Tr("сейчас", "now"));
	auto wake = now.secsTo(QTime(7, 0));
	if (wake < 0) {
		wake += 24 * 3600;
	}
	const auto left = QString::number(wake / 3600) + Tr(" ч ", " h ") + QString::number((wake % 3600) / 60) + Tr(" м", " m");
	const auto big = makeFont(std::min(28. * u, rect.height() * 0.2), QFont::Bold);
	const auto numberY = rect.top() + pad + 20. * u + QFontMetricsF(big).ascent();
	p.setFont(big);
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(rect.left() + pad, numberY), left);
	p.setFont(makeFont(9.5 * u, QFont::DemiBold));
	p.setPen(QColor(200, 188, 255));
	drawText(p, QPointF(rect.left() + pad, numberY + 16. * u), Tr("до подъёма", "until wake-up"));

	const auto footer = 17. * u;
	const auto chart = QRectF(rect.left() + pad, numberY + 24. * u, rect.width() - 2 * pad, rect.bottom() - pad - footer - numberY - 28. * u);
	if (chart.height() > 8.) {
		const auto bars = 14;
		const auto progress = (_duration > 0) ? std::clamp(double(position) / _duration, 0., 1.) : 0.;
		const auto current = std::min(bars - 1, int(progress * bars));
		const auto seed = std::uint32_t(qHash(_title));
		const auto barWidth = chart.width() / bars * 0.62;
		p.setPen(Qt::NoPen);
		for (auto i = 0; i != bars; ++i) {
			auto level = 0.25 + 0.75 * Hash01(seed, std::uint32_t(i), 31);
			if (i == current) {
				level = std::min(1., level * (0.8 + 0.6 * pulse(position)));
			}
			const auto h = chart.height() * level;
			const auto x = chart.left() + chart.width() * i / bars;
			p.setBrush((i < current)
				? QColor(175, 160, 255, 210)
				: (i == current)
				? QColor(255, 255, 255)
				: QColor(255, 255, 255, 40));
			p.drawRoundedRect(QRectF(x, chart.bottom() - h, barWidth, h), barWidth / 2., barWidth / 2.);
		}
	}
	p.setFont(makeFont(7.5 * u));
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p, 
		QPointF(rect.left() + pad, rect.bottom() - 11. * u),
		late ? Tr("не спится", "still awake") : soon ? Tr("скоро спать", "bedtime soon") : Tr("будильник на 07:00", "alarm at 07:00"));
}

void LyricsWindow::paintArt(QPainter &p, const QRectF &rect, double zoom, QPointF drift) const {
	if (!_art.isNull()) {
		DrawToFill(p, rect.translated(drift), _art, zoom);
	} else {
		paintGeneratedArt(p, rect);
	}
}

void LyricsWindow::paintGeneratedArt(QPainter &p, const QRectF &rect) const {
	// WHY: drawn only without a cover, so the card follows the scene tone.
	const auto accent = _tone.isValid()
		? _tone
		: _accent.isValid()
		? _accent
		: QColor(110, 80, 220);
	auto background = QLinearGradient(rect.topLeft(), rect.bottomRight());
	background.setColorAt(0., Mix(accent, QColor(0, 0, 0), 0.35));
	background.setColorAt(1., QColor(12, 12, 16));
	p.fillRect(rect, background);
	const auto radius = std::min(rect.height() * 0.42, rect.width() * 0.32);
	if (radius < 6.) {
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, 60));
		p.drawEllipse(rect.center(), rect.width() * 0.3, rect.width() * 0.3);
		return;
	}
	const auto center = QPointF(rect.right() - radius * 1.15, rect.center().y());
	const auto angle = _playing ? std::fmod(crl::now() / 1000. * 200., 360.) : 0.;
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(8, 8, 10));
	p.drawEllipse(center, radius, radius);
	p.setBrush(Qt::NoBrush);
	for (auto k = 0; k != 7; ++k) {
		const auto r = radius * (0.48 + 0.07 * k);
		p.setPen(QPen(QColor(255, 255, 255, 14 + (k % 2) * 8), 1.));
		p.drawEllipse(center, r, r);
	}
	p.save();
	p.translate(center);
	p.rotate(angle);
	auto shine = QConicalGradient(QPointF(), 0.);
	shine.setColorAt(0., QColor(255, 255, 255, 0));
	shine.setColorAt(0.08, QColor(255, 255, 255, 40));
	shine.setColorAt(0.16, QColor(255, 255, 255, 0));
	shine.setColorAt(0.5, QColor(255, 255, 255, 0));
	shine.setColorAt(0.58, QColor(255, 255, 255, 30));
	shine.setColorAt(0.66, QColor(255, 255, 255, 0));
	p.setPen(Qt::NoPen);
	p.setBrush(shine);
	p.drawEllipse(QPointF(), radius, radius);
	p.setBrush(accent);
	p.drawEllipse(QPointF(), radius * 0.33, radius * 0.33);
	p.setFont(makeFont(radius * 0.26, QFont::Black));
	p.setPen(QColor(255, 255, 255, 230));
	const auto initial = _title.isEmpty() ? QString::fromUtf8("♫") : _title.left(1).toUpper();
	drawText(p, QRectF(-radius * 0.33, -radius * 0.33, radius * 0.66, radius * 0.66), Qt::AlignCenter, initial);
	p.setBrush(QColor(10, 10, 12));
	p.setPen(Qt::NoPen);
	p.drawEllipse(QPointF(), radius * 0.04, radius * 0.04);
	p.restore();
	if (rect.width() > radius * 3.) {
		const auto title = makeFont(std::min(rect.height() * 0.16, 28. * _geometry.unit), QFont::Black);
		p.setFont(title);
		p.setPen(QColor(255, 255, 255, 230));
		const auto textRect = QRectF(rect.left() + 16. * _geometry.unit, rect.top() + rect.height() * 0.3, center.x() - radius - rect.left() - 24. * _geometry.unit, rect.height() * 0.45);
		drawText(p, textRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap, _title);
	}
}


void LyricsWindow::paintStatusBar(QPainter &p) {
	const auto s = _geometry.unit;
	const auto &area = _geometry.statusBar;
	const auto baseline = area.top() + 28. * s;
	const auto now = QDateTime::currentDateTime();
	const auto timeFont = makeFont(27. * s, QFont::DemiBold);
	p.setFont(timeFont);
	p.setPen(SceneInk(215));
	const auto time = now.toString(u"H:mm"_q);
	drawText(p, QPointF(area.left(), baseline), time);
	const auto dateFont = makeFont(22. * s);
	p.setFont(dateFont);
	p.setPen(SceneInk(120));
	static const auto locale = QLocale(QLocale::Russian);
	auto date = locale.toString(now.date(), u"ddd d MMM"_q);
	date.remove(QChar(u'.'));
	if (!date.isEmpty()) {
		date[0] = date[0].toUpper();
	}
	const auto dateX = area.left() + QFontMetricsF(timeFont).horizontalAdvance(time) + 18. * s;
	drawText(p, QPointF(dateX, baseline), date);
	const auto moonX = dateX + QFontMetricsF(dateFont).horizontalAdvance(date) + 16. * s;
	drawText(p, QPointF(moonX, baseline), QString::fromUtf8("☾"));

	const auto right = area.right();
	const auto battery = QRectF(right - 44. * s, baseline - 19. * s, 40. * s, 19. * s);
	p.setPen(QPen(SceneInk(150), 1.6 * s));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(battery, 5. * s, 5. * s);
	p.setPen(Qt::NoPen);
	p.setBrush(SceneInk(200));
	p.drawRoundedRect(battery.marginsRemoved(QMarginsF(3. * s, 3. * s, 13. * s, 3. * s)), 3. * s, 3. * s);
	p.drawRoundedRect(QRectF(battery.right() + 2. * s, battery.center().y() - 3.5 * s, 2.5 * s, 7. * s), 1. * s, 1. * s);
	const auto wifi = QPointF(battery.left() - 30. * s, baseline - 3. * s);
	p.setBrush(Qt::NoBrush);
	for (auto k = 0; k != 3; ++k) {
		const auto r = (6. + 6. * k) * s;
		p.setPen(QPen(SceneInk(190), 2.6 * s, Qt::SolidLine, Qt::RoundCap));
		p.drawArc(QRectF(wifi.x() - r, wifi.y() - r, 2 * r, 2 * r), 50 * 16, 80 * 16);
	}
	p.setPen(Qt::NoPen);
	p.setBrush(SceneInk(190));
	p.drawEllipse(wifi, 2.2 * s, 2.2 * s);
	const auto barsRight = wifi.x() - 26. * s;
	for (auto k = 0; k != 4; ++k) {
		const auto barHeight = (6. + 4.5 * k) * s;
		p.setBrush(SceneInk((k < 3) ? 200 : 70));
		p.drawRoundedRect(
			QRectF(barsRight - (4 - k) * 7. * s, baseline - barHeight, 4.5 * s, barHeight),
			1.2 * s,
			1.2 * s);
	}
	const auto tagFont = makeFont(22. * s);
	p.setFont(tagFont);
	p.setPen(SceneInk(120));
	const auto tag = u"@whitegram"_q;
	drawText(p, 
		QPointF(barsRight - 4 * 7. * s - 18. * s - QFontMetricsF(tagFont).horizontalAdvance(tag), baseline),
		tag);
}

void LyricsWindow::paintGlyph(
		QPainter &p,
		Control control,
		const QRectF &rect,
		QColor color) const {
	const auto c = rect.center();
	const auto r = rect.width() / 2.;
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	const auto triangle = [&](QPointF tip, double size, bool right) {
		auto path = QPainterPath();
		const auto dir = right ? 1. : -1.;
		path.moveTo(tip);
		path.lineTo(tip - QPointF(dir * size, size * 0.62));
		path.lineTo(tip - QPointF(dir * size, -size * 0.62));
		path.closeSubpath();
		p.drawPath(path);
	};
	switch (control) {
	case Control::PlayPause:
		if (_playing) {
			const auto bar = QSizeF(r * 0.26, r * 0.9);
			p.drawRoundedRect(QRectF(QPointF(c.x() - r * 0.36, c.y() - bar.height() / 2.), bar), r * 0.07, r * 0.07);
			p.drawRoundedRect(QRectF(QPointF(c.x() + r * 0.1, c.y() - bar.height() / 2.), bar), r * 0.07, r * 0.07);
		} else {
			triangle(QPointF(c.x() + r * 0.5, c.y()), r * 0.85, true);
		}
		break;
	case Control::Next:
		triangle(QPointF(c.x() + r * 0.02, c.y()), r * 0.5, true);
		triangle(QPointF(c.x() + r * 0.52, c.y()), r * 0.5, true);
		break;
	case Control::Previous:
		triangle(QPointF(c.x() - r * 0.02, c.y()), r * 0.5, false);
		triangle(QPointF(c.x() - r * 0.52, c.y()), r * 0.5, false);
		break;
	default:
		break;
	}
}

void LyricsWindow::loadCustomCover(const QString &path) {
	_customCover = QPixmap();
	if (!path.isEmpty()) {
		auto image = QImage(path);
		if (!image.isNull()) {
			if (image.width() > 2000 || image.height() > 1200) {
				image = image.scaled(2000, 1200, Qt::KeepAspectRatio, Qt::SmoothTransformation);
			}
			_customBlurred = Images::BlurLargeImage(
				image.scaled(64, 64, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)
					.convertToFormat(QImage::Format_RGB32),
				6);
			_customCover = Ui::PixmapFromImage(std::move(image));
		}
	}
	if (_customCover.isNull()) {
		_customBlurred = QImage();
	}
	_cardArt = QPixmap();
	updateTone();
	requestBackdrop(false);
	update();
}

void LyricsWindow::updateTone() {
	// The scene follows the cover that is on screen: a custom karaoke cover wins over the track's.
	const auto &shown = !_customCover.isNull() ? _customCover : !_art.isNull() ? _art : _blurred;
	const auto &style = KStyle();
	auto tone = (style.theme >= 2) ? CoverTone() : ExtractTone(shown.toImage());
	// What the lyrics are about: the scene leans toward this colour.
	auto mood = QColor();
	switch (_theme) {
	case Theme::Health: mood = QColor(200, 30, 50); break;
	case Theme::Love: mood = QColor(235, 80, 150); break;
	case Theme::Night: mood = QColor(80, 70, 200); break;
	case Theme::Rain: mood = QColor(70, 120, 190); break;
	case Theme::Fire: mood = QColor(240, 100, 40); break;
	case Theme::Sad: mood = QColor(90, 110, 150); break;
	case Theme::Dark: mood = QColor(120, 50, 170); break;
	case Theme::Gold: mood = QColor(225, 170, 50); break;
	case Theme::Calm: mood = QColor(60, 170, 160); break;
	case Theme::Default: break;
	}
	const auto pair = [&](QColor color) {
		tone.main = color;
		tone.second = QColor::fromHsvF(std::fmod(std::max(0., double(color.hsvHueF())) + 0.12, 1.), 0.6, 0.8);
		tone.mono = (color.hsvSaturationF() < 0.08);
	};
	if (style.theme == 3) {
		pair(style.color.isValid() ? style.color : QColor(110, 80, 220));
	} else if (style.theme == 2) {
		if (mood.isValid()) {
			pair(mood);
		}
	} else if (style.theme == 0 && mood.isValid()) {
		if (!tone.main.isValid()) {
			pair(mood);
		} else if (!tone.mono) {
			tone.main = TowardHue(tone.main, mood, 0.35);
			tone.second = TowardHue(tone.second, mood, 0.2);
		}
	}
	if (tone.main.isValid() && !tone.mono && style.saturation != 100) {
		const auto factor = std::clamp(style.saturation, 0, 160) / 100.;
		const auto scaled = [&](QColor color) {
			return Shade(color, color.hsvSaturationF() * factor, color.valueF());
		};
		tone.main = scaled(tone.main);
		tone.second = scaled(tone.second);
	}
	_tone = tone.main;
	_toneSecond = tone.second;
	_toneMono = tone.mono;
}

void LyricsWindow::paintEqualizer(QPainter &p, const QRectF &rect, std::int64_t position) const {
	if (_eqLevels.empty() || rect.width() <= 0.) {
		return;
	}
	const auto s = _geometry.unit;
	const auto count = int(_eqLevels.size());
	const auto step = rect.width() / count;
	const auto bar = step * 0.5;
	const auto glow = pulse(position);
	p.setPen(Qt::NoPen);
	for (auto i = 0; i != count; ++i) {
		const auto level = std::max(0.05f, _eqLevels[i]);
		const auto height = std::max(bar, rect.height() * level);
		const auto x = rect.left() + step * i + (step - bar) / 2.;
		const auto bounds = QRectF(x, rect.bottom() - height, bar, height);
		auto gradient = QLinearGradient(bounds.bottomLeft(), bounds.topLeft());
		gradient.setColorAt(0., QColor(255, 255, 255, 150));
		gradient.setColorAt(1., Mix(QColor(255, 255, 255, 235), kRed, std::max(0., level - 0.7) / 0.3 * std::min(1., glow + 0.3)));
		p.setBrush(gradient);
		p.drawRoundedRect(bounds, bar / 2., bar / 2.);
		p.setBrush(QColor(255, 255, 255, 40));
		p.drawRoundedRect(QRectF(x, rect.bottom() + 3. * s, bar, std::max(1.5 * s, height * 0.18)), bar / 2., bar / 2.);
	}
}

void LyricsWindow::paintModeIcon(
		QPainter &p,
		Control control,
		const QRectF &rect,
		QColor color,
		bool one) const {
	const auto s = _geometry.unit;
	const auto c = rect.center();
	auto pen = QPen(color, 2.3 * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);
	const auto head = [&](QPointF tip, QPointF dir) {
		const auto len = 4.2 * s;
		const auto normal = QPointF(-dir.y(), dir.x());
		p.drawLine(tip, tip - dir * len + normal * len * 0.8);
		p.drawLine(tip, tip - dir * len - normal * len * 0.8);
	};
	if (control == Control::Repeat) {
		const auto w = 10. * s, h = 6. * s, r = 4. * s;
		auto top = QPainterPath();
		top.moveTo(c.x() - w + r * 0.2, c.y() + 1. * s);
		top.lineTo(c.x() - w, c.y() - h + r);
		top.quadTo(c.x() - w, c.y() - h, c.x() - w + r, c.y() - h);
		top.lineTo(c.x() + w, c.y() - h);
		p.drawPath(top);
		head(QPointF(c.x() + w, c.y() - h), QPointF(1., 0.));
		auto bottom = QPainterPath();
		bottom.moveTo(c.x() + w - r * 0.2, c.y() - 1. * s);
		bottom.lineTo(c.x() + w, c.y() + h - r);
		bottom.quadTo(c.x() + w, c.y() + h, c.x() + w - r, c.y() + h);
		bottom.lineTo(c.x() - w, c.y() + h);
		p.drawPath(bottom);
		head(QPointF(c.x() - w, c.y() + h), QPointF(-1., 0.));
		if (one) {
			p.setFont(makeFont(9. * s, QFont::Bold));
			drawText(p, QRectF(c.x() - 5. * s, c.y() - 5. * s, 10. * s, 10. * s), Qt::AlignCenter, u"1"_q);
		}
	} else if (one) {
		const auto w = 10. * s, h = 6. * s;
		auto first = QPainterPath();
		first.moveTo(c.x() - w, c.y() - h);
		first.cubicTo(c.x() - 2. * s, c.y() - h, c.x() + 2. * s, c.y() + h, c.x() + w, c.y() + h);
		p.drawPath(first);
		head(QPointF(c.x() + w, c.y() + h), QPointF(1., 0.));
		auto second = QPainterPath();
		second.moveTo(c.x() - w, c.y() + h);
		second.cubicTo(c.x() - 2. * s, c.y() + h, c.x() + 2. * s, c.y() - h, c.x() + w, c.y() - h);
		p.drawPath(second);
		head(QPointF(c.x() + w, c.y() - h), QPointF(1., 0.));
	} else {
		const auto dx = 4.5 * s, h = 8. * s;
		p.drawLine(QPointF(c.x() - dx, c.y() + h), QPointF(c.x() - dx, c.y() - h));
		head(QPointF(c.x() - dx, c.y() - h), QPointF(0., -1.));
		p.drawLine(QPointF(c.x() + dx, c.y() - h), QPointF(c.x() + dx, c.y() + h));
		head(QPointF(c.x() + dx, c.y() + h), QPointF(0., 1.));
	}
}

int LyricsWindow::pillsTaken(std::int64_t position) const {
	const auto duration = std::max<std::int64_t>(_duration, 1);
	const auto chorus = (_analysis && !_analysis->chorus.empty()) ? _analysis->chorus.front().startMs : -1;
	const auto base = (chorus > 8000) ? chorus : duration / 2;
	auto taken = 0;
	for (const auto at : { base / 4, base / 2, base * 85 / 100 }) {
		if (position >= at) {
			++taken;
		}
	}
	return taken;
}

void LyricsWindow::buildScenes() {
	_lineMoods.assign(_data.lines.size(), 0);
	_wordCategories.assign(_data.lines.size(), {});
	_categoryCounts.assign(Words::kCategoryCount, 0);
	_hasPills = false;
	for (auto i = 0; i != int(_data.lines.size()); ++i) {
		auto &line = _data.lines[i];
		const auto moodText = line.text.toLower();
		static const auto sad = QRegularExpression(uR"(\b(груст\w*|печал\w*|сл[её]з\w*|плач\w*|одинок\w*|тоск\w*|дожд\w*|sorrow\w*|lonely|crying|tears|rain|raining|sad)\b)"_q, QRegularExpression::UseUnicodePropertiesOption);
		static const auto gothic = QRegularExpression(uR"(\b(готик\w*|мрак\w*|тьм\w*|склеп\w*|ворон\w*|вампир\w*|призрак\w*|gothic|darkness|crypt|crypts|cathedral\w*|raven\w*|vampire\w*|ghost\w*)\b)"_q, QRegularExpression::UseUnicodePropertiesOption);
		_lineMoods[i] = (sad.match(moodText).hasMatch() ? 1 : 0) | (gothic.match(moodText).hasMatch() ? 2 : 0);
		auto words = QStringList();
		for (const auto &word : line.words) {
			words.push_back(word.text);
		}
		auto &categories = _wordCategories[i];
		categories = LineCategories(words);
		auto seen = QSet<int>();
		for (auto k = 0; k != int(categories.size()); ++k) {
			const auto info = Words::FindCategory(categories[k]);
			line.words[k].accent = (info && info->accent.isValid()) ? categories[k] : 0;
			if (info && !seen.contains(info->id)) {
				seen.insert(info->id);
				++_categoryCounts[info->id];
			}
			const auto normalized = Lyrics::NormalizedWord(words[k]);
			for (const auto stem : { "таблет", "препарат", "лекарств", "пилюл", "pills", "meds", "xanax", "percocet" }) {
				_hasPills = _hasPills || normalized.startsWith(QString::fromUtf8(stem));
			}
		}
	}
	const auto &counts = _categoryCounts;
	_topics.clear();
	for (auto id = 1; id != int(Words::kCategoryCount); ++id) {
		if (counts[id] > 1 && id != Words::kSwear && id != Words::kNumber) {
			_topics.push_back(id);
		}
	}
	std::stable_sort(_topics.begin(), _topics.end(), [&](int a, int b) { return counts[a] > counts[b]; });
	// A single topic says nothing next to the others: the card needs three to compare.
	_topics.resize((_topics.size() < 3) ? 0 : 3);
	_rotationStep = 0;
	_rotationLine = -2;
	_rotationAt = 0;
	using namespace Words;
	const auto cold = counts[kSnow] + counts[kNight] + counts[kMoon] + counts[kAlone] + counts[kRain] + counts[kTears];
	const auto hot = counts[kAnger] + counts[kHealth] + counts[kSwear] + counts[kFire];
	const auto soft = counts[kForever] + counts[kSleep] + counts[kNear] + counts[kWish] + counts[kLove];
	_purplePalette = (soft >= 2 && soft > cold && soft > hot) || _theme == Theme::Love;
	_bluePalette = !_purplePalette
		&& ((cold >= 2 && cold > hot) || _theme == Theme::Night || _theme == Theme::Rain);
	_sceneToasts = 0;
	_sceneCategory = kNoCategory;
	_sceneLine = -1;
	_sceneWordLine = _sceneWordIndex = -1;
	_prevLeftWidget = _prevRightWidget = Widget::None;
}

void LyricsWindow::updateScene(crl::time now, std::int64_t position) {
	using namespace Words;
	const auto line = _data.synced ? Lyrics::ActiveLineIndex(_data, position) : -1;
	auto category = int(kNoCategory);
	auto wordLine = -1, wordIndex = -1;
	// React to the words already sung, not to the whole line, and stay on the last one until its line is over and read.
	const auto weak = [](int category) {
		return category == kWords || category == kTime || category == kNumber || category == kDate || category == kRun;
	};
	auto foundAt = std::int64_t(0);
	for (auto i = std::max(0, line - 3); i <= line && i < int(_wordCategories.size()); ++i) {
		const auto &words = _data.lines[i].words;
		const auto &categories = _wordCategories[i];
		for (auto k = 0; k < int(words.size()) && k < int(categories.size()); ++k) {
			const auto &word = words[k];
			if (position < word.startMs) {
				break;
			}
			const auto candidate = categories[k];
			const auto till = std::max(word.endMs + kSceneHoldMs, words.back().endMs + kSceneTailMs);
			if (!candidate || position > till
				|| (category && weak(candidate) && !weak(category) && word.startMs - foundAt < kSceneHoldMs)) {
				continue;
			}
			category = candidate;
			foundAt = word.startMs;
			wordLine = i;
			wordIndex = k;
		}
	}
	_sceneLine = line;
	_sceneWordLine = wordLine;
	_sceneWordIndex = wordIndex;
	if (category != _sceneCategory || position < _sceneStartMs) {
		const auto changed = (category != _sceneCategory);
		_sceneCategory = category;
		_sceneStartMs = position;
		if (changed && category && !(_sceneToasts & (1ULL << category)) && _playing) {
			_sceneToasts |= (1ULL << category);
			const auto text = sceneLineText();
			const auto outside = _weather.ok
				? (_weather.city + Tr(": сейчас ", ": now ") + Weather::FormatDegrees(_weather.temperature))
				: text;
			switch (category) {
			case kSnow: showToast(ToastKind::Weather, Tr("ПОГОДА", "WEATHER"), Tr("В песне снег", "Snow in the song"), outside); break;
			case kRain: showToast(ToastKind::Weather, Tr("ПОГОДА", "WEATHER"), Tr("В песне дождь", "Rain in the song"), outside); break;
			case kSun: showToast(ToastKind::Weather, Tr("ПОГОДА", "WEATHER"), Tr("В песне солнце", "Sun in the song"), outside); break;
			case kNight: showToast(ToastKind::Focus, Tr("ФОКУС", "FOCUS"), Tr("Ночной режим", "Night mode"), text); break;
			case kWords: showToast(ToastKind::Message, Tr("СООБЩЕНИЯ", "MESSAGES"), Tr("Новое сообщение", "New message"), text); break;
			case kFriends: showToast(ToastKind::Message, Tr("СООБЩЕНИЯ", "MESSAGES"), Tr("Друзья в сети", "Friends are online"), text); break;
			case kAnger: showToast(ToastKind::Health, Tr("ЗДОРОВЬЕ", "HEALTH"), Tr("Пульс ", "Heart rate ") + QString::number(int(std::round(_heart))) + Tr(" уд/мин", " bpm"), Tr("Дыши глубже", "Breathe")); break;
			case kSwear: showToast(ToastKind::Recorder, Tr("ДИКТОФОН", "VOICE MEMOS"), Tr("Крепкое слово", "Strong language"), Tr("запись с цензурой", "the recording is censored")); break;
			case kLove: showToast(ToastKind::Health, Tr("ЗДОРОВЬЕ", "HEALTH"), Tr("Сердце бьётся чаще", "Heart beats faster"), text); break;
			case kTears: showToast(ToastKind::Reminder, Tr("ЗАМЕТКИ", "NOTES"), Tr("Грустная строка", "A sad line"), text); break;
			case kMemory: showToast(ToastKind::Photo, Tr("ФОТО", "PHOTOS"), Tr("Воспоминание", "A memory"), text); break;
			case kEnemy: showToast(ToastKind::Search, Tr("ПОИСК", "SEARCH"), sceneTitle(Tr("Враг", "Enemy")), Tr("цель найдена", "target found")); break;
			case kRoad: showToast(ToastKind::Map, Tr("КАРТЫ", "MAPS"), Tr("Маршрут построен", "Route is ready"), text); break;
			case kForever: showToast(ToastKind::Clock, Tr("ЧАСЫ", "CLOCK"), Tr("Время остановилось", "Time has stopped"), text); break;
			case kSleep: showToast(ToastKind::Focus, Tr("ФОКУС", "FOCUS"), Tr("Не беспокоить", "Do not disturb"), Tr("тихий режим включён", "quiet mode is on")); break;
			case kMorning: showToast(ToastKind::Clock, Tr("ЧАСЫ", "CLOCK"), Tr("Доброе утро", "Good morning"), text); break;
			case kWish: showToast(ToastKind::Reminder, Tr("НАПОМИНАНИЯ", "REMINDERS"), sceneTitle(Tr("Желание", "A wish")), text); break;
			case kNear: showToast(ToastKind::Map, Tr("КАРТЫ", "MAPS"), Tr("Совсем рядом", "Very close"), text); break;
			case kLost: showToast(ToastKind::Search, Tr("ПОИСК", "SEARCH"), sceneTitle(Tr("Поиск", "Search")), Tr("ищем в тексте песни", "searching the lyrics")); break;
			case kCalls: showToast(ToastKind::Phone, Tr("ТЕЛЕФОН", "PHONE"), Tr("Входящий вызов", "Incoming call"), text); break;
			case kRun: showToast(ToastKind::Health, Tr("ФИТНЕС", "FITNESS"), Tr("Тренировка началась", "Workout started"), text); break;
			case kDance: showToast(ToastKind::Music, Tr("МУЗЫКА", "MUSIC"), Tr("Сейчас играет", "Now playing"), _artist + QString::fromUtf8(" — ") + _title); break;
			case kDate: {
				const auto date = SungDate(sceneWord());
				showToast(ToastKind::Reminder, Tr("КАЛЕНДАРЬ", "CALENDAR"), sceneTitle(Tr("Событие", "Event")), QLocale(Tr("ru", "en")).toString(date, u"dddd, d MMMM"_q));
			} break;
			case kMoney: showToast(ToastKind::Message, Tr("КОШЕЛЁК", "WALLET"), Tr("Зачисление", "Money received"), text); break;
			case kSpeed: showToast(ToastKind::Map, Tr("КАРТЫ", "MAPS"), Tr("Превышение скорости", "Over the speed limit"), text); break;
			case kFire: showToast(ToastKind::Health, Tr("ЗДОРОВЬЕ", "HEALTH"), Tr("Температура растёт", "Temperature is rising"), text); break;
			case kSecret: showToast(ToastKind::Focus, Tr("ЗАМЕТКИ", "NOTES"), Tr("Заметка заблокирована", "Note is locked"), Tr("нужен пароль", "a passcode is needed")); break;
			case kMoon: showToast(ToastKind::Focus, Tr("НЕБО", "SKY"), sceneTitle(Tr("Луна", "Moon")), text); break;
			case kTired: showToast(ToastKind::Health, Tr("ЗДОРОВЬЕ", "HEALTH"), Tr("Пора отдохнуть", "Time to rest"), text); break;
			default: break;
			}
		}
	}

	auto left = Widget::Pulse;
	auto right = Widget::Clock;
	switch (_sceneCategory) {
	// A pair never says the same thing twice: no sign of the topic next to the card that already shows it.
	case kSnow: left = Widget::Weather; right = Widget::Note; break;
	case kRain: left = Widget::Weather; right = Widget::Pulse; break;
	case kSun: left = Widget::Weather; right = Widget::Clock; break;
	case kSea: left = Widget::Emblem; right = Widget::Compass; break;
	case kAlone: left = Widget::Radar; right = Widget::Note; break;
	case kNight: left = Widget::Moon; right = Widget::Sleep; break;
	case kMoon: left = Widget::Moon; right = Widget::Note; break;
	case kWords: left = Widget::Messages; right = Widget::Pulse; break;
	case kFriends: left = Widget::Friends; right = Widget::Messages; break;
	case kAnger: left = Widget::Battery; right = Widget::Pulse; break;
	case kQueen: left = Widget::Emblem; right = Widget::Pulse; break;
	case kFace: left = Widget::FaceId; right = Widget::Pulse; break;
	case kSwear: left = Widget::Recorder; right = Widget::Pulse; break;
	case kLove: left = Widget::Ring; right = Widget::Messages; break;
	case kHealth: left = Widget::Pulse; right = _hasPills ? Widget::Pills : Widget::Heat; break;
	case kTears: left = Widget::Emblem; right = Widget::Note; break;
	case kMemory: left = Widget::Emblem; right = Widget::Note; break;
	case kEnemy:
		left = (position - _sceneStartMs < 6000) ? Widget::Target : Widget::Block;
		right = Widget::Counter;
		break;
	case kGrave: left = Widget::StoppedClock; right = Widget::Pulse; break;
	case kRoad: left = Widget::Route; right = Widget::Compass; break;
	case kForever: left = Widget::Infinity; right = Widget::StoppedClock; break;
	case kSleep: left = Widget::Sleep; right = Widget::Alarm; break;
	case kMorning: left = Widget::Alarm; right = Widget::Emblem; break;
	case kWish: left = Widget::Reminders; right = Widget::Note; break;
	case kNear: left = Widget::Geo; right = Widget::Pulse; break;
	case kLost: left = Widget::Compass; right = Widget::Search; break;
	case kCalls:
		left = sceneWord().contains(QString::fromUtf8("ропущ")) ? Widget::MissedList : Widget::Phone;
		right = Widget::Messages;
		 break;
	case kRun: left = Widget::Steps; right = Widget::Pulse; break;
	case kDance: left = Widget::Spectrum; right = Widget::Rhythm; break;
	case kNumber: left = Widget::Dots; right = Widget::Stopwatch; break;
	case kDate: left = Widget::Calendar; right = Widget::Clock; break;
	case kTime: left = Widget::Clock; right = Widget::Stopwatch; break;
	case kMoney: left = Widget::Wallet; right = Widget::Pulse; break;
	case kSpeed: left = Widget::Speed; right = Widget::Route; break;
	case kFire: left = Widget::Heat; right = Widget::Pulse; break;
	case kSecret: left = Widget::Lock; right = Widget::Note; break;
	case kDark: left = Widget::Emblem; right = Widget::Pulse; break;
	case kTired: left = Widget::Battery; right = Widget::Sleep; break;
	default: {
		auto pools = std::pair<std::vector<Widget>, std::vector<Widget>>();
		switch (_theme) {
		case Theme::Health:
			pools = { { Widget::Pulse, Widget::Rings, Widget::Paleness, Widget::Spectrum }, { Widget::Pills, Widget::Counter, Widget::Stopwatch, Widget::Rhythm } };
			break;
		case Theme::Love:
			pools = { { Widget::Pulse, Widget::Ring, Widget::Paleness, Widget::Spectrum }, { Widget::Messages, Widget::Rhythm, Widget::Clock } };
			break;
		case Theme::Night:
			pools = { { Widget::Clock, Widget::Moon, Widget::Paleness, Widget::Spectrum }, { Widget::Pulse, Widget::Sleep, Widget::ScreenTime } };
			break;
		case Theme::Rain:
			pools = { { Widget::Emblem, Widget::Spectrum, Widget::Paleness }, { Widget::Pulse, Widget::Rhythm, Widget::Clock } };
			break;
		case Theme::Fire:
			pools = { { Widget::Emblem, Widget::Pulse, Widget::Paleness, Widget::Spectrum }, { Widget::Rhythm, Widget::Stopwatch, Widget::Note, Widget::Counter } };
			break;
		case Theme::Sad:
			pools = { { Widget::Emblem, Widget::Paleness, Widget::Spectrum }, { Widget::Note, Widget::Clock, Widget::Messages } };
			break;
		case Theme::Dark:
			pools = { { Widget::Emblem, Widget::Moon, Widget::Paleness, Widget::Spectrum }, { Widget::Pulse, Widget::Clock, Widget::Note } };
			break;
		case Theme::Gold:
			pools = { { Widget::Emblem, Widget::Spectrum, Widget::Paleness }, { Widget::Rhythm, Widget::Counter, Widget::Stopwatch } };
			break;
		case Theme::Calm:
			pools = { { Widget::Emblem, Widget::Paleness, Widget::Spectrum }, { Widget::Note, Widget::Clock, Widget::Rhythm } };
			break;
		default:
			pools = { { Widget::Pulse, Widget::Spectrum, Widget::Rings, Widget::Paleness }, { Widget::Clock, Widget::Stopwatch, Widget::Rhythm, Widget::Note, Widget::ScreenTime } };
			break;
		}
		// The real weather is a guest of neutral songs only: +26 between two lines about snow reads as a mistake.
		const auto outside = _weather.ok && (_theme == Theme::Default);
		if (outside) {
			const auto inLeft = std::find(pools.first.begin(), pools.first.end(), Widget::Weather);
			if (inLeft != pools.first.end()) {
				pools.first.erase(inLeft);
			}
			pools.first.insert(pools.first.begin() + std::min<std::size_t>(1, pools.first.size()), Widget::Weather);
			if (std::find(pools.second.begin(), pools.second.end(), Widget::Weather) == pools.second.end()) {
				pools.second.push_back(Widget::Weather);
			}
		}
		if (!_hasPills) {
			pools.second.erase(std::remove(pools.second.begin(), pools.second.end(), Widget::Pills), pools.second.end());
		}
		if (_topics.empty()) {
			for (const auto needs : { Widget::Paleness, Widget::Emblem }) {
				pools.first.erase(std::remove(pools.first.begin(), pools.first.end(), needs), pools.first.end());
			}
		}
		if (_data.keyword.isEmpty()) {
			pools.second.erase(std::remove(pools.second.begin(), pools.second.end(), Widget::Counter), pools.second.end());
		}
		if (pools.second.empty()) {
			pools.second = { Widget::Rings, Widget::Clock, Widget::Rhythm };
		}
		const auto seconds = std::clamp(KStyle().rotation, 2, 20);
		const auto kMinDwell = crl::time(seconds * 700);
		const auto kMaxDwell = crl::time(seconds * 1300);
		const auto dwell = now - _rotationAt;
		if (!_rotationAt) {
			_rotationAt = now;
			_rotationLine = line;
		} else if ((line != _rotationLine && dwell >= kMinDwell) || dwell >= kMaxDwell) {
			++_rotationStep;
			_rotationAt = now;
			_rotationLine = line;
		}
		left = pools.first[_rotationStep % pools.first.size()];
		right = pools.second[(_rotationStep + 1) % pools.second.size()];
		if (left == right) {
			right = pools.second[(_rotationStep + 2) % pools.second.size()];
		}
		if (outside && (_rotationStep % 4 == 3) && left != Widget::Weather) {
			right = Widget::Weather;
		}
	} break;
	}
	_sceneStatus = _sceneCategory ? [&] {
		const auto look = LookOf(_sceneCategory);
		return Tr(look.ru, look.en);
	}() : QString();
	{
		// The user's choice wins over the scene: hidden groups are replaced, pinned cards stay.
		const auto &style = KStyle();
		const auto &list = Widgets();
		const auto allowed = [&](Widget widget) {
			for (const auto &info : list) {
				if (info.id == int(widget)) {
					return !(style.hiddenGroups & (1 << info.group));
				}
			}
			return true;
		};
		const auto replace = [&](Widget widget, Widget other, int shift) {
			if (allowed(widget)) {
				return widget;
			}
			const auto count = int(list.size());
			for (auto i = 0; i != count; ++i) {
				const auto candidate = Widget(list[(i * 7 + shift + _rotationStep) % count].id);
				if (candidate != other && allowed(candidate)
					&& (candidate != Widget::Pills || _hasPills)
					&& (candidate != Widget::Weather || _weather.ok)
					&& (candidate != Widget::Paleness || !_topics.empty())) {
					return candidate;
				}
			}
			return Widget::None;
		};
		const auto pinned = [&](int id, Widget fallback) {
			for (const auto &info : list) {
				if (id && info.id == id) {
					return Widget(id);
				}
			}
			return fallback;
		};
		left = pinned(style.leftWidget, replace(left, right, 0));
		right = pinned(style.rightWidget, replace(right, left, 3));
	}
	if ((left != _leftWidget || right != _rightWidget)
		&& (!_sceneSwitchAt || now - _sceneSwitchAt >= 3000 || _leftWidget == Widget::None)) {
		_prevLeftWidget = _leftWidget;
		_prevRightWidget = _rightWidget;
		_leftWidget = left;
		_rightWidget = right;
		_sceneSwitchAt = now;
		if (!_sceneCategory) {
			_sceneStartMs = position;
		}
	}
}

double LyricsWindow::sceneProgress(std::int64_t position, std::int64_t span) const {
	return std::clamp(double(position - _sceneStartMs) / std::max<std::int64_t>(span, 1), 0., 1.);
}

QString LyricsWindow::sceneLineText() const {
	const auto line = (_sceneWordLine >= 0) ? _sceneWordLine : _sceneLine;
	return (line >= 0 && line < int(_data.lines.size())) ? _data.lines[line].text : QString();
}

QString LyricsWindow::sceneWord() const {
	if (_sceneWordLine < 0 || _sceneWordLine >= int(_data.lines.size())) {
		return QString();
	}
	const auto &words = _data.lines[_sceneWordLine].words;
	if (_sceneWordIndex < 0 || _sceneWordIndex >= int(words.size())) {
		return QString();
	}
	// Only a word that describes the sung one goes with it: "старое фото", "мой враг", but not "это враг".
	const auto describes = [](const QString &text) {
		static const auto own = QSet<QString>{
			u"мой"_q, u"моя"_q, u"мое"_q, u"мои"_q, u"мою"_q, u"твой"_q, u"твоя"_q, u"твое"_q, u"твои"_q, u"твою"_q,
			u"наш"_q, u"наша"_q, u"наше"_q, u"наши"_q, u"нашу"_q, u"my"_q, u"your"_q, u"our"_q, u"his"_q, u"her"_q, u"no"_q };
		static const auto endings = { u"ый"_q, u"ий"_q, u"ая"_q, u"яя"_q, u"ое"_q, u"ее"_q, u"ые"_q, u"ие"_q, u"ую"_q, u"юю"_q };
		const auto word = Lyrics::NormalizedWord(text);
		return own.contains(word) || (word.size() > 4 && std::any_of(endings.begin(), endings.end(), [&](const QString &ending) {
			return word.endsWith(ending);
		}));
	};
	auto result = words[_sceneWordIndex].text.trimmed();
	if (_sceneWordIndex > 0 && describes(words[_sceneWordIndex - 1].text)) {
		result = words[_sceneWordIndex - 1].text.trimmed() + u" "_q + result;
	}
	static const auto marks = QRegularExpression(uR"([,.!?…:;"«»()]+)"_q);
	result.remove(marks);
	if (!result.isEmpty()) {
		result[0] = result[0].toUpper();
	}
	return result;
}

QPixmap LyricsWindow::snapshotWidget(Widget kind, bool left, std::int64_t position) {
	const auto rect = left ? _geometry.leftCard : _geometry.rightCard;
	const auto unit = std::exchange(
		_geometry.unit,
		elementUnit(left ? Element::LeftWidget : Element::RightWidget));
	// The plate stays in place while the widgets on it change, so their pictures come without it.
	auto unused = std::vector<KaraokeGlassPlate>();
	const auto sink = std::exchange(_layerGlass, &unused);
	const auto restore = gsl::finally([&] {
		_geometry.unit = unit;
		_layerGlass = sink;
	});
	if (kind == Widget::None || rect.isEmpty()) {
		return QPixmap();
	}
	const auto ratio = style::DevicePixelRatio();
	auto image = QImage(rect.size().toSize() * ratio, QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	image.fill(Qt::transparent);
	{
		auto q = QPainter(&image);
		q.setRenderHint(QPainter::Antialiasing);
		q.setRenderHint(QPainter::TextAntialiasing);
		q.translate(-rect.topLeft());
		paintWidget(q, kind, rect, position);
	}
	return Ui::PixmapFromImage(std::move(image));
}

void LyricsWindow::paintSceneWidget(QPainter &p, bool left, const QRectF &rect, std::int64_t position) {
	if (rect.isEmpty()) {
		return;
	}
	const auto kind = left ? _leftWidget : _rightWidget;
	const auto previous = left ? _prevLeftWidget : _prevRightWidget;
	const auto elapsed = _sceneSwitchAt ? (crl::now() - _sceneSwitchAt) / 1000. : 10.;
	const auto delay = left ? 0. : 0.09;
	const auto t = std::max(0., elapsed - delay);
	if (t >= 0.6 || previous == kind || previous == Widget::None) {
		if (_canvas) {
			const auto element = left ? Element::LeftWidget : Element::RightWidget;
			paintLayer(p, element, rect, 30, int(kind), [&](QPainter &p) {
				paintWidget(p, kind, rect, position);
			});
			return;
		}
		const auto side = left ? 0 : 1;
		const auto ratio = style::DevicePixelRatio();
		const auto size = rect.size().toSize() * ratio;
		auto &frame = _widgetFrames[side];
		const auto now = crl::now();
		const auto interval = _minimalQuality ? crl::time(66) : _lowQuality ? crl::time(45) : crl::time(30);
		const auto age = now - _widgetFrameAt[side];
		const auto stale = (frame.size() != size) || (_widgetFrameKind[side] != kind);
		// WHY: widgets animate slowly, so 30 fps is enough; the sides alternate
		// so both never redraw in the same frame.
		const auto due = (age >= interval && _widgetRefreshFrame != now) || age >= 2 * interval;
		if (stale || due) {
			if (frame.size() != size) {
				frame = QImage(size, QImage::Format_ARGB32_Premultiplied);
				frame.setDevicePixelRatio(ratio);
			}
			frame.fill(Qt::transparent);
			{
				auto q = QPainter(&frame);
				q.setRenderHint(QPainter::Antialiasing);
				q.setRenderHint(QPainter::TextAntialiasing);
				q.translate(-rect.topLeft());
				paintWidget(q, kind, rect, position);
			}
			_widgetFrameAt[side] = now;
			_widgetFrameKind[side] = kind;
			_widgetRefreshFrame = now;
		}
		p.drawImage(rect.topLeft().toPoint(), frame);
		return;
	}
	if (_snapshotsAt != _sceneSwitchAt) {
		const auto rebuild = RebuildTimer(_stats.rebuild, _stats.rebuilds);
		_snapshotsAt = _sceneSwitchAt;
		_snapshots[0] = snapshotWidget(_prevLeftWidget, true, position);
		_snapshots[1] = snapshotWidget(_leftWidget, true, position);
		_snapshots[2] = snapshotWidget(_prevRightWidget, false, position);
		_snapshots[3] = snapshotWidget(_rightWidget, false, position);
	}
	if (_canvas) {
		paintGlass(p, rect, position);
	}
	const auto &before = _snapshots[left ? 0 : 2];
	const auto &after = _snapshots[left ? 1 : 3];
	const auto center = rect.center();
	const auto draw = [&](const QPixmap &pixmap, double scale, double opacity) {
		if (pixmap.isNull() || opacity <= 0.) {
			return;
		}
		p.save();
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		p.setOpacity(p.opacity() * opacity);
		p.translate(center);
		p.scale(scale, scale);
		p.translate(-center);
		p.drawPixmap(rect.topLeft(), pixmap);
		p.restore();
	};
	const auto out = Smooth(t / 0.28);
	draw(before, 1. - 0.08 * out, 1. - out);
	const auto local = std::max(0., t - 0.12);
	const auto spring = 1. - std::exp(-8. * local) * std::cos(10. * local);
	draw(after, 0.9 + 0.1 * spring, Smooth(local / 0.22));
}

const LyricsWindow::TextSprite &LyricsWindow::textSprite(
		const QFont &font,
		QRgb rgb,
		const QString &text) const {
	auto key = text;
	key += QChar(0x1F);
	key += QString::number(qHash(font), 16);
	key += QChar(0x1F);
	key += QString::number(font.letterSpacing(), 'f', 2);
	key += font.italic() ? u"i"_q : QString();
	key += QChar(0x1F);
	key += QString::number(rgb, 16);
	auto i = _textSprites.find(key);
	if (i == _textSprites.end()) {
		auto timer = QElapsedTimer();
		timer.start();
		const auto counted = gsl::finally([&] {
			_stats.spriteTime += timer.nsecsElapsed() / 1e6;
			++_stats.sprites;
		});
		const auto ratio = style::DevicePixelRatio();
		const auto metrics = QFontMetricsF(font);
		const auto pad = std::ceil(std::max(2., font.pixelSize() * 0.3));
		const auto width = std::max(1., metrics.horizontalAdvance(text)) + 2 * pad;
		const auto height = metrics.ascent() + metrics.descent() + 2 * pad;
		auto image = QImage(
			QSize(int(std::ceil(width)), int(std::ceil(height))) * ratio,
			QImage::Format_ARGB32_Premultiplied);
		image.setDevicePixelRatio(ratio);
		image.fill(Qt::transparent);
		{
			auto q = QPainter(&image);
			q.setRenderHint(QPainter::TextAntialiasing);
			q.setFont(font);
			q.setPen(QColor::fromRgb(rgb));
			q.drawText(QPointF(pad, pad + metrics.ascent()), text);
		}
		i = _textSprites.insert(key, TextSprite{
			.pixmap = Ui::PixmapFromImage(std::move(image)),
			.offset = QPointF(pad, pad + metrics.ascent()),
		});
	}
	i->used = _textFrame;
	return *i;
}

void LyricsWindow::drawText(QPainter &p, QPointF baseline, const QString &text) const {
	if (text.isEmpty() || p.pen().style() == Qt::NoPen) {
		return;
	}
	const auto brush = p.pen().brush();
	if (brush.style() != Qt::SolidPattern || text.contains(QChar(u'\n'))) {
		p.drawText(baseline, text);
		return;
	}
	const auto color = brush.color();
	if (color.alpha() == 0) {
		return;
	}
	const auto font = p.font();
	const auto opacity = p.opacity();
	const auto smooth = p.renderHints().testFlag(QPainter::SmoothPixmapTransform);
	const auto simple = p.transform().type() <= QTransform::TxTranslate;
	if (!simple && !smooth) {
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);
	}
	p.setOpacity(opacity * color.alphaF());
	const auto rgb = color.rgb();
	const auto numeric = (text.size() <= 16) && std::all_of(text.begin(), text.end(), [](QChar ch) {
		return ch.isDigit() || ch.isSpace() || QStringLiteral(":.,+-−×%°/").contains(ch);
	});
	if (numeric) {
		const auto metrics = QFontMetricsF(font);
		auto x = baseline.x();
		for (const auto ch : text) {
			const auto part = QString(ch);
			if (!ch.isSpace()) {
				const auto &sprite = textSprite(font, rgb, part);
				p.drawPixmap(QPointF(x, baseline.y()) - sprite.offset, sprite.pixmap);
			}
			x += metrics.horizontalAdvance(part);
		}
	} else {
		const auto &sprite = textSprite(font, rgb, text);
		p.drawPixmap(baseline - sprite.offset, sprite.pixmap);
	}
	p.setOpacity(opacity);
	if (!simple && !smooth) {
		p.setRenderHint(QPainter::SmoothPixmapTransform, false);
	}
}

void LyricsWindow::drawText(QPainter &p, const QRectF &rect, int flags, const QString &text) const {
	if ((flags & (Qt::TextWordWrap | Qt::TextWrapAnywhere)) || text.contains(QChar(u'\n'))) {
		p.drawText(rect, flags, text);
		return;
	}
	const auto metrics = QFontMetricsF(p.font());
	const auto width = metrics.horizontalAdvance(text);
	auto x = rect.left();
	if (flags & Qt::AlignRight) {
		x = rect.right() - width;
	} else if (flags & Qt::AlignHCenter) {
		x = rect.center().x() - width / 2.;
	}
	auto y = rect.top() + metrics.ascent();
	if (flags & Qt::AlignBottom) {
		y = rect.bottom() - metrics.descent();
	} else if (flags & Qt::AlignVCenter) {
		y = rect.center().y() - (metrics.ascent() + metrics.descent()) / 2. + metrics.ascent();
	}
	drawText(p, QPointF(x, y), text);
}

void LyricsWindow::paintBloom(
		QPainter &p,
		const QString &text,
		QPointF baseline,
		QColor color,
		double strength,
		int seed) const {
	strength *= Strength(Effect::WordGlow);
	if (strength <= 0.01 || text.isEmpty()) {
		return;
	}
	const auto pad = _rowHeight * 0.35;
	const auto key = (std::uint64_t(std::uint32_t(seed)) << 32) | std::uint64_t(color.rgb());
	auto i = _blooms.find(key);
	if (i == _blooms.end()) {
		const auto rebuild = RebuildTimer(_stats.rebuild, _stats.rebuilds);
		const auto ratio = style::DevicePixelRatio();
		const auto width = QFontMetricsF(_font).horizontalAdvance(text) + 2 * pad;
		const auto height = _rowHeight + 2 * pad;
		auto image = QImage(
			QSize(int(std::ceil(width)), int(std::ceil(height))) * ratio,
			QImage::Format_ARGB32_Premultiplied);
		image.setDevicePixelRatio(ratio);
		image.fill(Qt::transparent);
		{
			auto q = QPainter(&image);
			q.setRenderHint(QPainter::TextAntialiasing);
			q.setFont(_font);
			auto solid = color;
			solid.setAlpha(255);
			q.setPen(solid);
			q.drawText(QPointF(pad, pad + _ascent), text);
		}
		auto reduced = image.scaled(
			std::max(1, image.width() / 5),
			std::max(1, image.height() / 5),
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
		reduced.setDevicePixelRatio(1.);
		reduced = SafeBlur(std::move(reduced), 3);
		auto soft = reduced.scaled(image.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		soft.setDevicePixelRatio(ratio);
		if (_blooms.size() > 256) {
			_blooms.clear();
		}
		i = _blooms.emplace(key, Ui::PixmapFromImage(std::move(soft))).first;
	}
	p.save();
	p.setOpacity(p.opacity() * std::min(1., strength));
	p.drawPixmap(QPointF(baseline.x() - pad, baseline.y() - _ascent - pad), i->second);
	p.restore();
}

void LyricsWindow::paintRadarWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Radar, QColor(70, 130, 255), Tr("Радар", "Radar"), QString());
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.48);
	const auto base = rect.height() * 0.2;
	const auto now = crl::now() / 1000.;
	const auto blue = QColor(150, 195, 255);
	const auto with = [](QColor color, int alpha) {
		color.setAlpha(alpha);
		return color;
	};
	p.setBrush(Qt::NoBrush);
	for (auto k = 0; k != 3; ++k) {
		const auto phase = std::fmod(now / 1.8 + k / 3., 1.);
		const auto r = base * (0.35 + 0.95 * phase);
		p.setPen(QPen(with(blue, int(170 * (1. - phase))), 2. * s));
		p.drawEllipse(center, r, r);
	}
	p.setPen(QPen(with(blue, 80), 1.4 * s));
	p.drawEllipse(center, base * 0.75, base * 0.75);
	p.drawEllipse(center, base * 1.3, base * 1.3);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255));
	p.drawEllipse(center, 11. * s, 11. * s);
	p.setBrush(QColor(60, 130, 255));
	p.drawEllipse(center, 7.5 * s, 7.5 * s);
	const auto alone = (_sceneCategory == Words::kAlone);
	paintWidgetFooter(
		p,
		rect,
		alone ? (sceneWord().startsWith(QString::fromUtf8("Одн")) ? sceneWord() : sceneWord() == QString::fromUtf8("Один") ? sceneWord() : Tr("Никого", "Nobody")) : Tr("Поиск", "Scanning"),
		alone ? Tr("в радиусе 100 м", "within 100 m") : Tr("слушаю эфир", "listening"),
		26.);
}

void LyricsWindow::paintClockWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto now = QTime::currentTime();
	const auto hour = now.hour();
	const auto dark = (hour < 6) || (hour >= 22);
	paintWidgetHeader(
		p,
		rect,
		dark ? KaraokeIcon::Moon : (hour < 10) ? KaraokeIcon::Sunrise : KaraokeIcon::Clock,
		dark ? QColor(110, 90, 230) : QColor(255, 150, 40),
		dark
			? Tr("Ночь", "Night")
			: (hour < 12)
			? Tr("Утро", "Morning")
			: (hour < 18)
			? Tr("День", "Day")
			: Tr("Вечер", "Evening"),
		QString());
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.46);
	const auto radius = std::min(rect.width(), rect.height()) * 0.24;
	p.setPen(QPen(QColor(255, 255, 255, 50), 1.4 * s));
	p.setBrush(QColor(16, 26, 70, 220));
	p.drawEllipse(center, radius, radius);
	for (auto k = 0; k != 12; ++k) {
		const auto angle = k * kPi / 6.;
		const auto dir = QPointF(std::sin(angle), -std::cos(angle));
		p.setPen(QPen(QColor(255, 255, 255, (k % 3) ? 120 : 230), ((k % 3) ? 1.6 : 2.6) * s, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(center + dir * radius * 0.8, center + dir * radius * 0.92);
	}
	const auto seconds = now.second() + now.msec() / 1000.;
	const auto minutes = now.minute() + seconds / 60.;
	const auto hours = (hour % 12) + minutes / 60.;
	const auto hand = [&](double turns, double length, double width, QColor color) {
		const auto angle = turns * 2. * kPi;
		p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(center, center + QPointF(std::sin(angle), -std::cos(angle)) * length);
	};
	hand(hours / 12., radius * 0.5, 3.6 * s, QColor(255, 255, 255));
	hand(minutes / 60., radius * 0.74, 2.8 * s, QColor(255, 255, 255));
	hand(seconds / 60., radius * 0.82, 1.4 * s, kOrange);
	p.setPen(Qt::NoPen);
	p.setBrush(kOrange);
	p.drawEllipse(center, 3.6 * s, 3.6 * s);
	paintWidgetFooter(
		p,
		rect,
		now.toString(u"HH:mm"_q),
		QLocale(Tr("ru", "en")).toString(QDate::currentDate(), u"dddd, d MMMM"_q),
		36.);
}

void LyricsWindow::paintFriendsWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::People, QColor(255, 110, 170), Tr("Друзья", "Friends"), QString());
	const auto progress = sceneProgress(position, 3000);
	const auto colors = std::array<QColor, 6>{ QColor(76, 140, 255), QColor(255, 104, 160), QColor(255, 164, 60), QColor(140, 104, 250), QColor(60, 196, 150), QColor(245, 84, 100) };
	const auto radius = std::min(rect.width() * 0.1, rect.height() * 0.11);
	for (auto k = 0; k != 6; ++k) {
		const auto center = QPointF(
			rect.left() + rect.width() * (0.21 + 0.29 * (k % 3)),
			rect.top() + rect.height() * (0.345 + 0.255 * (k / 3)));
		paintAvatar(p, center, radius, colors[k]);
		// They come online one after another.
		const auto age = std::clamp(progress * 6. - k * 0.8, 0., 1.);
		if (age > 0.) {
			const auto at = center + QPointF(radius * 0.72, radius * 0.72);
			const auto pop = std::min(1.15, 1. - std::exp(-8. * age) * std::cos(10. * age));
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255));
			p.drawEllipse(at, 9. * s * pop, 9. * s * pop);
			p.setBrush(QColor(52, 199, 89));
			p.drawEllipse(at, 6.5 * s * pop, 6.5 * s * pop);
		}
	}
	paintWidgetFooter(
		p,
		rect,
		(_sceneCategory == Words::kFriends) ? sceneTitle(Tr("Друзья", "Friends")) : Tr("Друзья", "Friends"),
		Tr("все в сети", "everyone is online"),
		22.);
}

void LyricsWindow::paintBatteryWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto angry = (_sceneCategory == Words::kAnger);
	const auto tired = (_sceneCategory == Words::kTired);
	const auto left = std::max<std::int64_t>(_duration - position, 0) / 1000;
	const auto percent = (angry || tired)
		? int(std::round(100. - 98. * Smooth(sceneProgress(position, 9000))))
		: (_duration > 0)
		? int(std::round(100. * std::clamp(1. - double(position) / _duration, 0., 1.)))
		: 100;
	const auto low = (percent <= 20);
	paintWidgetHeader(
		p,
		rect,
		KaraokeIcon::Battery,
		low ? QColor(255, 69, 78) : QColor(52, 190, 90),
		angry ? Tr("Терпение", "Patience") : tired ? Tr("Силы", "Strength") : Tr("Заряд трека", "Track charge"),
		QString());
	p.setFont(makeFont(62. * s, QFont::Bold));
	p.setPen(low ? QColor(255, 120, 126) : QColor(255, 255, 255));
	drawText(p, QPointF(rect.left() + 24. * s, rect.top() + 136. * s), QString::number(percent) + u"%"_q);
	const auto bar = QRectF(rect.left() + 24. * s, rect.top() + 166. * s, rect.width() - 56. * s, 44. * s);
	p.setPen(QPen(QColor(255, 255, 255, 110), 2.4 * s));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(bar, 14. * s, 14. * s);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 110));
	p.drawRoundedRect(QRectF(bar.right() + 4. * s, bar.center().y() - 8. * s, 4. * s, 16. * s), 2. * s, 2. * s);
	const auto inner = bar.marginsRemoved(QMarginsF(6. * s, 6. * s, 6. * s, 6. * s));
	auto fill = QLinearGradient(inner.topLeft(), inner.bottomLeft());
	fill.setColorAt(0., low ? QColor(255, 120, 120) : QColor(110, 235, 140));
	fill.setColorAt(1., low ? QColor(230, 50, 66) : QColor(46, 186, 88));
	p.setBrush(fill);
	p.drawRoundedRect(QRectF(inner.left(), inner.top(), std::max(inner.height() * 0.4, inner.width() * percent / 100.), inner.height()), 9. * s, 9. * s);
	paintWidgetFooter(
		p,
		rect,
		(angry || tired)
			? (low ? Tr("Почти на нуле", "Almost empty") : angry ? Tr("Терпение кончается", "Running out") : Tr("Силы кончаются", "Running low"))
			: Tr("До конца трека", "Until the end"),
		(angry || tired)
			? (angry ? Tr("вдох, выдох", "breathe in, breathe out") : Tr("нужен отдых", "time to rest"))
			: (QString::number(left / 60) + u":"_q + QString::number(left % 60).rightJustified(2, QChar(u'0'))),
		20.);
}

// What the song sings about most: the share of the lines on every topic.
void LyricsWindow::paintPalenessWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	struct Row {
		KaraokeIcon icon;
		QColor color;
		QString name;
		double value = 0.;
	};
	auto rows = std::vector<Row>();
	auto total = 0;
	for (const auto count : _categoryCounts) {
		total += count;
	}
	for (const auto category : _topics) {
		const auto look = LookOf(category);
		rows.push_back({ look.icon, look.color, Tr(look.ru, look.en), double(_categoryCounts[category]) / total });
	}
	const auto sung = !rows.empty();
	if (!sung) {
		const auto bpm = (_analysis && _analysis->bpm > 0.) ? _analysis->bpm : 0.;
		rows = {
			{ KaraokeIcon::Equalizer, QColor(70, 160, 255), Tr("Энергия", "Energy"), std::clamp(double(_energySmooth), 0., 1.) },
			{ KaraokeIcon::Metronome, QColor(255, 160, 60), Tr("Темп", "Tempo"), std::clamp(bpm / 200., 0., 1.) },
			{ KaraokeIcon::Heart, QColor(255, 90, 120), Tr("Пульс", "Heart rate"), std::clamp(_heart / 180., 0., 1.) },
		};
	}
	paintWidgetHeader(p, rect, KaraokeIcon::Chart, QColor(150, 100, 250), sung ? Tr("О чём песня", "Song topics") : Tr("Характер", "Character"), QString());
	const auto appear = Smooth(sceneProgress(position, 1200));
	for (auto k = 0; k != int(rows.size()); ++k) {
		const auto &row = rows[k];
		const auto top = rect.top() + (78. + 58. * k) * s;
		PaintKaraokeIcon(p, row.icon, QRectF(rect.left() + 24. * s, top, 22. * s, 22. * s), Mix(row.color, QColor(255, 255, 255), 0.45));
		const auto font = makeFont(18. * s, QFont::DemiBold);
		const auto number = QString::number(int(std::round(row.value * 100.))) + u"%"_q;
		p.setFont(font);
		p.setPen(QColor(255, 255, 255, 235));
		drawText(p, QPointF(rect.left() + 56. * s, top + 17. * s), row.name);
		drawText(p, QPointF(rect.right() - 24. * s - QFontMetricsF(font).horizontalAdvance(number), top + 17. * s), number);
		const auto bar = QRectF(rect.left() + 24. * s, top + 31. * s, rect.width() - 48. * s, 9. * s);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, 42));
		p.drawRoundedRect(bar, 4.5 * s, 4.5 * s);
		p.setBrush(Mix(row.color, QColor(255, 255, 255), 0.2));
		p.drawRoundedRect(QRectF(bar.left(), bar.top(), std::max(bar.height(), bar.width() * row.value * appear), bar.height()), 4.5 * s, 4.5 * s);
	}
	p.setFont(makeFont(15. * s));
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p, QPointF(rect.left() + 24. * s, rect.bottom() - 22. * s), sung ? Tr("по словам текста", "by the words of the lyrics") : Tr("по звуку трека", "by the sound of the track"));
}

void LyricsWindow::paintEmblemWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto category = _sceneCategory ? _sceneCategory : _topics.empty() ? 0 : _topics.front();
	const auto look = LookOf(category);
	paintWidgetHeader(p, rect, look.icon, look.color, Tr(look.ru, look.en), QString());
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.48);
	const auto beat = double(pulse(position));
	const auto size = 104. * s;
	const auto halo = size * (1.05 + 0.12 * beat);
	const auto light = Mix(look.color, QColor(255, 255, 255), 0.35);
	auto glow = QRadialGradient(center, halo);
	glow.setColorAt(0., QColor(light.red(), light.green(), light.blue(), 150));
	glow.setColorAt(1., QColor(light.red(), light.green(), light.blue(), 0));
	p.setPen(Qt::NoPen);
	p.setBrush(glow);
	p.drawEllipse(center, halo, halo);
	p.save();
	p.translate(center);
	if (look.icon == KaraokeIcon::Snow || look.icon == KaraokeIcon::Sun) {
		p.rotate(std::fmod(crl::now() / 1000. * 12., 360.));
	} else {
		p.translate(0., 3. * s * std::sin(crl::now() / 900.));
	}
	const auto scale = 1. + 0.06 * beat;
	p.scale(scale, scale);
	PaintKaraokeIcon(p, look.icon, QRectF(-size / 2., -size / 2., size, size), Mix(look.color, QColor(255, 255, 255), 0.78));
	p.restore();
	const auto font = makeFont(22. * s, QFont::Bold);
	p.setFont(font);
	p.setPen(QColor(255, 255, 255));
	drawText(p,
		QRectF(rect.left(), rect.bottom() - 62. * s, rect.width(), 32. * s),
		Qt::AlignCenter,
		QFontMetrics(font).elidedText(_sceneCategory ? (QChar(0xAB) + sceneTitle(_title) + QChar(0xBB)) : _title, Qt::ElideRight, int(rect.width() - 48. * s)));
}

void LyricsWindow::paintFaceWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Face, QColor(255, 110, 160), u"Face ID"_q, QString());
	const auto progress = sceneProgress(position, 1800);
	const auto box = QRectF(
		rect.center().x() - rect.height() * 0.2,
		rect.top() + rect.height() * 0.26,
		rect.height() * 0.4,
		rect.height() * 0.4);
	const auto corner = box.width() * 0.22;
	p.setPen(QPen(QColor(255, 255, 255), 3.6 * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(Qt::NoBrush);
	for (const auto &[x, y, dx, dy] : {
			std::tuple{ box.left(), box.top(), 1., 1. },
			std::tuple{ box.right(), box.top(), -1., 1. },
			std::tuple{ box.left(), box.bottom(), 1., -1. },
			std::tuple{ box.right(), box.bottom(), -1., -1. } }) {
		auto path = QPainterPath();
		path.moveTo(x, y + dy * corner);
		path.lineTo(x, y);
		path.lineTo(x + dx * corner, y);
		p.drawPath(path);
	}
	const auto done = progress >= 1.;
	if (!done) {
		const auto c = box.center();
		p.setPen(QPen(QColor(255, 255, 255, 220), 3. * s, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(c + QPointF(-box.width() * 0.18, -box.height() * 0.12), c + QPointF(-box.width() * 0.18, -box.height() * 0.02));
		p.drawLine(c + QPointF(box.width() * 0.18, -box.height() * 0.12), c + QPointF(box.width() * 0.18, -box.height() * 0.02));
		p.drawArc(QRectF(c.x() - box.width() * 0.18, c.y(), box.width() * 0.36, box.height() * 0.2), 200 * 16, 140 * 16);
		const auto scan = box.top() + box.height() * std::fmod(crl::now() / 900., 1.);
		auto line = QLinearGradient(QPointF(box.left(), 0.), QPointF(box.right(), 0.));
		line.setColorAt(0., QColor(120, 200, 255, 0));
		line.setColorAt(0.5, QColor(120, 200, 255, 220));
		line.setColorAt(1., QColor(120, 200, 255, 0));
		p.setPen(QPen(QBrush(line), 2.4 * s));
		p.drawLine(QPointF(box.left(), scan), QPointF(box.right(), scan));
	} else {
		const auto age = (position - _sceneStartMs - 1800) / 1000.;
		const auto pop = std::min(1.12, 1. - std::exp(-8. * age) * std::cos(10. * age));
		const auto r = box.width() * 0.28 * std::max(0., pop);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255));
		p.drawEllipse(box.center(), r, r);
		auto check = QPainterPath();
		const auto c = box.center();
		check.moveTo(c + QPointF(-r * 0.42, 0.));
		check.lineTo(c + QPointF(-r * 0.1, r * 0.32));
		check.lineTo(c + QPointF(r * 0.45, -r * 0.3));
		p.setPen(QPen(QColor(40, 110, 255), 4. * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.setBrush(Qt::NoBrush);
		p.drawPath(check);
	}
	paintWidgetFooter(
		p,
		rect,
		!done ? Tr("Сканирую…", "Scanning…") : (_sceneCategory == Words::kFace) ? sceneTitle(Tr("Готово", "Done")) : Tr("Готово", "Done"),
		done ? Tr("лицо распознано", "face recognized") : Tr("держи ровно", "hold still"),
		22.);
}

void LyricsWindow::paintRecorderWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto seconds = std::max<std::int64_t>(0, position - _sceneStartMs) / 1000;
	paintWidgetHeader(
		p,
		rect,
		KaraokeIcon::Mic,
		kRed,
		Tr("Диктофон", "Voice memo"),
		QString::number(seconds / 60) + u":"_q + QString::number(seconds % 60).rightJustified(2, QChar(u'0')));
	auto censored = false;
	if (_active >= 0 && _active < int(_data.lines.size())) {
		for (const auto &word : _data.lines[_active].words) {
			if (Words::WordCategory(Lyrics::NormalizedWord(word.text)) == Words::kSwear
				&& position >= word.startMs - 200
				&& position <= word.endMs + 400) {
				censored = true;
			}
		}
	}
	const auto area = QRectF(rect.left() + 22. * s, rect.top() + rect.height() * 0.24, rect.width() - 44. * s, rect.height() * 0.36);
	const auto bars = 34;
	const auto step = area.width() / bars;
	p.setPen(Qt::NoPen);
	for (auto i = 0; i != bars; ++i) {
		const auto at = position - (bars - 1 - i) * 90;
		auto level = (_analysis && _analysis->ok && at >= 0)
			? (0.25f + 0.75f * _analysis->energyAt(at))
			: (0.3f + 0.4f * float(std::abs(std::sin(at / 180. + i))));
		level *= 0.75f + 0.5f * float(Hash01(std::uint32_t(at / 90), std::uint32_t(i), 21));
		const auto h = std::max(4. * s, area.height() * std::min(1.f, level));
		const auto middle = (i > bars / 3 && i < bars * 2 / 3);
		p.setBrush((censored && middle) ? QColor(255, 70, 90) : QColor(190, 215, 255, 230));
		p.drawRoundedRect(QRectF(area.left() + step * i + step * 0.2, area.center().y() - h / 2., step * 0.6, h), step * 0.3, step * 0.3);
	}
	if (censored) {
		const auto chip = QRectF(rect.left() + 22. * s, area.bottom() + 8. * s, 58. * s, 26. * s);
		p.setBrush(QColor(255, 255, 255));
		p.drawRoundedRect(chip, 8. * s, 8. * s);
		p.setFont(makeFont(13. * s, QFont::Bold));
		p.setPen(QColor(20, 20, 30));
		drawText(p, chip, Qt::AlignCenter, Tr("БИП", "BEEP"));
	}
	paintWidgetFooter(p, rect, _title, (_sceneCategory == Words::kSwear) ? Tr("запись с цензурой", "censored recording") : Tr("идёт запись", "recording"), 20.);
}

void LyricsWindow::paintRingWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto love = (_sceneCategory == Words::kLove);
	paintWidgetHeader(p, rect, KaraokeIcon::Heart, QColor(255, 90, 160), love ? Tr("Любовь", "Love") : Tr("Прослушано", "Listened"), QString());
	const auto percent = love
		? int(std::round(60. + 40. * Smooth(sceneProgress(position, 6000))))
		: (_duration > 0)
		? int(std::round(100. * std::clamp(double(position) / _duration, 0., 1.)))
		: 0;
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.46);
	const auto radius = rect.height() * 0.18;
	const auto ring = QRectF(center.x() - radius, center.y() - radius, radius * 2., radius * 2.);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(255, 255, 255, 44), 13. * s));
	p.drawEllipse(ring);
	auto gradient = QConicalGradient(center, 90.);
	gradient.setColorAt(0., QColor(255, 255, 255));
	gradient.setColorAt(0.5, QColor(255, 140, 200));
	gradient.setColorAt(1., QColor(255, 255, 255));
	p.setPen(QPen(QBrush(gradient), 13. * s, Qt::SolidLine, Qt::RoundCap));
	p.drawArc(ring, 90 * 16, -int(360 * 16 * percent / 100.));
	const auto size = radius * 0.95 * (1. + 0.1 * pulse(position));
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.save();
	p.translate(center);
	p.scale(size / (radius * 0.95), size / (radius * 0.95));
	PaintKaraokeIcon(p, KaraokeIcon::Heart, QRectF(-radius * 0.475, -radius * 0.45, radius * 0.95, radius * 0.95), QColor(255, 255, 255));
	p.restore();
	paintWidgetFooter(
		p,
		rect,
		QString::number(percent) + u"%"_q,
		love ? sceneTitle(Tr("Любовь", "Love")) : Tr("этого трека", "of this track"),
		32.);
}

void LyricsWindow::paintSpectrumWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Equalizer, QColor(70, 160, 255), Tr("Звук", "Sound"), u"LIVE"_q);
	const auto db = int(std::round(-32. + 30. * _energySmooth));
	p.setFont(makeFont(54. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255));
	const auto number = ((db < 0) ? QString::fromUtf8("−") : QString()) + QString::number(std::abs(db));
	drawText(p, QPointF(rect.left() + 22. * s, rect.top() + 122. * s), number);
	p.setFont(makeFont(17. * s, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255, 170));
	drawText(p, 
		QPointF(rect.left() + 28. * s + QFontMetricsF(makeFont(54. * s, QFont::Bold)).horizontalAdvance(number), rect.top() + 122. * s),
		Tr("дБ", "dB"));
	const auto area = QRectF(rect.left() + 22. * s, rect.top() + 140. * s, rect.width() - 44. * s, rect.bottom() - 52. * s - rect.top() - 140. * s);
	const auto count = std::max(1, int(_eqLevels.size()) / 2);
	const auto step = area.width() / count;
	p.setPen(Qt::NoPen);
	for (auto i = 0; i != count; ++i) {
		const auto level = _eqLevels.empty() ? 0.1f : std::max(_eqLevels[i * 2], _eqLevels[std::min(i * 2 + 1, int(_eqLevels.size()) - 1)]);
		const auto h = std::max(4. * s, area.height() * level);
		auto fill = QLinearGradient(QPointF(0., area.bottom()), QPointF(0., area.top()));
		fill.setColorAt(0., QColor(90, 160, 255, 220));
		fill.setColorAt(1., QColor(235, 245, 255, 240));
		p.setBrush(fill);
		p.drawRoundedRect(QRectF(area.left() + step * i + step * 0.18, area.bottom() - h, step * 0.64, h), step * 0.3, step * 0.3);
	}
	p.setFont(makeFont(15. * s));
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p, QPointF(rect.left() + 24. * s, rect.bottom() - 22. * s), Tr("громкость трека", "track loudness"));
}

void LyricsWindow::paintRhythmWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto bpm = (_analysis && _analysis->bpm > 0.) ? int(std::round(_analysis->bpm)) : 0;
	paintWidgetHeader(p, rect, KaraokeIcon::Metronome, QColor(255, 150, 40), Tr("Ритм", "Rhythm"), QString());
	auto phase = std::fmod(crl::now() / 1000. * 2., 2.);
	auto strong = false;
	if (_analysis && _analysis->beats.size() > 1) {
		const auto &beats = _analysis->beats;
		const auto it = std::upper_bound(beats.begin(), beats.end(), position);
		const auto index = int(it - beats.begin()) - 1;
		if (index >= 0 && index + 1 < int(beats.size())) {
			const auto span = std::max<std::int64_t>(1, beats[index + 1] - beats[index]);
			phase = (index % 2) + double(position - beats[index]) / span;
			strong = (index % 4 == 0) && (position - beats[index] < 180);
		}
	}
	const auto swing = std::sin(phase * kPi) * 0.45;
	const auto base = QPointF(rect.center().x(), rect.top() + rect.height() * 0.67);
	const auto height = rect.height() * 0.34;
	auto body = QPainterPath();
	body.moveTo(base + QPointF(-height * 0.42, 0.));
	body.lineTo(base + QPointF(-height * 0.16, -height));
	body.lineTo(base + QPointF(height * 0.16, -height));
	body.lineTo(base + QPointF(height * 0.42, 0.));
	body.closeSubpath();
	p.setPen(QPen(QColor(255, 255, 255, 110), 2. * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(QColor(255, 255, 255, strong ? 80 : 40));
	p.drawPath(body);
	const auto pivot = base + QPointF(0., -height * 0.12);
	const auto tip = pivot + QPointF(std::sin(swing) * height * 0.95, -std::cos(swing) * height * 0.95);
	p.setPen(QPen(QColor(255, 255, 255), 3.4 * s, Qt::SolidLine, Qt::RoundCap));
	p.drawLine(pivot, tip);
	p.setPen(Qt::NoPen);
	p.setBrush(strong ? QColor(255, 200, 120) : QColor(255, 255, 255));
	p.drawEllipse(pivot + (tip - pivot) * 0.62, 7. * s, 7. * s);
	paintWidgetFooter(p, rect, bpm ? QString::number(bpm) : QString::fromUtf8("—"), Tr("ударов в минуту", "beats per minute"), 32.);
}

void LyricsWindow::paintRingsWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Rings, QColor(250, 60, 100), Tr("Активность", "Activity"), QString());
	const auto move = (_duration > 0) ? std::clamp(double(position) / _duration, 0., 1.) : 0.;
	const auto exercise = std::clamp(_energySmooth * 1.2, 0., 1.);
	auto stand = 0.;
	if (_data.synced && !_data.lines.empty()) {
		auto done = 0;
		for (const auto &line : _data.lines) {
			done += (position >= line.endMs) ? 1 : 0;
		}
		stand = double(done) / _data.lines.size();
	}
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.47);
	const auto values = std::array<double, 3>{ move, exercise, stand };
	const auto colors = std::array<QColor, 3>{ QColor(255, 55, 95), QColor(150, 255, 70), QColor(70, 220, 255) };
	const auto thickness = 13. * s;
	for (auto k = 0; k != 3; ++k) {
		const auto radius = rect.height() * 0.2 - k * (thickness + 3. * s);
		const auto ring = QRectF(center.x() - radius, center.y() - radius, radius * 2., radius * 2.);
		auto dim = colors[k];
		dim.setAlpha(50);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(dim, thickness));
		p.drawEllipse(ring);
		p.setPen(QPen(colors[k], thickness, Qt::SolidLine, Qt::RoundCap));
		p.drawArc(ring, 90 * 16, -int(360 * 16 * std::max(0.01, values[k])));
	}
	p.setFont(makeFont(15. * s, QFont::DemiBold));
	const auto labels = std::array<QString, 3>{ Tr("Трек", "Track"), Tr("Энергия", "Energy"), Tr("Строки", "Lines") };
	const auto cell = (rect.width() - 48. * s) / 3.;
	for (auto k = 0; k != 3; ++k) {
		const auto x = rect.left() + 24. * s + cell * k;
		p.setPen(Mix(colors[k], QColor(255, 255, 255), 0.45));
		drawText(p, QPointF(x, rect.bottom() - 44. * s), QString::number(int(std::round(values[k] * 100))) + u"%"_q);
		p.setPen(QColor(255, 255, 255, 180));
		drawText(p, QPointF(x, rect.bottom() - 22. * s), labels[k]);
	}
}

void LyricsWindow::paintScreenTimeWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Hourglass, QColor(130, 100, 240), Tr("Экранное время", "Screen time"), QString());
	const auto total = int(_listenedSeconds);
	const auto text = (total >= 3600)
		? (QString::number(total / 3600) + Tr(" ч ", " h ") + QString::number((total % 3600) / 60) + Tr(" мин", " min"))
		: (QString::number(total / 60) + Tr(" мин ", " min ") + QString::number(total % 60) + Tr(" с", " s"));
	p.setFont(makeFont(36. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(rect.left() + 22. * s, rect.top() + 112. * s), text);
	const auto area = QRectF(rect.left() + 22. * s, rect.top() + 134. * s, rect.width() - 44. * s, rect.bottom() - 60. * s - rect.top() - 134. * s);
	const auto bars = 12;
	const auto step = area.width() / bars;
	const auto seed = std::uint32_t(qHash(_title));
	p.setPen(Qt::NoPen);
	for (auto i = 0; i != bars; ++i) {
		const auto last = (i == bars - 1);
		auto level = last
			? std::min(1., 0.15 + _listenedSeconds / 600.)
			: (0.15 + 0.7 * Hash01(seed, std::uint32_t(i), 41));
		const auto h = std::max(4. * s, area.height() * level);
		p.setBrush(last ? QColor(170, 150, 255) : QColor(255, 255, 255, 60));
		p.drawRoundedRect(QRectF(area.left() + step * i + step * 0.2, area.bottom() - h, step * 0.6, h), step * 0.3, step * 0.3);
	}
	p.setFont(makeFont(15. * s));
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p, QPointF(rect.left() + 24. * s, rect.bottom() - 22. * s), Tr("музыка в Whitegram", "music in Whitegram"));
}

void LyricsWindow::requestWeather(bool force) {
	const auto now = crl::now();
	if (_demo) {
		return;
	} else if (_weatherLoading && now - _weatherRequestedAt < 40000) {
		return;
	} else if (!force && _weather.ok && now - _weatherAt < 15 * 60 * 1000) {
		return;
	}
	_weatherLoading = true;
	_weatherRequestedAt = now;
	const auto generation = ++_weatherGeneration;
	const auto city = WhiteSettings::getInstance().musicWeatherCity();
	LOG(("Karaoke weather: requesting (%1)").arg(city.isEmpty() ? u"by IP"_q : (u"city "_q + city)));
	const auto weak = QPointer<LyricsWindow>(this);
	crl::async([=] {
		auto data = Weather::FetchSync(city);
		crl::on_main([=, data = std::move(data)]() mutable {
			if (const auto strong = weak.data()) {
				if (generation != strong->_weatherGeneration) {
					return;
				}
				strong->_weatherLoading = false;
				strong->_weatherAt = crl::now();
				if (data.ok) {
					LOG(("Karaoke weather: %1 (%2), %3 C, code %4").arg(
						data.city,
						data.fromIp ? u"by IP"_q : u"by city"_q,
						QString::number(data.temperature, 'f', 1),
						QString::number(data.code)));
					strong->_weather = std::move(data);
				} else {
					LOG(("Karaoke weather: failed (%1)").arg(
						city.isEmpty() ? u"by IP"_q : (u"city "_q + city)));
				}
			}
		});
	});
}

void LyricsWindow::paintWidgetFooter(QPainter &p, const QRectF &rect, const QString &title, const QString &subtitle, double size) const {
	const auto s = _geometry.unit;
	const auto width = int(rect.width() - 48. * s);
	const auto font = makeFont(size * s, QFont::Bold);
	p.setFont(font);
	p.setPen(QColor(255, 255, 255));
	drawText(p,
		QPointF(rect.left() + 24. * s, rect.bottom() - 46. * s),
		QFontMetrics(font).elidedText(title, Qt::ElideRight, width));
	const auto small = makeFont(15. * s);
	p.setFont(small);
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p,
		QPointF(rect.left() + 24. * s, rect.bottom() - 22. * s),
		QFontMetrics(small).elidedText(subtitle, Qt::ElideRight, width));
}

void LyricsWindow::paintToggle(QPainter &p, const QRectF &rect, double on) const {
	const auto radius = rect.height() / 2.;
	p.setPen(Qt::NoPen);
	p.setBrush(Mix(QColor(255, 255, 255, 50), QColor(255, 255, 255, 235), on));
	p.drawRoundedRect(rect, radius, radius);
	const auto knob = rect.height() - 6.;
	const auto x = rect.left() + 3. + (rect.width() - knob - 6.) * on;
	p.setBrush(Mix(QColor(255, 255, 255), QColor(30, 30, 36), on));
	p.drawEllipse(QRectF(x, rect.top() + 3., knob, knob));
}

void LyricsWindow::paintAvatar(QPainter &p, QPointF center, double radius, QColor color) const {
	auto fill = QLinearGradient(center - QPointF(0., radius), center + QPointF(0., radius));
	fill.setColorAt(0., color.lighter(130));
	fill.setColorAt(1., color);
	p.setPen(Qt::NoPen);
	p.setBrush(fill);
	p.drawEllipse(center, radius, radius);
	auto clip = QPainterPath();
	clip.addEllipse(center, radius, radius);
	p.save();
	p.setClipPath(clip);
	p.setBrush(QColor(255, 255, 255, 170));
	p.drawEllipse(center + QPointF(0., -radius * 0.22), radius * 0.36, radius * 0.36);
	p.drawEllipse(center + QPointF(0., radius * 0.85), radius * 0.72, radius * 0.6);
	p.restore();
}

QString LyricsWindow::sceneTitle(const QString &fallback) const {
	auto result = sceneWord();
	if (result.isEmpty()) {
		return fallback;
	}
	const auto space = result.lastIndexOf(QChar(u' '));
	if (space > 0 && result.size() > 22) {
		result = result.mid(space + 1);
		result[0] = result[0].toUpper();
	}
	return result;
}

void LyricsWindow::paintTargetWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Target, QColor(235, 70, 70), Tr("Цель", "Target"), QString());
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.46);
	const auto base = rect.height() * 0.19;
	for (auto k = 0; k != 3; ++k) {
		const auto phase = std::fmod(crl::now() / 2000. + k / 3., 1.);
		p.setPen(QPen(QColor(255, 255, 255, int(120 * (1. - phase))), 1.6 * s));
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(center, base * (0.7 + 0.9 * phase), base * (0.7 + 0.9 * phase));
	}
	const auto pop = std::min(1.1, 1. - std::exp(-7. * sceneProgress(position, 1000) * 1.) * std::cos(9. * sceneProgress(position, 1000)));
	paintAvatar(p, center, base * 0.62 * std::max(0.2, pop), QColor(150, 155, 170));
	paintWidgetFooter(p, rect, (_sceneCategory == Words::kEnemy) ? sceneTitle(Tr("Враг", "Enemy")) : Tr("Цель найдена", "Target found"), Tr("на прицеле", "in the crosshairs"), 26.);
}

void LyricsWindow::paintBlockWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Block, QColor(235, 70, 70), Tr("Блокировка", "Block"), QString());
	const auto on = Smooth((sceneProgress(position, 4000) * 4. - 1.2) / 0.4);
	const auto icon = QPointF(rect.left() + 52. * s, rect.top() + 128. * s);
	p.setPen(QPen(QColor(255, 255, 255), 3.4 * s));
	p.setBrush(Qt::NoBrush);
	p.drawEllipse(icon, 22. * s, 22. * s);
	p.drawLine(icon + QPointF(-15. * s, 15. * s), icon + QPointF(15. * s, -15. * s));
	const auto nameFont = makeFont(24. * s, QFont::Bold);
	p.setFont(nameFont);
	drawText(p, QPointF(icon.x() + 36. * s, icon.y() - 2. * s), QFontMetrics(nameFont).elidedText((_sceneCategory == Words::kEnemy) ? sceneTitle(Tr("Враг", "Enemy")) : Tr("Спам", "Spam"), Qt::ElideRight, int(rect.right() - icon.x() - 56. * s)));
	p.setFont(makeFont(15. * s));
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p, QPointF(icon.x() + 36. * s, icon.y() + 20. * s), on > 0.5 ? Tr("заблокирован", "blocked") : Tr("в контактах", "in contacts"));
	const auto row = QRectF(rect.left() + 18. * s, rect.bottom() - 70. * s, rect.width() - 36. * s, 46. * s);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 30));
	p.drawRoundedRect(row, 14. * s, 14. * s);
	p.setFont(makeFont(15. * s, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255));
	drawText(p, row.adjusted(14. * s, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, Tr("Заблокировать", "Block"));
	paintToggle(p, QRectF(row.right() - 66. * s, row.center().y() - 15. * s, 56. * s, 30. * s), on);
}

void LyricsWindow::paintCounterWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Hash, QColor(255, 140, 60), _data.keyword.isEmpty() ? Tr("Счётчик", "Counter") : Tr("Счётчик слова", "Word counter"), QString());
	auto target = (_sceneCategory == Words::kEnemy)
		? Lyrics::NormalizedWord(sceneWord().section(QChar(u' '), -1))
		: _data.keyword;
	if (target.isEmpty()) {
		target = _data.keyword;
	}
	auto count = 0;
	auto lastAt = std::int64_t(-1);
	auto shown = QString();
	auto times = std::vector<std::int64_t>();
	if (!target.isEmpty()) {
		for (const auto &line : _data.lines) {
			for (const auto &word : line.words) {
				if (Lyrics::NormalizedWord(word.text) == target) {
					times.push_back(word.startMs);
					if (word.startMs <= position) {
						++count;
						lastAt = word.startMs;
					}
					if (shown.isEmpty()) {
						shown = word.text.trimmed();
					}
				}
			}
		}
	}
	if (times.empty()) {
		// No word repeats in this song: count its lines.
		shown = Tr("Строки", "Lines");
		for (const auto &line : _data.lines) {
			if (line.words.empty()) {
				continue;
			}
			times.push_back(line.words.front().startMs);
			if (line.words.front().startMs <= position) {
				++count;
				lastAt = line.words.front().startMs;
			}
		}
	}
	const auto age = (lastAt >= 0) ? (position - lastAt) / 1000. : 10.;
	const auto pop = 1. + 0.25 * std::exp(-6. * age) * std::sin(12. * age);
	p.save();
	p.translate(QPointF(rect.left() + 24. * s, rect.top() + 146. * s));
	p.scale(pop, pop);
	p.setFont(makeFont(72. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(), QString::fromUtf8("×") + QString::number(count));
	p.restore();
	// Every mention on the length of the track, the sung ones lit.
	const auto rail = QRectF(rect.left() + 24. * s, rect.top() + 190. * s, rect.width() - 48. * s, 6. * s);
	const auto duration = double(std::max<std::int64_t>(_duration, 1));
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 40));
	p.drawRoundedRect(rail, 3. * s, 3. * s);
	p.setBrush(QColor(255, 255, 255, 110));
	p.drawRoundedRect(QRectF(rail.topLeft(), QSizeF(rail.width() * std::clamp(position / duration, 0., 1.), rail.height())), 3. * s, 3. * s);
	for (const auto at : times) {
		const auto lit = (at <= position);
		p.setBrush(lit ? QColor(255, 170, 80) : QColor(255, 255, 255, 110));
		const auto radius = (at == lastAt ? 6. + 3. * std::exp(-3. * age) : times.size() > 24 ? 3. : 5.) * s;
		p.drawEllipse(QPointF(rail.left() + rail.width() * std::clamp(at / duration, 0., 1.), rail.center().y()), radius, radius);
	}
	static const auto marks = QRegularExpression(uR"([,.!?…:;"«»()]+)"_q);
	shown.remove(marks);
	if (!shown.isEmpty()) {
		shown[0] = shown[0].toUpper();
	}
	paintWidgetFooter(
		p,
		rect,
		shown.isEmpty() ? Tr("Слово", "Word") : shown,
		Tr("всего в песне: ", "in the whole song: ") + QString::number(times.size()),
		22.);
}

void LyricsWindow::paintRouteWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto progress = Smooth(sceneProgress(position, 7000));
	paintWidgetHeader(p, rect, KaraokeIcon::Route, QColor(50, 170, 120), Tr("Маршрут", "Route"), QString());
	const auto map = QRectF(rect.left() + 16. * s, rect.top() + 66. * s, rect.width() - 32. * s, rect.height() - 82. * s);
	auto clip = QPainterPath();
	clip.addRoundedRect(map, 16. * s, 16. * s);
	p.save();
	p.setClipPath(clip);
	p.fillRect(map, QColor(0, 0, 0, 60));
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 22));
	const auto cell = map.width() / 5.;
	for (auto x = 0; x != 5; ++x) {
		for (auto y = 0; y != 4; ++y) {
			p.drawRoundedRect(QRectF(map.left() + cell * x + 5. * s, map.top() + cell * y * 0.8 + 5. * s, cell - 10. * s, cell * 0.8 - 10. * s), 6. * s, 6. * s);
		}
	}
	const auto points = std::array<QPointF, 5>{
		QPointF(0.1, 0.85), QPointF(0.42, 0.85), QPointF(0.42, 0.5), QPointF(0.82, 0.5), QPointF(0.82, 0.2) };
	auto full = QPainterPath();
	auto lengths = std::array<double, 4>{};
	auto total = 0.;
	for (auto k = 0; k != 5; ++k) {
		const auto point = QPointF(map.left() + map.width() * points[k].x(), map.top() + map.height() * points[k].y());
		if (k) {
			full.lineTo(point);
			const auto prev = QPointF(map.left() + map.width() * points[k - 1].x(), map.top() + map.height() * points[k - 1].y());
			lengths[k - 1] = std::hypot(point.x() - prev.x(), point.y() - prev.y());
			total += lengths[k - 1];
		} else {
			full.moveTo(point);
		}
	}
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(255, 255, 255, 60), 6. * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.drawPath(full);
	auto walked = progress * total;
	auto traveled = QPainterPath();
	auto head = QPointF(map.left() + map.width() * points[0].x(), map.top() + map.height() * points[0].y());
	traveled.moveTo(head);
	for (auto k = 0; k != 4 && walked > 0.; ++k) {
		const auto from = QPointF(map.left() + map.width() * points[k].x(), map.top() + map.height() * points[k].y());
		const auto to = QPointF(map.left() + map.width() * points[k + 1].x(), map.top() + map.height() * points[k + 1].y());
		const auto part = std::min(1., walked / lengths[k]);
		head = from + (to - from) * part;
		traveled.lineTo(head);
		walked -= lengths[k];
	}
	PaintKaraokeIcon(p, KaraokeIcon::Pin, QRectF(map.left() + map.width() * points[4].x() - 15. * s, map.top() + map.height() * points[4].y() - 27. * s, 30. * s, 30. * s), QColor(255, 120, 120));
	p.setPen(QPen(QColor(110, 220, 170), 6. * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.drawPath(traveled);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 80));
	p.drawEllipse(head, 13. * s, 13. * s);
	p.setBrush(QColor(255, 255, 255));
	p.drawEllipse(head, 7. * s, 7. * s);
	p.restore();
	if (progress >= 1.) {
		const auto age = (position - _sceneStartMs - 7000) / 1000.;
		const auto pop = std::min(1.1, 1. - std::exp(-8. * age) * std::cos(10. * age));
		const auto font = makeFont(15. * s, QFont::Bold);
		const auto label = Tr("Вы на месте", "You have arrived");
		const auto chip = QRectF(map.right() - QFontMetricsF(font).horizontalAdvance(label) - 34. * s, map.bottom() - 40. * s, QFontMetricsF(font).horizontalAdvance(label) + 24. * s, 30. * s);
		p.save();
		p.translate(chip.center());
		p.scale(std::max(0., pop), std::max(0., pop));
		p.translate(-chip.center());
		p.setBrush(QColor(255, 255, 255));
		p.drawRoundedRect(chip, 15. * s, 15. * s);
		p.setFont(font);
		p.setPen(QColor(25, 25, 30));
		drawText(p, chip, Qt::AlignCenter, label);
		p.restore();
	}
}

void LyricsWindow::paintInfinityWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Infinity, QColor(230, 80, 200), Tr("Вечность", "Eternity"), QString());
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.47);
	const auto a = rect.width() * 0.28 * (1. + 0.04 * pulse(position));
	const auto point = [&](double t) {
		const auto d = 1. + std::sin(t) * std::sin(t);
		return center + QPointF(a * std::cos(t) / d, a * std::sin(t) * std::cos(t) / d);
	};
	auto path = QPainterPath();
	for (auto k = 0; k <= 80; ++k) {
		if (k) {
			path.lineTo(point(k * 2. * kPi / 80.));
		} else {
			path.moveTo(point(0.));
		}
	}
	auto gradient = QLinearGradient(center - QPointF(a, 0.), center + QPointF(a, 0.));
	const auto shift = std::fmod(crl::now() / 3000., 1.);
	gradient.setColorAt(0., QColor::fromHsvF(std::fmod(0.8 + shift, 1.), 0.55, 1.));
	gradient.setColorAt(0.5, QColor::fromHsvF(std::fmod(0.9 + shift, 1.), 0.5, 1.));
	gradient.setColorAt(1., QColor::fromHsvF(std::fmod(0.7 + shift, 1.), 0.55, 1.));
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QBrush(gradient), 14. * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.drawPath(path);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255));
	p.drawEllipse(point(crl::now() / 700.), 5. * s, 5. * s);
	paintWidgetFooter(
		p,
		rect,
		(_sceneCategory == Words::kForever) ? sceneTitle(Tr("Навсегда", "Forever")) : Tr("Навсегда", "Forever"),
		Tr("без конца", "without an end"),
		22.);
}

void LyricsWindow::paintCalendarWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto current = QDate::currentDate();
	const auto today = (_sceneCategory == Words::kDate) ? SungDate(sceneWord()) : current;
	const auto locale = QLocale(Tr("ru", "en"));
	const auto capital = [](QString text) {
		if (!text.isEmpty()) {
			text[0] = text[0].toUpper();
		}
		return text;
	};
	paintWidgetHeader(
		p,
		rect,
		KaraokeIcon::Calendar,
		QColor(255, 80, 90),
		Tr("Календарь", "Calendar"),
		locale.standaloneMonthName(today.month(), QLocale::ShortFormat));
	const auto appear = Smooth(sceneProgress(position, 900));
	p.setFont(makeFont(76. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255, int(255 * appear)));
	drawText(p, QPointF(rect.left() + 22. * s, rect.top() + (142. + 14. * (1. - appear)) * s), QString::number(today.day()));
	const auto monday = today.addDays(1 - today.dayOfWeek());
	const auto cell = (rect.width() - 44. * s) / 7.;
	for (auto k = 0; k != 7; ++k) {
		const auto day = monday.addDays(k);
		const auto center = QPointF(rect.left() + 22. * s + cell * (k + 0.5), rect.top() + 216. * s);
		const auto chosen = (day == today);
		if (chosen) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 90, 100));
			p.drawEllipse(center, 15. * s, 15. * s);
		}
		p.setFont(makeFont(15. * s, chosen ? QFont::Bold : QFont::Normal));
		p.setPen(QColor(255, 255, 255, chosen ? 255 : 170));
		drawText(p, QRectF(center.x() - cell / 2., center.y() - 15. * s, cell, 30. * s), Qt::AlignCenter, QString::number(day.day()));
		p.setFont(makeFont(12. * s, QFont::DemiBold));
		p.setPen(QColor(255, 255, 255, 150));
		drawText(
			p,
			QRectF(center.x() - cell / 2., center.y() - 38. * s, cell, 16. * s),
			Qt::AlignCenter,
			locale.standaloneDayName(day.dayOfWeek(), QLocale::NarrowFormat).toUpper());
	}
	paintWidgetFooter(
		p,
		rect,
		(today == current.addDays(1)) ? Tr("Завтра", "Tomorrow") : (today == current.addDays(-1)) ? Tr("Вчера", "Yesterday") : (today == current) ? Tr("Сегодня", "Today") : capital(locale.standaloneDayName(today.dayOfWeek())),
		locale.toString(today, u"dddd, d MMMM"_q),
		22.);
}

void LyricsWindow::paintWalletWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Card, QColor(46, 180, 100), Tr("Кошелёк", "Wallet"), QString());
	const auto progress = Smooth(sceneProgress(position, 4000));
	const auto card = QRectF(rect.left() + 22. * s, rect.top() + 62. * s, rect.width() - 44. * s, 112. * s);
	const auto base = (_tone.isValid() && !_toneMono) ? _tone : QColor(90, 80, 200);
	auto fill = QLinearGradient(card.topLeft(), card.bottomRight());
	fill.setColorAt(0., Shade(base, 0.65, 0.9, 235));
	fill.setColorAt(1., Shade(base, 0.8, 0.45, 235));
	p.setPen(QPen(QColor(255, 255, 255, 60), 1.2 * s));
	p.setBrush(fill);
	p.drawRoundedRect(card, 18. * s, 18. * s);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 220, 140, 220));
	p.drawRoundedRect(QRectF(card.left() + 16. * s, card.top() + 18. * s, 34. * s, 26. * s), 6. * s, 6. * s);
	p.setFont(makeFont(15. * s, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255, 220));
	drawText(
		p,
		QPointF(card.left() + 16. * s, card.bottom() - 18. * s),
		QString::fromUtf8("••••  ••••  ••••  ") + QString::number(1000 + int(qHash(_title) % 9000)));
	// Income bars grow with the balance.
	const auto bars = 12;
	const auto step = (rect.width() - 48. * s) / bars;
	p.setPen(Qt::NoPen);
	for (auto k = 0; k != bars; ++k) {
		const auto level = (0.25 + 0.75 * Hash01(k, 3, 11)) * std::clamp(progress * bars - k * 0.6, 0., 1.);
		const auto height = std::max(2. * s, 44. * s * level);
		p.setBrush(QColor(130, 225, 150, 90 + int(120 * level)));
		p.drawRoundedRect(
			QRectF(rect.left() + 24. * s + step * k, rect.top() + 236. * s - height, step * 0.6, height),
			step * 0.3,
			step * 0.3);
	}
	const auto amount = QLocale(Tr("ru", "en")).toString(qlonglong(1000000 * progress));
	paintWidgetFooter(
		p,
		rect,
		u"+"_q + amount + Tr(" ₽", " $"),
		Tr("зачислено на счёт", "credited to the account"),
		28.);
}

void LyricsWindow::paintSpeedWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Gauge, QColor(60, 140, 240), Tr("Скорость", "Speed"), Tr("км/ч", "km/h"));
	const auto energy = (_analysis && _analysis->ok) ? double(_analysis->energyAt(position)) : 0.5;
	const auto value = std::clamp(0.25 + 0.6 * energy + 0.15 * pulse(position), 0., 1.)
		* Smooth(sceneProgress(position, 1200));
	const auto center = QPointF(rect.center().x(), rect.top() + 170. * s);
	const auto radius = 90. * s;
	const auto box = QRectF(center.x() - radius, center.y() - radius, 2. * radius, 2. * radius);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(255, 255, 255, 40), 10. * s, Qt::SolidLine, Qt::RoundCap));
	p.drawArc(box, 210 * 16, -240 * 16);
	const auto hot = Mix(QColor(255, 255, 255), kRed, std::clamp((value - 0.65) / 0.35, 0., 1.));
	p.setPen(QPen(hot, 10. * s, Qt::SolidLine, Qt::RoundCap));
	p.drawArc(box, 210 * 16, int(-240 * 16 * value));
	for (auto k = 0; k <= 8; ++k) {
		const auto angle = (210. - 30. * k) * kPi / 180.;
		const auto dir = QPointF(std::cos(angle), -std::sin(angle));
		p.setPen(QPen(QColor(255, 255, 255, (k >= 6) ? 220 : 120), 2. * s, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(center + dir * radius * 0.74, center + dir * radius * 0.82);
	}
	const auto angle = (210. - 240. * value) * kPi / 180.;
	p.setPen(QPen(hot, 3. * s, Qt::SolidLine, Qt::RoundCap));
	p.drawLine(center, center + QPointF(std::cos(angle), -std::sin(angle)) * radius * 0.66);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255));
	p.drawEllipse(center, 5. * s, 5. * s);
	p.setFont(makeFont(40. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255));
	drawText(
		p,
		QRectF(center.x() - radius, center.y() + 14. * s, 2. * radius, 46. * s),
		Qt::AlignCenter,
		QString::number(int(std::round(value * 240.))));
	paintWidgetFooter(p, rect, (_sceneCategory == Words::kSpeed) ? Tr("Разгон", "Full throttle") : Tr("Темп трека", "Track speed"), Tr("в такт треку", "in time with the track"), 20.);
}

void LyricsWindow::paintMoonWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Moon, QColor(110, 90, 230), Tr("Луна", "Moon"), QString());
	// Real phase: days since the new moon of 6 January 2000 over the synodic month.
	const auto days = (QDateTime::currentSecsSinceEpoch() - 947182440) / 86400.;
	const auto phase = days / 29.530588853 - std::floor(days / 29.530588853);
	const auto waxing = (phase < 0.5);
	const auto k = std::cos(2. * kPi * phase);
	const auto center = QPointF(rect.center().x(), rect.top() + 150. * s);
	const auto radius = 62. * s;
	const auto beat = double(pulse(position));
	auto halo = QRadialGradient(center, radius * (2. + 0.3 * beat));
	halo.setColorAt(0., QColor(205, 195, 255, 70 + int(50 * beat)));
	halo.setColorAt(1., QColor(205, 195, 255, 0));
	p.setPen(Qt::NoPen);
	p.setBrush(halo);
	p.drawEllipse(center, radius * 2.3, radius * 2.3);
	for (auto i = 0; i != 9; ++i) {
		const auto at = QPointF(
			rect.left() + (24. + (rect.width() / s - 48.) * Hash01(i, 5, 13)) * s,
			rect.top() + (64. + 150. * Hash01(i, 6, 13)) * s);
		const auto twinkle = 0.5 + 0.5 * std::sin(crl::now() / 500. + i * 1.7);
		p.setBrush(QColor(255, 255, 255, int(150 * twinkle)));
		p.drawEllipse(at, 1.6 * s, 1.6 * s);
	}
	p.setBrush(QColor(40, 40, 60, 210));
	p.drawEllipse(center, radius, radius);
	auto lit = QPainterPath();
	lit.moveTo(center.x(), center.y() - radius);
	lit.arcTo(QRectF(center.x() - radius, center.y() - radius, 2. * radius, 2. * radius), 90., waxing ? -180. : 180.);
	const auto half = radius * std::abs(k);
	if (half > 0.5) {
		lit.arcTo(QRectF(center.x() - half, center.y() - radius, 2. * half, 2. * radius), 270., ((k > 0.) == waxing) ? 180. : -180.);
	}
	lit.closeSubpath();
	auto surface = QRadialGradient(center - QPointF(radius * 0.3, radius * 0.3), radius * 1.6);
	surface.setColorAt(0., QColor(255, 255, 250));
	surface.setColorAt(1., QColor(190, 185, 215));
	p.setBrush(surface);
	p.drawPath(lit);
	static const auto names = std::array<std::pair<const char*, const char*>, 8>{{
		{ "Новолуние", "New moon" },
		{ "Растущий серп", "Waxing crescent" },
		{ "Первая четверть", "First quarter" },
		{ "Растущая луна", "Waxing gibbous" },
		{ "Полнолуние", "Full moon" },
		{ "Убывающая луна", "Waning gibbous" },
		{ "Последняя четверть", "Last quarter" },
		{ "Убывающий серп", "Waning crescent" },
	}};
	const auto &name = names[int(std::floor(phase * 8. + 0.5)) % 8];
	paintWidgetFooter(
		p,
		rect,
		Tr(name.first, name.second),
		Tr("освещённость ", "illumination ") + QString::number(int(std::round((1. - k) * 50.))) + u"%"_q,
		22.);
}

void LyricsWindow::paintHeatWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Thermometer, QColor(255, 110, 50), Tr("Температура", "Temperature"), QString());
	const auto rise = Smooth(sceneProgress(position, 6000));
	const auto beat = double(pulse(position));
	const auto degrees = 36.6 + 3.1 * rise + 0.2 * beat;
	const auto tube = QRectF(rect.left() + 40. * s, rect.top() + 74. * s, 18. * s, 126. * s);
	const auto bulb = QPointF(tube.center().x(), tube.bottom() + 12. * s);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 36));
	p.drawRoundedRect(tube, 9. * s, 9. * s);
	p.drawEllipse(bulb, 19. * s, 19. * s);
	const auto level = std::clamp((degrees - 35.) / 6., 0., 1.);
	const auto mercury = Mix(kOrange, kRed, rise);
	const auto column = QRectF(
		tube.left() + 5. * s,
		tube.bottom() - (tube.height() - 6. * s) * level,
		tube.width() - 10. * s,
		(tube.height() - 6. * s) * level + 8. * s);
	p.setBrush(mercury);
	p.drawRoundedRect(column, 4. * s, 4. * s);
	p.drawEllipse(bulb, (13. + 2. * beat) * s, (13. + 2. * beat) * s);
	for (auto k = 0; k != 6; ++k) {
		const auto y = tube.top() + 10. * s + (tube.height() - 20. * s) * k / 5.;
		p.setPen(QPen(QColor(255, 255, 255, 110), 1.4 * s));
		p.drawLine(QPointF(tube.right() + 6. * s, y), QPointF(tube.right() + ((k % 2) ? 12. : 18.) * s, y));
	}
	p.setFont(makeFont(58. * s, QFont::Bold));
	p.setPen(Mix(QColor(255, 255, 255), mercury, 0.35 * rise));
	drawText(
		p,
		QPointF(rect.left() + 100. * s, rect.top() + 150. * s),
		QLocale(Tr("ru", "en")).toString(degrees, 'f', 1) + QString::fromUtf8("°"));
	p.setFont(makeFont(15. * s));
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p, QPointF(rect.left() + 102. * s, rect.top() + 178. * s), Tr("норма 36,6°", "normal 36.6°"));
	paintWidgetFooter(
		p,
		rect,
		(_sceneCategory == Words::kFire) ? Tr("Жарко", "Hot") : (rise > 0.6) ? Tr("Жар", "Fever") : Tr("Растёт", "Rising"),
		(_sceneCategory == Words::kFire) ? Tr("становится горячо", "getting hot") : Tr("выше нормы", "above normal"),
		22.);
}

void LyricsWindow::paintLockWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Lock, QColor(190, 140, 50), Tr("Под замком", "Locked"), QString());
	// Four digits are typed, the code is wrong, the lock shakes and the dots clear.
	const auto cycle = std::fmod(std::max<std::int64_t>(position - _sceneStartMs, 0) / 1000., 4.2);
	const auto entered = std::min(4, int(cycle / 0.55));
	const auto wrong = cycle - 2.4;
	const auto shake = (wrong > 0. && wrong < 0.6) ? std::sin(wrong * 42.) * 7. * s * (1. - wrong / 0.6) : 0.;
	const auto center = QPointF(rect.center().x() + shake, rect.top() + 150. * s);
	const auto body = QRectF(center.x() - 44. * s, center.y() - 26. * s, 88. * s, 68. * s);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(255, 255, 255, 220), 9. * s, Qt::SolidLine, Qt::FlatCap));
	p.drawArc(QRectF(center.x() - 26. * s, body.top() - 40. * s, 52. * s, 80. * s), 0, 180 * 16);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 235));
	p.drawRoundedRect(body, 16. * s, 16. * s);
	p.setBrush(QColor(30, 30, 36));
	p.drawEllipse(QPointF(center.x(), body.center().y() - 4. * s), 8. * s, 8. * s);
	p.drawRoundedRect(QRectF(center.x() - 3. * s, body.center().y(), 6. * s, 16. * s), 3. * s, 3. * s);
	const auto failed = (wrong > 0.);
	for (auto k = 0; k != 4; ++k) {
		const auto dot = QPointF(rect.center().x() + (k - 1.5) * 26. * s + shake, rect.top() + 226. * s);
		const auto filled = !failed ? (k < entered) : (wrong < 0.6);
		p.setPen(QPen(failed ? QColor(255, 110, 125) : QColor(255, 255, 255, 200), 1.6 * s));
		p.setBrush(filled ? QBrush(failed ? QColor(255, 110, 125) : QColor(255, 255, 255)) : QBrush(Qt::NoBrush));
		p.drawEllipse(dot, 7. * s, 7. * s);
	}
	paintWidgetFooter(
		p,
		rect,
		(_sceneCategory == Words::kSecret) ? sceneTitle(Tr("Секрет", "Secret")) : Tr("Закрыто", "Locked"),
		failed ? Tr("неверный код", "wrong passcode") : Tr("введите код", "enter passcode"),
		22.);
}

void LyricsWindow::paintNoteWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(
		p,
		rect,
		KaraokeIcon::Pencil,
		QColor(235, 170, 40),
		Tr("Заметка", "Note"),
		QTime::currentTime().toString(u"HH:mm"_q));
	// A scene writes down the line it is about, between the scenes it is the chorus.
	auto chorus = false;
	auto quote = _sceneCategory ? sceneLineText() : QString();
	if (quote.isEmpty() && _analysis && !_analysis->chorus.empty()) {
		quote = chorusLine(_analysis->chorus.front().startMs);
		chorus = !quote.isEmpty();
	}
	if (quote.isEmpty()) {
		quote = sceneLineText();
	}
	if (quote.isEmpty()) {
		quote = _title;
	}
	const auto words = quote.split(QChar(u' '), Qt::SkipEmptyParts);
	const auto typed = std::min(
		int(words.size()),
		1 + int(sceneProgress(position, 300 * std::max(1, int(words.size()))) * words.size()));
	const auto caret = (crl::now() / 500) % 2;
	const QString text = QString::fromUtf8("«") + words.mid(0, typed).join(QChar(u' '))
		+ ((typed < int(words.size())) ? (caret ? u"|"_q : QString()) : QString::fromUtf8("»"));
	const auto place = QRectF(rect.left() + 24. * s, rect.top() + 72. * s, rect.width() - 48. * s, rect.height() - 146. * s);
	auto size = 30.;
	while (size > 17. && QFontMetricsF(makeFont(size * s, QFont::DemiBold)).boundingRect(place, Qt::TextWordWrap, quote + u"«»"_q).height() > place.height()) {
		size -= 1.;
	}
	p.setFont(makeFont(size * s, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255, 240));
	drawText(
		p,
		place,
		Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
		text);
	paintWidgetFooter(
		p,
		rect,
		chorus ? Tr("Припев", "Chorus") : Tr("Строка", "Line"),
		_artist.isEmpty() ? _title : (_artist + QString::fromUtf8(" — ") + _title),
		20.);
}

void LyricsWindow::paintStoppedClockWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Clock, QColor(235, 80, 90), Tr("Время", "Time"), QString());
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.47);
	const auto radius = std::min(rect.width(), rect.height()) * 0.24;
	p.setPen(QPen(QColor(255, 255, 255, 70), 1.6 * s));
	p.setBrush(QColor(255, 255, 255, 18));
	p.drawEllipse(center, radius, radius);
	for (auto k = 0; k != 12; ++k) {
		const auto angle = k * kPi / 6.;
		const auto dir = QPointF(std::sin(angle), -std::cos(angle));
		p.setPen(QPen(QColor(255, 255, 255, 150), 2. * s, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(center + dir * radius * 0.82, center + dir * radius * 0.93);
	}
	const auto frozen = double(_sceneStartMs % 43200000) / 1000.;
	const auto tremble = std::sin(crl::now() / 60.) * 0.004 * (1. + pulse(position));
	const auto hand = [&](double turns, double length, double width, QColor color) {
		const auto angle = turns * 2. * kPi;
		p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(center, center + QPointF(std::sin(angle), -std::cos(angle)) * length);
	};
	hand(frozen / 43200., radius * 0.5, 3.6 * s, QColor(255, 255, 255));
	hand(std::fmod(frozen / 3600., 1.), radius * 0.74, 2.8 * s, QColor(255, 255, 255));
	hand(0.6 + tremble, radius * 0.84, 1.4 * s, QColor(255, 80, 90));
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 80, 90));
	p.drawEllipse(center, 3.6 * s, 3.6 * s);
	paintWidgetFooter(p, rect, Tr("Стоп", "Stop"), Tr("время остановилось", "time has stopped"), 22.);
}

void LyricsWindow::paintAlarmWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Alarm, QColor(255, 150, 40), Tr("Будильник", "Alarm"), QString());
	// Asleep: the alarm goes off the schedule and the silence comes on; in the morning it is the other way round.
	const auto morning = (_sceneCategory == Words::kMorning);
	const auto asleep = (_sceneCategory == Words::kSleep);
	const auto turned = [&](double delay) {
		return Smooth((sceneProgress(position, 3000) * 3. - delay) / 0.4);
	};
	const auto on = morning ? turned(1.) : asleep ? (1. - turned(1.)) : 1.;
	const auto quiet = morning ? (1. - turned(1.6)) : asleep ? turned(1.6) : 0.;
	const auto ringing = morning && (on > 0.9);
	p.setFont(makeFont(52. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255, int(135 + 120 * on)));
	drawText(p, QPointF(rect.left() + 22. * s + (ringing ? 1.5 * s * std::sin(crl::now() / 28.) : 0.), rect.top() + 126. * s), u"07:00"_q);
	paintToggle(p, QRectF(rect.right() - 80. * s, rect.top() + 90. * s, 56. * s, 32. * s), on);
	const auto row = QRectF(rect.left() + 18. * s, rect.top() + 156. * s, rect.width() - 36. * s, 54. * s);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 30));
	p.drawRoundedRect(row, 16. * s, 16. * s);
	PaintKaraokeIcon(p, KaraokeIcon::Moon, QRectF(row.left() + 14. * s, row.center().y() - 10. * s, 20. * s, 20. * s), QColor(200, 190, 255));
	p.setFont(makeFont(16. * s, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255));
	drawText(p, row.adjusted(44. * s, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, Tr("Не беспокоить", "Do not disturb"));
	paintToggle(p, QRectF(row.right() - 64. * s, row.center().y() - 14. * s, 50. * s, 28. * s), quiet);
	auto wake = QTime::currentTime().secsTo(QTime(7, 0));
	if (wake < 0) {
		wake += 24 * 3600;
	}
	paintWidgetFooter(
		p,
		rect,
		morning ? Tr("Доброе утро", "Good morning") : asleep ? Tr("Тихий режим", "Quiet mode") : Tr("Подъём в 07:00", "Wake up at 07:00"),
		morning
			? Tr("пора вставать", "time to get up")
			: asleep
			? Tr("будильник не разбудит", "the alarm stays silent")
			: (Tr("через ", "in ") + QString::number(wake / 3600) + Tr(" ч ", " h ") + QString::number((wake % 3600) / 60) + Tr(" мин", " min")),
		20.);
}

void LyricsWindow::paintRemindersWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	const auto chorus = (_analysis && !_analysis->chorus.empty()) ? _analysis->chorus.front().startMs : (_duration / 2);
	struct Row {
		QString text;
		bool done = false;
	};
	const auto rows = std::array<Row, 3>{ {
		{ (_sceneCategory == Words::kWish) ? sceneTitle(Tr("Загадать желание", "Make a wish")) : Tr("Спеть вслух", "Sing out loud"), false },
		{ Tr("Дождаться припева", "Wait for the chorus"), position >= chorus },
		{ Tr("Дослушать до конца", "Listen to the end"), _duration > 0 && position >= _duration - 3000 },
	} };
	auto open = 0;
	for (const auto &row : rows) {
		open += row.done ? 0 : 1;
	}
	paintWidgetHeader(p, rect, KaraokeIcon::List, QColor(255, 150, 40), Tr("Напоминания", "Reminders"), QString::number(open));
	const auto step = std::min(64. * s, (rect.height() - 110. * s) / 3.);
	for (auto k = 0; k != 3; ++k) {
		const auto y = rect.top() + 104. * s + step * k;
		const auto mark = QPointF(rect.left() + 38. * s, y);
		const auto accent = QColor(255, 180, 90);
		p.setPen(QPen(accent, 2.2 * s));
		p.setBrush(rows[k].done ? QBrush(accent) : QBrush(Qt::NoBrush));
		p.drawEllipse(mark, 12. * s, 12. * s);
		if (rows[k].done) {
			auto check = QPainterPath();
			check.moveTo(mark + QPointF(-5. * s, 0.));
			check.lineTo(mark + QPointF(-1.3 * s, 4. * s));
			check.lineTo(mark + QPointF(5.5 * s, -4. * s));
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(QColor(40, 26, 12), 2.4 * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			p.drawPath(check);
		}
		const auto star = !k && (_sceneCategory == Words::kWish);
		const auto font = makeFont(18. * s, k ? QFont::DemiBold : QFont::Bold);
		const auto textLeft = mark.x() + 26. * s;
		p.setFont(font);
		p.setPen(QColor(255, 255, 255, rows[k].done ? 140 : 240));
		drawText(p, QPointF(textLeft, y + 6.5 * s), QFontMetrics(font).elidedText(rows[k].text, Qt::ElideRight, int(rect.right() - textLeft - (star ? 54. : 22.) * s)));
		if (star) {
			const auto size = (22. + 4. * pulse(position)) * s;
			p.save();
			p.translate(rect.right() - 36. * s, y);
			p.scale(size / (22. * s), size / (22. * s));
			PaintKaraokeIcon(p, KaraokeIcon::Star, QRectF(-11. * s, -11. * s, 22. * s, 22. * s), QColor(255, 206, 90));
			p.restore();
		}
		if (k < 2) {
			p.setPen(QPen(QColor(255, 255, 255, 30), 1. * s));
			p.drawLine(QPointF(textLeft, y + step / 2.), QPointF(rect.right() - 24. * s, y + step / 2.));
		}
	}
}

void LyricsWindow::paintGeoWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Pin, QColor(52, 190, 90), Tr("Расстояние", "Distance"), QString());
	const auto progress = Smooth(sceneProgress(position, 7000));
	const auto distance = std::max(0., 38. * (1. - progress));
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.48);
	for (auto k = 0; k != 2; ++k) {
		const auto phase = std::fmod(crl::now() / 2200. + k * 0.5, 1.);
		const auto radius = rect.height() * 0.25 * phase + 8. * s;
		p.setPen(QPen(QColor(255, 255, 255, int(80 * (1. - phase))), 1.6 * s));
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(center, radius, radius);
	}
	const auto gap = std::max(rect.width() * 0.3 * (distance / 38.), 11. * s);
	const auto me = center - QPointF(gap, 0.);
	const auto you = center + QPointF(gap, 0.);
	p.setPen(QPen(QColor(255, 255, 255, 110), 2. * s, Qt::DotLine, Qt::RoundCap));
	p.drawLine(me, you);
	const auto dot = [&](QPointF at, QColor color, const QString &name) {
		p.setPen(QPen(QColor(255, 255, 255), 3. * s));
		p.setBrush(color);
		p.drawEllipse(at, 14. * s, 14. * s);
		p.setFont(makeFont(15. * s, QFont::DemiBold));
		p.setPen(QColor(255, 255, 255, 200));
		drawText(p, QRectF(at.x() - 40. * s, at.y() - 44. * s, 80. * s, 20. * s), Qt::AlignCenter, name);
	};
	if (gap > 22. * s) {
		dot(me, QColor(70, 140, 255), Tr("Я", "Me"));
		dot(you, QColor(255, 100, 165), Tr("Ты", "You"));
	} else {
		dot(me, QColor(70, 140, 255), QString());
		dot(you, QColor(255, 100, 165), QString());
	}
	const auto meters = int(std::ceil(distance));
	paintWidgetFooter(
		p,
		rect,
		(distance < 1.) ? sceneTitle(Tr("Совсем рядом", "Right here")) : (QString::number(meters) + Tr(" м", " m")),
		(distance < 1.) ? Tr("расстояние 0 м", "0 m away") : Tr("всё ближе", "getting closer"),
		24.);
}

void LyricsWindow::paintCompassWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Compass, QColor(235, 80, 90), Tr("Компас", "Compass"), QString());
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.47);
	const auto radius = std::min(rect.width(), rect.height()) * 0.25;
	p.setPen(QPen(QColor(255, 255, 255, 80), 1.6 * s));
	p.setBrush(QColor(0, 0, 0, 50));
	p.drawEllipse(center, radius, radius);
	p.setFont(makeFont(12. * s, QFont::Bold));
	const auto letters = std::array<QString, 4>{ Tr("С", "N"), Tr("В", "E"), Tr("Ю", "S"), Tr("З", "W") };
	for (auto k = 0; k != 4; ++k) {
		const auto angle = k * kPi / 2.;
		const auto at = center + QPointF(std::sin(angle), -std::cos(angle)) * radius * 0.74;
		p.setPen(k ? QColor(255, 255, 255, 170) : QColor(255, 90, 90));
		drawText(p, QRectF(at.x() - 10. * s, at.y() - 9. * s, 20. * s, 18. * s), Qt::AlignCenter, letters[k]);
	}
	const auto t = crl::now() / 1000.;
	const auto lost = (_sceneCategory == Words::kLost);
	const auto angle = lost ? (std::sin(t * 1.7) * 0.9 + std::sin(t * 4.3) * 0.35) : (0.1 * std::sin(t * 1.3));
	const auto dir = QPointF(std::sin(angle), -std::cos(angle));
	auto north = QPainterPath();
	north.moveTo(center + dir * radius * 0.6);
	north.lineTo(center + QPointF(-dir.y(), dir.x()) * 6. * s);
	north.lineTo(center - QPointF(-dir.y(), dir.x()) * 6. * s);
	north.closeSubpath();
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 80, 90));
	p.drawPath(north);
	auto south = QPainterPath();
	south.moveTo(center - dir * radius * 0.6);
	south.lineTo(center + QPointF(-dir.y(), dir.x()) * 6. * s);
	south.lineTo(center - QPointF(-dir.y(), dir.x()) * 6. * s);
	south.closeSubpath();
	p.setBrush(QColor(255, 255, 255, 200));
	p.drawPath(south);
	paintWidgetFooter(p, rect, lost ? Tr("Поиск", "Searching") : (_sceneCategory == Words::kRoad || _sceneCategory == Words::kSea) ? Tr("В пути", "On the way") : Tr("Север", "North"), lost ? Tr("стрелка сбилась", "the needle is lost") : Tr("держим курс", "on course"), 20.);
}

void LyricsWindow::paintSearchWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Search, QColor(120, 130, 150), Tr("Поиск", "Search"), QString());
	auto query = sceneWord().section(QChar(u' '), -1).toLower();
	if (query.isEmpty()) {
		query = _data.keyword;
	}
	const auto progress = sceneProgress(position, 4000);
	const auto typed = query.left(int(std::ceil(query.size() * std::min(1., progress * 2.5))));
	const auto field = QRectF(rect.left() + 18. * s, rect.top() + 68. * s, rect.width() - 36. * s, 42. * s);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 38));
	p.drawRoundedRect(field, 14. * s, 14. * s);
	PaintKaraokeIcon(p, KaraokeIcon::Search, QRectF(field.left() + 13. * s, field.center().y() - 9. * s, 18. * s, 18. * s), QColor(255, 255, 255, 170));
	p.setFont(makeFont(17. * s, QFont::DemiBold));
	p.setPen(QColor(255, 255, 255));
	const auto cursor = (std::fmod(crl::now() / 500., 2.) < 1.) ? u"|"_q : QString();
	drawText(p, field.adjusted(40. * s, 0, -10. * s, 0), Qt::AlignLeft | Qt::AlignVCenter, typed + cursor);
	// The search is real: the lines of this song with the same word.
	auto found = std::vector<int>();
	const auto normalized = Lyrics::NormalizedWord(query);
	const auto stem = normalized.left(std::max(3, int(normalized.size()) - 2));
	if (!stem.isEmpty()) {
		for (auto i = 0; i != int(_data.lines.size()); ++i) {
			const auto &words = _data.lines[i].words;
			if (std::any_of(words.begin(), words.end(), [&](const Lyrics::Word &word) {
				return Lyrics::NormalizedWord(word.text).startsWith(stem);
			})) {
				found.push_back(i);
			}
		}
	}
	const auto searching = progress < 0.45;
	if (searching) {
		const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.56);
		for (auto k = 0; k != 8; ++k) {
			const auto angle = k * kPi / 4. + crl::now() / 160.;
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255, 60 + k * 24));
			p.drawEllipse(center + QPointF(std::cos(angle), std::sin(angle)) * 16. * s, 3.4 * s, 3.4 * s);
		}
	} else {
		const auto font = makeFont(16. * s);
		const auto timeFont = makeFont(14. * s, QFont::DemiBold);
		for (auto k = 0; k != 3 && k < int(found.size()); ++k) {
			const auto &line = _data.lines[found[k]];
			const auto y = rect.top() + (142. + 35. * k) * s;
			const auto at = std::max<std::int64_t>(line.ms, 0) / 1000;
			p.setFont(timeFont);
			p.setPen(QColor(255, 255, 255, 140));
			drawText(p, QPointF(rect.left() + 24. * s, y), QString::number(at / 60) + u":"_q + QString::number(at % 60).rightJustified(2, QChar(u'0')));
			p.setFont(font);
			p.setPen(QColor(255, 255, 255, 230));
			drawText(p, QPointF(rect.left() + 68. * s, y), QFontMetrics(font).elidedText(line.text, Qt::ElideRight, int(rect.width() - 92. * s)));
		}
	}
	paintWidgetFooter(
		p,
		rect,
		searching
			? Tr("Ищем…", "Searching…")
			: found.empty()
			? Tr("Ничего не найдено", "Nothing found")
			: (Tr("Строк: ", "Lines: ") + QString::number(found.size())),
		Tr("в тексте этой песни", "in the lyrics of this song"),
		20.);
}

void LyricsWindow::paintMissedListWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Phone, QColor(255, 69, 78), Tr("Пропущенные", "Missed calls"), u"3"_q);
	const auto now = QTime::currentTime();
	const auto progress = sceneProgress(position, 2500);
	const auto step = (rect.height() - 86. * s) / 3.;
	const auto opacity = p.opacity();
	for (auto k = 0; k != 3; ++k) {
		const auto appear = Smooth((progress * 2.5 - k * 0.5) / 0.6);
		if (appear <= 0.) {
			continue;
		}
		const auto row = QRectF(rect.left() + 16. * s + (1. - appear) * 30. * s, rect.top() + 70. * s + step * k, rect.width() - 32. * s, step - 9. * s);
		p.setOpacity(opacity * appear);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, 30));
		p.drawRoundedRect(row, 17. * s, 17. * s);
		const auto icon = QPointF(row.left() + 32. * s, row.center().y());
		p.setBrush(QColor(255, 69, 78, 230));
		p.drawEllipse(icon, 18. * s, 18. * s);
		PaintKaraokeIcon(p, KaraokeIcon::Phone, QRectF(icon.x() - 10. * s, icon.y() - 10. * s, 20. * s, 20. * s), QColor(255, 255, 255));
		const auto font = makeFont(16. * s, QFont::Bold);
		p.setFont(font);
		p.setPen(QColor(255, 255, 255));
		drawText(p, QPointF(row.left() + 62. * s, row.center().y() - 3. * s), QFontMetrics(font).elidedText(Tr("Пропущенный вызов", "Missed call"), Qt::ElideRight, int(row.width() - 74. * s)));
		p.setFont(makeFont(14. * s));
		p.setPen(QColor(255, 255, 255, 165));
		drawText(p, QPointF(row.left() + 62. * s, row.center().y() + 17. * s), now.addSecs(-60 * (2 + 7 * k)).toString(u"HH:mm"_q));
	}
	p.setOpacity(opacity);
}

void LyricsWindow::paintPhoneWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Phone, QColor(52, 190, 90), Tr("Телефон", "Phone"), QString());
	const auto center = QPointF(rect.center().x(), rect.top() + rect.height() * 0.38);
	const auto radius = rect.height() * 0.105;
	for (auto k = 0; k != 2; ++k) {
		const auto phase = std::fmod(crl::now() / 1600. + k * 0.5, 1.);
		p.setPen(QPen(QColor(255, 255, 255, int(130 * (1. - phase))), 2. * s));
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(center, radius * (1. + 0.55 * phase), radius * (1. + 0.55 * phase));
	}
	paintAvatar(p, center, radius, QColor(110, 130, 220));
	const auto centered = [&](double top, double height, const QFont &font, QColor color, const QString &text) {
		p.setFont(font);
		p.setPen(color);
		drawText(p, QRectF(rect.left(), top, rect.width(), height), Qt::AlignCenter, QFontMetrics(font).elidedText(text, Qt::ElideRight, int(rect.width() - 48. * s)));
	};
	centered(rect.top() + rect.height() * 0.53, 28. * s, makeFont(20. * s, QFont::Bold), QColor(255, 255, 255), (_sceneCategory == Words::kCalls) ? sceneTitle(Tr("Звонок", "Call")) : _artist);
	centered(rect.top() + rect.height() * 0.62, 22. * s, makeFont(15. * s), QColor(255, 255, 255, 165), Tr("входящий вызов", "incoming call"));
	const auto button = [&](double x, QColor color, double angle) {
		const auto shake = angle ? 0. : 9. * std::sin(crl::now() / 45.) * std::max(0., std::sin(crl::now() / 500.));
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawEllipse(QPointF(x, rect.bottom() - 48. * s), 27. * s, 27. * s);
		p.save();
		p.translate(x, rect.bottom() - 48. * s);
		p.rotate(angle + shake);
		PaintKaraokeIcon(p, KaraokeIcon::Phone, QRectF(-14. * s, -14. * s, 28. * s, 28. * s), QColor(255, 255, 255));
		p.restore();
	};
	button(rect.center().x() - 66. * s, QColor(255, 69, 78), 135.);
	button(rect.center().x() + 66. * s, QColor(52, 199, 89), 0.);
}

void LyricsWindow::paintStepsWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Steps, QColor(52, 190, 90), Tr("Шаги", "Steps"), QString());
	const auto steps = int(std::max<std::int64_t>(0, position) / 1000. * (1.6 + 1.4 * _energySmooth)) + 240;
	auto text = QString::number(steps);
	if (text.size() > 3) {
		text.insert(text.size() - 3, QChar(0x202F));
	}
	p.setFont(makeFont(50. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(rect.left() + 22. * s, rect.top() + 124. * s), text);
	const auto area = QRectF(rect.left() + 22. * s, rect.top() + 140. * s, rect.width() - 44. * s, rect.bottom() - 52. * s - rect.top() - 140. * s);
	const auto bars = 18;
	const auto step = area.width() / bars;
	p.setPen(Qt::NoPen);
	for (auto i = 0; i != bars; ++i) {
		const auto at = position - (bars - 1 - i) * 500;
		const auto level = (_analysis && _analysis->ok && at >= 0) ? _analysis->energyAt(at) : 0.3f;
		const auto h = std::max(4. * s, area.height() * (0.15 + 0.85 * level));
		p.setBrush((i == bars - 1) ? QColor(120, 220, 140) : QColor(255, 255, 255, 170));
		p.drawRoundedRect(QRectF(area.left() + step * i + step * 0.2, area.bottom() - h, step * 0.6, h), step * 0.3, step * 0.3);
	}
	p.setFont(makeFont(15. * s));
	p.setPen(QColor(255, 255, 255, 165));
	drawText(p, QPointF(rect.left() + 24. * s, rect.bottom() - 22. * s), Tr("шагов под этот трек", "steps to this track"));
}

void LyricsWindow::paintDotsWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Dots, QColor(255, 140, 60), Tr("Счёт", "Count"), QString());
	auto number = 0;
	const auto line = (_sceneWordLine >= 0) ? _sceneWordLine : _sceneLine;
	if (line >= 0 && line < int(_data.lines.size())) {
		for (const auto &word : _data.lines[line].words) {
			number = std::max(number, Words::NumberValue(Lyrics::NormalizedWord(word.text)));
		}
	}
	if (number <= 0) {
		number = 12;
	}
	const auto shown = int(std::round(number * Smooth(sceneProgress(position, 2500))));
	p.setFont(makeFont(48. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255));
	const auto label = QString::number(shown);
	drawText(p, QPointF(rect.right() - 24. * s - QFontMetricsF(makeFont(48. * s, QFont::Bold)).horizontalAdvance(label), rect.top() + 120. * s), label);
	const auto dots = std::min(number, 60);
	const auto columns = 10;
	const auto cell = (rect.width() - 44. * s) / columns;
	for (auto k = 0; k != dots; ++k) {
		const auto x = rect.left() + 22. * s + cell * (k % columns) + cell / 2.;
		const auto y = rect.top() + 140. * s + cell * (k / columns) + cell / 2.;
		const auto lit = (k * number / std::max(1, dots)) < shown;
		p.setPen(Qt::NoPen);
		p.setBrush(lit ? QColor(255, 255, 255) : QColor(255, 255, 255, 40));
		p.drawEllipse(QPointF(x, y), cell * 0.3, cell * 0.3);
	}
}

void LyricsWindow::paintStopwatchWidget(QPainter &p, const QRectF &rect, std::int64_t position) {
	const auto s = _geometry.unit;
	paintGlass(p, rect, position);
	paintWidgetHeader(p, rect, KaraokeIcon::Stopwatch, QColor(255, 150, 40), Tr("Секундомер", "Stopwatch"), QString());
	const auto two = [](std::int64_t value) {
		return QString::number(value).rightJustified(2, QChar(u'0'));
	};
	const auto at = std::max<std::int64_t>(position, 0);
	p.setFont(makeFont(50. * s, QFont::Bold));
	p.setPen(QColor(255, 255, 255));
	drawText(p, QPointF(rect.left() + 22. * s, rect.top() + 120. * s), QString::number(at / 60000) + u":"_q + two((at / 1000) % 60) + u"."_q + two((at / 10) % 100));
	const auto rail = QRectF(rect.left() + 24. * s, rect.top() + 142. * s, rect.width() - 48. * s, 8. * s);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, 42));
	p.drawRoundedRect(rail, 4. * s, 4. * s);
	p.setBrush(QColor(255, 170, 70));
	p.drawRoundedRect(QRectF(rail.topLeft(), QSizeF(std::max(rail.height(), rail.width() * std::clamp(double(at) / std::max<std::int64_t>(_duration, 1), 0., 1.)), rail.height())), 4. * s, 4. * s);
	auto shown = 0;
	const auto font = makeFont(15. * s, QFont::DemiBold);
	p.setFont(font);
	for (auto i = int(_data.lines.size()) - 1; _data.synced && i >= 0 && shown != 3; --i) {
		const auto &line = _data.lines[i];
		if (line.endMs > position || line.endMs <= line.ms) {
			continue;
		}
		const auto y = rect.top() + (182. + 25. * shown) * s;
		p.setPen(QColor(255, 255, 255, shown ? 140 : 225));
		drawText(p, QPointF(rect.left() + 24. * s, y), Tr("Строка ", "Line ") + QString::number(i + 1));
		const auto spent = line.endMs - line.ms;
		const auto value = QString::number(spent / 1000) + u"."_q + two((spent / 10) % 100) + Tr(" с", " s");
		drawText(p, QPointF(rect.right() - 24. * s - QFontMetricsF(font).horizontalAdvance(value), y), value);
		++shown;
	}
	const auto left = std::max<std::int64_t>(_duration - at, 0) / 1000;
	paintWidgetFooter(p, rect, QString::fromUtf8("−") + QString::number(left / 60) + u":"_q + two(left % 60), Tr("до конца трека", "until the end"), 20.);
}

QString LyricsWindow::translationTarget() const {
	const auto id = Lang::GetInstance().id();
	if (id.startsWith(u"ru"_q) || Lang::GetInstance().baseId().startsWith(u"ru"_q)) {
		return u"ru"_q;
	} else if (id.startsWith(u"uk"_q)) {
		return u"uk"_q;
	}
	return u"en"_q;
}

void LyricsWindow::renderTranslation(QPainter &p, const LineLayout &line, QPointF at, QColor color) const {
	const auto s = _geometry.unit;
	auto document = QTextDocument();
	document.setDefaultFont(_translationFont);
	document.setDocumentMargin(0.);
	const auto centered = KStyle().centered;
	document.setTextWidth(std::min(_geometry.lyrics.width(), (centered || !_geometry.cards || _geometry.lyricsPlaced) ? _geometry.lyrics.width() : 640. * s) - 18. * s);
	if (centered) {
		auto option = document.defaultTextOption();
		option.setAlignment(Qt::AlignHCenter);
		document.setDefaultTextOption(option);
	}
	document.setDefaultStyleSheet(u"b { font-weight: 700; }"_q);
	document.setHtml(line.translationHtml);
	p.save();
	p.translate(at);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(color.red(), color.green(), color.blue(), centered ? 0 : (color.alpha() / 2)));
	p.drawRoundedRect(QRectF(0., 2. * s, 3. * s, document.size().height() - 4. * s), 1.5 * s, 1.5 * s);
	p.translate((centered ? 9. : 18.) * s, 0.);
	auto context = QAbstractTextDocumentLayout::PaintContext();
	context.palette.setColor(QPalette::Text, color);
	document.documentLayout()->draw(&p, context);
	p.restore();
}

void LyricsWindow::requestTranslation() {
	if (!_everShown || _demo) {
		return;
	}
	if (!WhiteSettings::getInstance().musicLyricsTranslate() || !_data.hasData || _data.lines.empty()) {
		return;
	}
	const auto target = translationTarget();
	auto lines = std::vector<QString>();
	lines.reserve(_data.lines.size());
	for (const auto &line : _data.lines) {
		lines.push_back(line.text);
	}
	if (Lyrics::LooksLike(lines, target)) {
		return;
	}
	auto keys = std::vector<QString>();
	auto seen = QSet<QString>();
	for (const auto &line : _data.lines) {
		for (const auto &word : line.words) {
			const auto normalized = Lyrics::NormalizedWord(word.text);
			const auto special = word.keyword || word.accent || (Words::WordEffect(normalized) != Words::Effect::None);
			if (special && normalized.size() >= 3 && !seen.contains(normalized) && keys.size() < 40) {
				seen.insert(normalized);
				keys.push_back(word.text.trimmed());
			}
		}
	}
	static auto cache = std::map<QString, Lyrics::Translation>();
	const auto cacheKey = _artist + u"\n"_q + _title + u"\n"_q + target + u"\n"_q + QString::number(lines.size());
	if (const auto it = cache.find(cacheKey); it != cache.end()) {
		_translation = it->second;
		_layoutSize = QSize();
		return;
	}
	const auto generation = ++_translationGeneration;
	const auto weak = QPointer<LyricsWindow>(this);
	crl::async([=] {
		auto result = Lyrics::TranslateSync(lines, keys, target);
		crl::on_main([=, result = std::move(result)]() mutable {
			const auto strong = weak.data();
			if (!strong || generation != strong->_translationGeneration || !result.ok) {
				return;
			}
			cache[cacheKey] = result;
			strong->_translation = std::move(result);
			strong->_layoutSize = QSize();
			strong->scheduleHiddenLayout();
			strong->update();
		});
	});
}

void LyricsWindow::prewarm() {
	if (_layoutSize != size()) {
		relayout();
	}
	if (_lines.empty()) {
		return;
	}
	const auto active = std::max(0, activeIndex(position() + _lyricsOffset + kScrollLeadMs));
	for (auto i = std::max(0, active - 1); i < std::min(int(_lines.size()), active + 4); ++i) {
		ensureCache(i, false);
	}
}

void LyricsWindow::prepareTransition() {
	prewarm();
	const auto ratio = style::DevicePixelRatio();
	auto frame = QImage(size() * ratio, QImage::Format_ARGB32_Premultiplied);
	frame.setDevicePixelRatio(ratio);
	frame.fill(Qt::transparent);
	{
		auto q = QPainter(&frame);
		paintContent(q);
	}
	auto small = frame.scaled(
		std::max(1, frame.width() / 14),
		std::max(1, frame.height() / 14),
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation);
	small.setDevicePixelRatio(1.);
	small = SafeBlur(std::move(small), 2);
	auto soft = small.scaled(frame.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	soft.setDevicePixelRatio(ratio);
	_transitionBlur = Ui::PixmapFromImage(std::move(soft));
	_transitionSharp = Ui::PixmapFromImage(std::move(frame));
}

int LyricsWindow::lineAt(QPoint point) const {
	const auto &area = _geometry.lyrics;
	if (!area.contains(point) || bigWords()) {
		return -1;
	}
	const auto anchor = anchorY();
	for (auto i = 0; i != int(_lines.size()); ++i) {
		const auto y = anchor + lineTop(i) - _scroll;
		if (point.y() >= y - 6 && point.y() <= y + _lines[i].height + 6) {
			return i;
		}
	}
	return -1;
}

LyricsWindow::Control LyricsWindow::controlAt(QPoint point) const {
	const auto &g = _geometry;
	const auto at = QPointF(point);
	const auto inflate = [&](const QRectF &r) {
		return r.marginsAdded(QMarginsF(0., 8. * g.unit, 0., 8. * g.unit));
	};
	if (g.close.contains(at)) {
		return Control::Close;
	} else if (const auto pill = pillRect(); ElementShown(KStyle(), Element::Island) && pill.contains(at)) {
		if (_pillExpand > 0.85) {
			const auto buttons = pillButtons(pill);
			if (buttons.previous.contains(at)) {
				return Control::PillPrevious;
			} else if (buttons.play.contains(at)) {
				return Control::PillPlay;
			} else if (buttons.next.contains(at)) {
				return Control::PillNext;
			}
		}
		return Control::Pill;
	} else if (!g.playerCard.isEmpty()) {
		if (_profileState && _profileState() >= 0 && g.save.contains(at)) {
			return Control::Save;
		} else if (g.playPause.contains(at)) {
			return Control::PlayPause;
		} else if (g.previous.contains(at)) {
			return Control::Previous;
		} else if (g.next.contains(at)) {
			return Control::Next;
		} else if (g.repeat.contains(at)) {
			return Control::Repeat;
		} else if (g.order.contains(at)) {
			return Control::Order;
		} else if (g.volumeIcon.contains(at)) {
			return Control::VolumeIcon;
		} else if (inflate(g.volume).contains(at)) {
			return Control::Volume;
		} else if (inflate(g.seek).contains(at)) {
			return Control::Seek;
		}
	}
	return (_data.synced && ElementShown(KStyle(), Element::Lyrics) && lineAt(point) >= 0)
		? Control::Line
		: Control::None;
}

void LyricsWindow::updateDrag(QPoint point) {
	const auto &bar = (_pressed == Control::Seek) ? _geometry.seek : _geometry.volume;
	if (bar.width() <= 0.) {
		return;
	}
	_dragValue = std::clamp((point.x() - bar.left()) / bar.width(), 0., 1.);
	if (_pressed == Control::Volume) {
		auto &settings = Core::App().settings();
		if (_dragValue > 0.) {
			settings.setRememberedSongVolume(_dragValue);
		}
		settings.setSongVolume(_dragValue);
		if (const auto mixer = Media::Player::mixer()) {
			mixer->setSongVolume(_dragValue);
		}
	}
	update();
}

void LyricsWindow::activate(Control control, QPoint point) {
	const auto player = Media::Player::instance();
	const auto type = AudioMsgId::Type::Song;
	auto &settings = Core::App().settings();
	switch (control) {
	case Control::Close:
		toggle(false);
		break;
	case Control::Previous:
	case Control::PillPrevious:
		player->previous(type);
		break;
	case Control::PlayPause:
	case Control::PillPlay:
		player->playPause(type);
		break;
	case Control::Next:
	case Control::PillNext:
		player->next(type);
		break;
	case Control::Repeat:
		settings.setPlayerRepeatMode([&] {
			switch (settings.playerRepeatMode()) {
			case Media::RepeatMode::None: return Media::RepeatMode::One;
			case Media::RepeatMode::One: return Media::RepeatMode::All;
			case Media::RepeatMode::All: return Media::RepeatMode::None;
			}
			return Media::RepeatMode::None;
		}());
		Core::App().saveSettingsDelayed();
		break;
	case Control::Order:
		settings.setPlayerOrderMode([&] {
			switch (settings.playerOrderMode()) {
			case Media::OrderMode::Default: return Media::OrderMode::Reverse;
			case Media::OrderMode::Reverse: return Media::OrderMode::Shuffle;
			case Media::OrderMode::Shuffle: return Media::OrderMode::Default;
			}
			return Media::OrderMode::Default;
		}());
		Core::App().saveSettingsDelayed();
		break;
	case Control::Save:
		if (_toggleProfile && _profileState) {
			const auto before = _profileState();
			_toggleProfile();
			const auto track = _artist.isEmpty()
				? _title
				: (_artist + QString::fromUtf8(" — ") + _title);
			if (before == 0) {
				showToast(ToastKind::Saved, Tr("МУЗЫКА", "MUSIC"), Tr("Добавлено в профиль", "Added to profile"), track);
			} else if (before == 1) {
				showToast(ToastKind::Removed, Tr("МУЗЫКА", "MUSIC"), Tr("Убрано из профиля", "Removed from profile"), track);
			}
		}
		break;
	case Control::VolumeIcon: {
		const auto volume = (settings.songVolume() > 0.) ? 0. : settings.rememberedSongVolume();
		settings.setSongVolume(volume);
		if (const auto mixer = Media::Player::mixer()) {
			mixer->setSongVolume(volume);
		}
		Core::App().saveSettingsDelayed();
	} break;
	case Control::Line: {
		const auto line = lineAt(point);
		if (line >= 0
			&& _data.lines[line].ms >= 0
			&& (QGuiApplication::keyboardModifiers() & Qt::ControlModifier)) {
			setLyricsOffset(_data.lines[line].ms - position() + 60, true);
		} else if (line >= 0 && _seek && _data.lines[line].ms >= 0) {
			_manualOffset = 0.;
			_manualUntil = 0;
			_seek(_data.lines[line].ms);
		}
	} break;
	default:
		break;
	}
	update();
}

void LyricsWindow::wheelEvent(QWheelEvent *e) {
	const auto control = controlAt(e->position().toPoint());
	if (control == Control::Volume || control == Control::VolumeIcon) {
		if (_pressed != Control::Volume) {
			auto &settings = Core::App().settings();
			const auto volume = Whitegram::Music::VolumeAfterWheel(
				settings.songVolume(),
				e->angleDelta().y());
			if (volume > 0.) {
				settings.setRememberedSongVolume(volume);
			}
			settings.setSongVolume(volume);
			if (const auto mixer = Media::Player::mixer()) {
				mixer->setSongVolume(volume);
			}
			Core::App().saveSettingsDelayed();
			update();
		}
	} else if (_geometry.lyrics.contains(e->position())) {
		_manualOffset -= e->angleDelta().y() * 0.9;
		_manualUntil = crl::now() + kManualHoldMs;
	}
	e->accept();
}

void LyricsWindow::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	_pressed = controlAt(e->pos());
	if (_pressed == Control::Seek || _pressed == Control::Volume) {
		updateDrag(e->pos());
	}
	refreshLayers();
	update();
}

void LyricsWindow::mouseMoveEvent(QMouseEvent *e) {
	_mouseAt = crl::now();
	if (_pressed == Control::Seek || _pressed == Control::Volume) {
		updateDrag(e->pos());
		return;
	}
	const auto control = controlAt(e->pos());
	const auto line = (control == Control::Line) ? lineAt(e->pos()) : -1;
	_pillHovered = (control == Control::Pill)
		|| (control == Control::PillPrevious)
		|| (control == Control::PillPlay)
		|| (control == Control::PillNext);
	if (_hovered != control || _hoveredLine != line) {
		_hovered = control;
		_hoveredLine = line;
		const auto clickable = (control != Control::None) && (control != Control::Pill);
		setCursor(clickable ? style::cur_pointer : style::cur_default);
		refreshLayers();
		update();
	}
}

void LyricsWindow::mouseReleaseEvent(QMouseEvent *e) {
	const auto pressed = std::exchange(_pressed, Control::None);
	if (pressed == Control::Seek) {
		if (_seek && _duration > 0 && _dragValue >= 0.) {
			_seek(std::int64_t(_dragValue * _duration));
		}
	} else if (pressed == Control::Volume) {
		Core::App().saveSettingsDelayed();
	} else if (pressed != Control::None && controlAt(e->pos()) == pressed) {
		activate(pressed, e->pos());
	}
	_dragValue = -1.;
	refreshLayers();
	update();
}

void LyricsWindow::leaveEventHook(QEvent *e) {
	if (_pressed == Control::None) {
		_hovered = Control::None;
		_hoveredLine = -1;
		_pillHovered = false;
		update();
	}
	RpWidget::leaveEventHook(e);
}

void LyricsWindow::keyPressEvent(QKeyEvent *e) {
	if (e->key() == Qt::Key_Escape) {
		toggle(false);
		return;
	} else if (e->key() == Qt::Key_Space) {
		Media::Player::instance()->playPause(AudioMsgId::Type::Song);
		return;
	} else if ((e->key() == Qt::Key_Left || e->key() == Qt::Key_Right) && _data.synced) {
		const auto step = (e->modifiers() & Qt::ShiftModifier) ? 500 : 100;
		setLyricsOffset(_lyricsOffset + ((e->key() == Qt::Key_Right) ? step : -step), true);
		return;
	} else if ((e->key() == Qt::Key_0 || e->key() == Qt::Key_Backspace) && _lyricsOffset) {
		setLyricsOffset(0, true);
		return;
	}
	RpWidget::keyPressEvent(e);
}

void LyricsWindow::closeEvent(QCloseEvent *e) {
	// WHY: Alt+F4 on the separate window would hide it behind toggle()'s back.
	e->ignore();
	toggle(false);
}

} // namespace AyuUi
