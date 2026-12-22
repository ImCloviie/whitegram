// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/eye_background/eye_background.h"

#include "white/features/eye_background/eye_violet.h"
#include "white/white_settings.h"
#include "base/flat_map.h"
#include "base/flat_set.h"
#include "base/timer.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_instance.h"
#include "ui/text/format_song_document_name.h"
#include "ui/power_saving.h"
#include "ui/style/style_core.h"

#include <QtCore/QPointer>
#include <QtGui/QCursor>
#include <QtGui/QFontDatabase>
#include <QtGui/QFontMetrics>
#include <QtGui/QPainter>
#include <QtGui/QWindow>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#endif // Q_OS_WIN

// Eye model after https://github.com/Deathmetal-1/crimson-ascii-eye (MIT).

namespace WhiteFeatures::EyeBackground {
namespace {

constexpr auto kFrame = crl::time(33);
constexpr auto kIdle = crl::time(100);
constexpr auto kPulse = crl::time(40);
constexpr auto kBlink = crl::time(450);
constexpr auto kBlinkEvery = crl::time(8000);
constexpr auto kBackdrop = 0xFF030304U;
constexpr auto kSphere = 1.18f;
constexpr auto kLidHalf = 1.46f;
constexpr auto kIris = 0.34f;
constexpr auto kOpen = 0.72f;
constexpr auto kHalfPi = 1.5707963f;
// The crimson eye uses only the ramp at the start of kGlyphSet.
constexpr auto kGlyphs = 37;
static_assert(kGlyphSet[kGlyphs - 1] == '$');

struct Cell {
	float ax = 0.;
	float ay = 0.;
	float tx = 0.;
	float ty = 0.;
	float arch = 0.;
	float lashUp = 0.;
	float lashDown = 0.;
	float skin = 0.;
	float fade = 0.;
};

struct Pose {
	float yaw = 0.;
	float pitch = 0.;
	float pupil = 1.;
	float lid = kOpen;
};

struct Ink {
	float lum = 0.;
	bool accent = false;
};

[[nodiscard]] float Smooth(float from, float till, float value) {
	const auto t = std::clamp((value - from) / (till - from), 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}

[[nodiscard]] float Noise(float x, float y, float seed) {
	return 0.5f + 0.5f * (std::sin(x * 2.3f + y * 3.1f + seed) * 0.45f
		+ std::cos(x * 5.7f - y * 4.9f + seed * 1.6f) * 0.30f
		+ std::sin(x * 13.1f + y * 11.7f - seed * 2.1f) * 0.15f
		+ std::cos(x * 27.3f - y * 23.9f + seed * 0.7f) * 0.10f);
}

[[nodiscard]] float Spike(float value, float power) {
	return std::pow(std::abs(value), power);
}

[[nodiscard]] Ink Sclera(float radius, float angle, float nz) {
	const auto bend = std::sin(radius * 24.f) * 2.3f;
	const auto wave = std::sin(angle * 15.f + bend);
	const auto veins = Spike(wave, 10.f)
		* Smooth(kIris, kIris + 0.18f, radius);
	const auto shade = std::clamp(
		0.86f - (radius - kIris) * 1.18f - 0.22f * (1.f - nz),
		0.18f,
		0.88f);
	return (veins > 0.26f)
		? Ink{ std::min(shade * 0.80f + veins * 0.32f, 0.85f), true }
		: Ink{ shade, false };
}

[[nodiscard]] Ink Iris(float radius, float angle, float pupil) {
	const auto shard = Spike(std::sin(angle * 7.f + 0.35f), 11.f) * 0.82f
		+ Spike(std::cos(angle * 15.f - 0.8f), 14.f) * 0.68f
		+ Spike(std::sin(angle * 29.f + radius * 24.f), 7.f) * 0.52f
		+ Spike(std::cos(angle * 54.f - radius * 18.f), 9.f) * 0.32f;
	const auto outer = radius - (kIris - 0.052f);
	const auto rim = std::exp(-outer * outer / 0.0018f)
		* (0.45f + 0.85f * Noise(angle * 6.f, radius * 26.f, 1.7f));
	const auto inner = radius - (pupil + 0.045f);
	const auto collar = std::exp(-inner * inner / 0.00055f)
		* (0.45f + 0.55f * std::sin(angle * 22.f + radius * 40.f));
	const auto white = std::min(
		shard * 0.78f + rim * 0.85f + collar * 0.40f,
		1.f);
	const auto spokes = Smooth(kIris - 0.02f, pupil + 0.03f, radius)
		* (Spike(std::sin(angle * 9.f + 0.25f), 6.f) * 0.72f
			+ Spike(std::cos(angle * 17.f - 0.6f), 8.f) * 0.45f);
	auto result = Ink{ std::min(0.55f + white * 0.38f, 0.94f), false };
	if (white < 0.5f || spokes >= 0.46f) {
		const auto bend = std::sin(radius * 34.f) * 1.8f;
		const auto fiber = std::abs(std::sin(angle * 42.f + bend));
		const auto lum = 0.50f + 0.32f * fiber + 0.55f * spokes;
		result = Ink{ std::min(lum, 0.95f) * 0.86f, true };
	}
	if (radius >= kIris - 0.03f) {
		result = Ink{ result.lum * 0.20f, true };
	}
	return result;
}

[[nodiscard]] Ink Eyeball(const Cell &cell, const Pose &pose) {
	const auto nx = cell.ax / kSphere;
	const auto ny = cell.ay / kSphere;
	const auto nz = std::sqrt(std::max(1.f - nx * nx - ny * ny, 0.f));
	const auto cy = std::cos(-pose.yaw);
	const auto sy = std::sin(-pose.yaw);
	const auto cp = std::cos(pose.pitch);
	const auto sp = std::sin(pose.pitch);
	const auto x1 = nx * cy + nz * sy;
	const auto z1 = nz * cy - nx * sy;
	const auto y2 = ny * cp - z1 * sp;
	const auto z2 = ny * sp + z1 * cp;
	const auto scale = 0.54f / std::max(z2 + 0.50f, 0.35f);
	const auto radius = std::hypot(x1 * scale, y2 * scale);
	const auto angle = std::atan2(y2, x1);
	const auto pupil = 0.132f * pose.pupil;
	auto result = (radius >= kIris)
		? Sclera(radius, angle, nz)
		: (radius >= pupil)
		? Iris(radius, angle, pupil)
		: Ink();

	const auto x3 = cell.ax + 0.18f - pose.yaw * 0.45f;
	const auto y3 = cell.ay + 0.16f - pose.pitch * 0.45f;
	const auto x4 = cell.ax - 0.24f - pose.yaw * 0.35f;
	const auto y4 = cell.ay - 0.12f - pose.pitch * 0.35f;
	const auto glint = std::exp(-(x3 * x3 + y3 * y3) / 0.0040f)
		+ 0.88f * std::exp(-(x4 * x4 + y4 * y4) / 0.0016f);
	if (glint > 0.28f) {
		const auto lum = std::min(glint * 1.05f, 1.f);
		result = Ink{ std::max(result.lum, lum), false };
	}
	return result;
}

[[nodiscard]] Ink Skin(const Cell &cell, float upper, float lower) {
	const auto side = std::abs(cell.tx);
	const auto taper = 0.35f + 0.65f * cell.arch;
	const auto rim = 0.65f + 0.35f * cell.arch;
	const auto above = upper - cell.ty;
	const auto below = cell.ty - lower;
	const auto line = (std::abs(above) < 0.042f * rim)
		|| (std::abs(below) < 0.032f * rim);
	const auto lashUp = (above >= -0.04f)
		&& (above < 0.38f * taper)
		&& (side < 1.42f)
		&& (cell.lashUp > 0.28f + above * 1.95f);
	const auto lashDown = (below >= -0.03f)
		&& (below < 0.30f * taper)
		&& (side < 1.40f)
		&& (cell.lashDown > 0.38f + below * 2.25f);
	if ((side < 1.48f) && (line || lashUp || lashDown)) {
		return Ink();
	} else if (cell.skin > 0.63f) {
		return Ink{ 0.86f * cell.fade, false };
	} else if (cell.skin > 0.27f) {
		return Ink{ cell.skin * 0.9f, true };
	}
	return Ink{ cell.skin * 0.6f, false };
}

[[nodiscard]] Ink Shade(const Cell &cell, const Pose &pose) {
	const auto shift = pose.pitch * 0.30f;
	const auto opened = std::min(pose.lid / 0.30f, 1.f);
	const auto middle = shift * (0.22f + 0.38f * cell.arch * opened);
	const auto upper = middle - pose.lid * 0.90f * cell.arch;
	const auto lower = middle + pose.lid * 0.78f * cell.arch;
	const auto inside = (pose.lid > 0.012f)
		&& (cell.ty > upper)
		&& (cell.ty < lower)
		&& (std::abs(cell.tx) < kLidHalf);
	if (!inside) {
		return Skin(cell, upper, lower);
	}
	auto result = Eyeball(cell, pose);
	result.lum *= 0.26f + 0.74f
		* Smooth(0.f, 0.14f, cell.ty - upper)
		* Smooth(0.f, 0.06f, lower - cell.ty);
	return result;
}

[[nodiscard]] Cell MakeCell(float x, float y, float unit, QSizeF half) {
	auto result = Cell();
	const auto ax = result.ax = x / unit;
	const auto ay = result.ay = y / unit;
	const auto tx = result.tx = ax * 0.97f + ay * 0.20f;
	const auto ty = result.ty = ay * 0.97f - ax * 0.20f;
	const auto side = tx / kLidHalf;
	result.arch = (std::abs(side) < 1.f)
		? std::pow(1.f - side * side, 0.86f)
		: 0.f;
	result.lashUp = std::sin(tx * 28.f + std::sin(ty * 17.f) * 2.2f)
		+ 0.62f * std::cos(tx * 53.f - ty * 12.f)
		+ 0.25f * std::sin(tx * 89.f + ty * 7.f);
	result.lashDown = std::sin(tx * 24.f - std::cos(ty * 15.f) * 1.9f)
		+ 0.55f * std::cos(tx * 47.f + ty * 11.f);
	const auto edge = std::hypot(
		float(x / half.width()) * 0.92f,
		float(y / half.height()) * 0.96f);
	const auto close = Smooth(2.45f, 1.35f, std::abs(ax))
		* Smooth(1.85f, 0.95f, std::abs(ay));
	result.fade = 1.f - Smooth(0.68f, 1.18f, edge) * 0.82f;
	result.skin = Noise(ax * 7.8f, ay * 8.8f, 2.4f)
		* (0.52f + 0.30f * close)
		* result.fade;
	return result;
}

[[nodiscard]] float BlinkClosed(float part) {
	return (part < 0.34f)
		? std::sin(part / 0.34f * kHalfPi)
		: (part < 0.44f)
		? 1.f
		: std::sin((1.f - (part - 0.44f) / 0.56f) * kHalfPi);
}

struct Input {
	crl::time glitch = 0;
	crl::time blink = 0;
	crl::time pulse = 0;
	bool glitchHeld = false;
	bool blinkHeld = false;
	bool clickHeld = false;
};

// The low bit is a tap that began and ended between two idle polls.
[[nodiscard]] bool Pressed(int key, bool &held) {
#ifdef Q_OS_WIN
	const auto state = key ? GetAsyncKeyState(key) : 0;
	const auto down = (state & 0x8000) != 0;
	const auto result = down ? !held : ((state & 1) != 0);
	held = down;
	return result;
#else // Q_OS_WIN
	return false;
#endif // Q_OS_WIN
}

// Key states are read here, in the eye timer: no hook, works unfocused.
[[nodiscard]] const Input &PollInput(crl::time now) {
	static auto result = Input();
	const auto &settings = WhiteSettings::getInstance();
	if (Pressed(settings.eyeGlitchKey(), result.glitchHeld)) {
		result.glitch = now;
	}
	if (Pressed(settings.eyeBlinkKey(), result.blinkHeld)) {
		result.blink = now;
	}
	const auto blink = settings.eyeBlinkOnClick();
	const auto glitch = settings.eyeGlitchOnClick();
	const auto pulse = settings.eyePupilOnClick();
	auto button = 0;
#ifdef Q_OS_WIN
	if (blink || glitch || pulse) {
		const auto swapped = (GetSystemMetrics(SM_SWAPBUTTON) != 0);
		button = swapped ? VK_RBUTTON : VK_LBUTTON;
	}
#endif // Q_OS_WIN
	if (Pressed(button, result.clickHeld)) {
		result.blink = blink ? now : result.blink;
		result.glitch = glitch ? now : result.glitch;
		result.pulse = pulse ? now : result.pulse;
	}
	return result;
}

[[nodiscard]] auto &KeptOut() {
	static auto result = base::flat_set<not_null<QWidget*>>();
	return result;
}

class Eye final : public QObject {
public:
	explicit Eye(not_null<QWidget*> widget);

	void paint(QPainter &p, QSize fill, int fromy, QRect clip);
	[[nodiscard]] bool copy(
		QPainter &p,
		not_null<QWidget*> widget,
		QRect to,
		bool live);

private:
	void resize(QSize fill, int ratio);
	void updateCovers(QRect rect);
	void prepareAtlas(const QFont &font, int ascent);
	[[nodiscard]] QRect render(QRect cells);
	[[nodiscard]] bool renderCell(int row, int column);
	[[nodiscard]] uint32 crimson(int row, int from, int shift) const;
	void tear(float power, crl::time now);
	void tick();
	void tickViolet(Violet::Step step, float glitch);
	void paintTags();
	void refresh(QRect cells);
	void wake();
	[[nodiscard]] bool animating() const;
	[[nodiscard]] float blinkClosed(crl::time now);
	[[nodiscard]] QRect toWidget(QRect cells) const;

	const QPointer<QWidget> _widget;
	const std::unique_ptr<Violet> _violet;
	std::unique_ptr<Levels> _levels;
	std::vector<QRect> _tagRects;
	AudioMsgId _trackId;
	QString _track;
	QFont _font;
	int _ascent = 0;
	base::Timer _timer;
	QImage _atlas;
	QImage _frame;
	std::vector<Cell> _cells;
	std::vector<uint32> _inks;
	std::vector<int> _shifts;
	std::vector<QPointer<QWidget>> _covers;
	QSize _fill;
	QSize _cell;
	QRect _live;
	int _columns = 0;
	int _rows = 0;
	int _fromy = 0;
	float _unit = 1.;
	Pose _pose;
	Pose _drawn;
	float _yawSpeed = 0.;
	float _pitchSpeed = 0.;
	crl::time _ticked = 0;
	crl::time _blinkAt = 0;
	crl::time _blinkNext = 0;
	crl::time _inputSeen = 0;
	float _glitch = 0.;

};

Eye::Eye(not_null<QWidget*> widget)
: _widget(widget.get())
, _violet(WhiteSettings::getInstance().eyeViolet()
	? std::make_unique<Violet>()
	: nullptr)
, _timer([=] { tick(); })
, _blinkNext(crl::now() + kBlinkEvery) {
	if (const auto handle = widget->window()->windowHandle()) {
		connect(handle, &QWindow::visibilityChanged, this, [=] {
			wake();
		});
	}
}

void Eye::paint(QPainter &p, QSize fill, int fromy, QRect clip) {
	const auto ratio = style::DevicePixelRatio();
	if (_fill != fill || int(_frame.devicePixelRatio()) != ratio) {
		resize(fill, ratio);
	}
	_fromy = fromy;
	const auto inside = clip.intersected(QRect(QPoint(), fill));
	if (inside != clip) {
		p.fillRect(clip, QColor::fromRgba(kBackdrop));
	}
	if (!inside.isEmpty()) {
		const auto from = QRect(
			inside.topLeft() * ratio,
			inside.size() * ratio);
		p.drawImage(inside.topLeft(), _frame, from);
	}
	wake();
}

bool Eye::copy(
		QPainter &p,
		not_null<QWidget*> widget,
		QRect to,
		bool live) {
	const auto raw = widget.get();
	if (_frame.isNull() || !_widget || KeptOut().contains(widget)) {
		return false;
	}
	const auto ratio = int(_frame.devicePixelRatio());
	const auto from = to.translated(raw->mapTo(_widget.data(), QPoint()));
	p.drawImage(
		to,
		_frame,
		QRect(from.topLeft() * ratio, from.size() * ratio));
	const auto known = [&](const QPointer<QWidget> &cover) {
		return (cover.data() == raw);
	};
	if (live && !ranges::any_of(_covers, known)) {
		_covers.emplace_back(raw);
	}
	return true;
}

// Qt leaves opaque children out of an update of their parent.
void Eye::updateCovers(QRect rect) {
	const auto window = _widget.data();
	const auto gone = [&](const QPointer<QWidget> &cover) {
		if (!cover
			|| (cover->window() != window)
			|| !cover->testAttribute(Qt::WA_OpaquePaintEvent)) {
			return true;
		}
		const auto shift = cover->mapTo(window, QPoint());
		cover->update(rect.translated(-shift));
		return false;
	};
	_covers.erase(ranges::remove_if(_covers, gone), end(_covers));
}

void Eye::resize(QSize fill, int ratio) {
	_fill = fill;
	updateCovers(QRect(QPoint(), fill));
	const auto size = QSizeF(fill) * ratio;
	const auto unit = std::max(
		float(std::min(size.width() * 0.26, size.height() * 0.28)),
		10.f);
	_unit = unit / ratio;

	auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	font.setBold(true);
	// Bigger glyphs on a bigger eye keep the redrawn cell count bounded.
	font.setPixelSize(
		std::max(style::ConvertScale(9) * ratio, int(unit / 30.f)));
	const auto metrics = QFontMetrics(font);
	_cell = QSize(
		std::max(metrics.horizontalAdvance(QLatin1Char('M')), 4),
		std::max(metrics.height(), 6));
	_font = font;
	_ascent = metrics.ascent();
	prepareAtlas(font, _ascent);

	const auto width = _cell.width();
	const auto height = _cell.height();
	const auto half = size / 2.;
	_columns = int(std::ceil(size.width() / width));
	_rows = int(std::ceil(size.height() / height));
	_frame = QImage(
		_columns * width,
		_rows * height,
		QImage::Format_RGB32);
	_frame.setDevicePixelRatio(ratio);
	_cells.resize(_violet ? 0 : (_columns * _rows));
	_inks.assign(_columns * _rows, ~uint32(0));
	_shifts.assign(_rows, 0);
	_tagRects.clear();
	for (auto row = 0; row != (_violet ? 0 : _rows); ++row) {
		for (auto column = 0; column != _columns; ++column) {
			_cells[row * _columns + column] = MakeCell(
				float((column + 0.5) * width - half.width()),
				float((row + 0.5) * height - half.height()),
				unit,
				half);
		}
	}

	// Only cells this close to the eye depend on the pose.
	const auto left = std::max(
		int((half.width() - 1.75 * unit) / width),
		0);
	const auto top = std::max(
		int((half.height() - 1.7 * unit) / height),
		0);
	const auto right = std::min(
		int((half.width() + 1.75 * unit) / width) + 1,
		_columns);
	const auto bottom = std::min(
		int((half.height() + 1.7 * unit) / height) + 1,
		_rows);
	_live = QRect(left, top, right - left, bottom - top);
	if (_violet) {
		_violet->resize(
			_columns,
			_rows,
			QSizeF(width, height) / unit,
			half / unit);
		_live = _violet->live();
	}

	_drawn = _pose;
	const auto all = QRect(0, 0, _columns, _rows);
	[[maybe_unused]] const auto dirty = render(all);
	paintTags();
}

void Eye::prepareAtlas(const QFont &font, int ascent) {
	auto atlas = QImage(
		_cell.width() * kGlyphSetSize,
		_cell.height(),
		QImage::Format_ARGB32_Premultiplied);
	atlas.fill(Qt::black);
	{
		auto p = QPainter(&atlas);
		p.setFont(font);
		p.setPen(Qt::white);
		for (auto i = 1; i != kGlyphSetSize; ++i) {
			p.drawText(
				i * _cell.width(),
				ascent,
				QString(QLatin1Char(kGlyphSet[i])));
		}
	}
	_atlas = std::move(atlas).convertToFormat(QImage::Format_Grayscale8);
}

QRect Eye::render(QRect cells) {
	auto result = QRect();
	const auto bottom = cells.y() + cells.height();
	const auto right = cells.x() + cells.width();
	for (auto row = cells.y(); row < bottom; ++row) {
		for (auto column = cells.x(); column < right; ++column) {
			if (renderCell(row, column)) {
				result |= QRect(column, row, 1, 1);
			}
		}
	}
	return result;
}

bool Eye::renderCell(int row, int column) {
	const auto index = row * _columns + column;
	const auto shift = _shifts[row];
	// A shift can exceed the width of a narrow section.
	const auto from = ((column - shift) % _columns + _columns) % _columns;
	const auto packed = _violet
		? _violet->ink(from, row)
		: crimson(row, from, shift);
	if (_inks[index] == packed) {
		return false;
	}
	_inks[index] = packed;
	const auto glyph = int(packed >> 24);
	const auto red = int((packed >> 16) & 0xFFU);
	const auto green = int((packed >> 8) & 0xFFU);
	const auto blue = int(packed & 0xFFU);

	const auto width = _cell.width();
	const auto height = _cell.height();
	const auto glyphs = _atlas.constBits() + glyph * width;
	const auto to = _frame.bits()
		+ row * height * _frame.bytesPerLine()
		+ column * width * 4;
	for (auto y = 0; y != height; ++y) {
		const auto alphas = glyphs + y * _atlas.bytesPerLine();
		const auto line = reinterpret_cast<uint32*>(
			to + y * _frame.bytesPerLine());
		for (auto x = 0; x != width; ++x) {
			const auto alpha = int(alphas[x]);
			line[x] = !alpha
				? kBackdrop
				: (0xFF000000U
					| uint32((red * alpha / 255) << 16)
					| uint32((green * alpha / 255) << 8)
					| uint32(blue * alpha / 255));
		}
	}
	return true;
}

uint32 Eye::crimson(int row, int from, int shift) const {
	auto ink = Shade(_cells[row * _columns + from], _drawn);
	if (shift && !(row % 3)) {
		ink.lum = std::min(ink.lum + _glitch * 0.45f, 1.f);
	}
	const auto glyph = std::clamp(
		int(ink.lum * (kGlyphs - 1) + 0.5f),
		0,
		kGlyphs - 1);
	const auto level = ink.accent
		? std::min(0.14f + ink.lum * 0.88f, 1.f)
		: std::min(0.16f + ink.lum * 0.78f, 1.f);
	const auto red = int(level * (ink.accent ? 158 : 242));
	const auto green = int(level * (ink.accent ? 24 : 245));
	const auto blue = int(level * (ink.accent ? 31 : 252));
	return !glyph
		? uint32(0)
		: uint32((glyph << 24) | (red << 16) | (green << 8) | blue);
}

// Torn rows as in the reference: a few rows of the eye slide sideways.
void Eye::tear(float power, crl::time now) {
	if (power <= 0.f && _glitch <= 0.f) {
		return;
	}
	_glitch = power;
	std::fill(begin(_shifts), end(_shifts), 0);
	if (power <= 0.f || _live.isEmpty()) {
		return;
	}
	auto seed = uint32(now) * 2654435761U;
	const auto next = [&](int count) {
		seed = seed * 1664525U + 1013904223U;
		return int((seed >> 8) % uint32(count));
	};
	for (auto i = 0, count = int(6 + power * 18); i != count; ++i) {
		const auto row = _live.y() + next(_live.height());
		_shifts[row] = next(41) - 20;
	}
}

// Its closing fade repaints the window, and that wakes the eye again.
[[nodiscard]] bool Hidden(not_null<QWidget*> window) {
	return ranges::any_of(KeptOut(), [&](not_null<QWidget*> widget) {
		return widget->isVisible()
			&& (widget->window() == window)
			&& (widget->width() == window->width())
			&& widget->testAttribute(Qt::WA_OpaquePaintEvent);
	});
}

bool Eye::animating() const {
	if (!_widget
		|| !_widget->isVisible()
		|| _frame.isNull()
		|| Hidden(_widget->window())
		|| PowerSaving::On(PowerSaving::kChatBackground)) {
		return false;
	}
	const auto handle = _widget->window()->windowHandle();
	return handle
		&& handle->isVisible()
		&& (handle->visibility() != QWindow::Minimized);
}

void Eye::wake() {
	if (!_timer.isActive() && animating()) {
		_timer.callOnce(kFrame);
	}
}

float Eye::blinkClosed(crl::time now) {
	if (!_blinkAt && now >= _blinkNext) {
		_blinkAt = now;
	}
	if (!_blinkAt) {
		return 0.;
	} else if (now - _blinkAt >= kBlink) {
		_blinkAt = 0;
		_blinkNext = now + kBlinkEvery + (now % 3500);
		return 0.;
	}
	return BlinkClosed(float(now - _blinkAt) / float(kBlink));
}

QRect Eye::toWidget(QRect cells) const {
	const auto ratio = int(_frame.devicePixelRatio());
	const auto width = _cell.width();
	const auto height = _cell.height();
	return QRect(
		cells.x() * width / ratio,
		cells.y() * height / ratio + _fromy,
		cells.width() * width / ratio + 2,
		cells.height() * height / ratio + 2);
}

void Eye::tick() {
	// A hidden or minimized window stops the timer; wake() restarts it.
	if (!animating()) {
		_levels = nullptr;
		return;
	}
	const auto now = crl::now();
	const auto passed = float(now - _ticked) / 1000.f;
	const auto dt = std::clamp(passed, 0.001f, 0.05f);
	_ticked = now;

	// The global position follows the cursor outside of the window too.
	const auto center = _widget->mapToGlobal(
		QPoint(_fill.width() / 2, _fromy + _fill.height() / 2));
	const auto delta = QCursor::pos() - center;
	const auto &input = PollInput(now);
	const auto blink = (input.blink > _inputSeen);
	if (blink && !_blinkAt) {
		_blinkAt = now;
	}
	_inputSeen = now;
	const auto since = float(now - input.glitch) / 1000.f;
	const auto power = input.glitch ? (1.f - since * 3.5f) : 0.f;
	const auto glitch = (power > 0.05f) ? power : 0.f;
	const auto x = delta.x() / _unit;
	const auto y = delta.y() / _unit;
	const auto distance = std::hypot(x, y);
	// The eye sits behind the screen: a far cursor turns it to the limit.
	const auto reach = std::hypot(distance, 2.5f);
	const auto close = std::clamp(1.f - distance / 4.f, 0.f, 1.f);
	// A click narrows the pupil and the lids for a moment.
	const auto faded = float(now - input.pulse) / 1000.f * 2.2f;
	const auto pulse = input.pulse ? std::max(1.f - faded, 0.f) : 0.f;
	if (_violet) {
		tickViolet({
			.now = now,
			.dt = dt,
			.look = QPointF(x / reach, y / reach),
			.blink = blink,
			.pulse = pulse,
		}, glitch);
		return;
	}
	const auto yaw = x / reach * 0.62f;
	const auto pitch = y / reach * 0.46f;
	const auto pull = [&](float target, float value, float speed) {
		return ((target - value) * 72.f - speed * 15.f) * dt;
	};
	_yawSpeed += pull(yaw, _pose.yaw, _yawSpeed);
	_pitchSpeed += pull(pitch, _pose.pitch, _pitchSpeed);
	_pose.yaw += _yawSpeed * dt;
	_pose.pitch += _pitchSpeed * dt;
	_pose.pupil += (1.12f - 0.46f * close - 0.25f * pulse - _pose.pupil)
		* std::min(dt * 10.f, 1.f);
	_pose.lid = (kOpen - 0.06f * close - 0.14f * pulse)
		* (1.f - blinkClosed(now));

	const auto changed = (std::abs(_pose.yaw - _drawn.yaw) > 0.003f)
		|| (std::abs(_pose.pitch - _drawn.pitch) > 0.003f)
		|| (std::abs(_pose.pupil - _drawn.pupil) > 0.01f)
		|| (std::abs(_pose.lid - _drawn.lid) > 0.004f)
		|| (glitch > 0.f)
		|| (_glitch > 0.f);
	if (changed) {
		_drawn = _pose;
		tear(glitch, now);
		// Only the cells whose glyph or color changed are repainted.
		if (const auto dirty = render(_live); !dirty.isEmpty()) {
			const auto rect = toWidget(dirty);
			_widget->update(rect);
			updateCovers(rect);
		}
	}
	const auto moving = changed
		|| _blinkAt
		|| (pulse > 0.f)
		|| (std::abs(_yawSpeed) + std::abs(_pitchSpeed) > 0.01f);
	_timer.callOnce(moving ? kFrame : kIdle);
}

void Eye::tickViolet(Violet::Step step, float glitch) {
	using namespace Media::Player;
	const auto &settings = WhiteSettings::getInstance();
	const auto state = instance()->getState(AudioMsgId::Type::Song);
	const auto song = ShowPauseIcon(state.state)
		? state.id.audio()
		: nullptr;
	step.music = settings.eyeMusic();
	// shortcut: levels of the whole output, upgrade to a process tap.
	if (step.music && (song || settings.eyeMusicSystem())) {
		if (!_levels) {
			_levels = std::make_unique<Levels>();
		}
		step.sound = _levels->read();
	} else {
		_levels = nullptr;
	}
	if (!song) {
		_trackId = AudioMsgId();
		_track = QString();
	} else if (_trackId != state.id) {
		_trackId = state.id;
		const auto format = Ui::Text::FormatSongNameFor(song);
		const auto name = format.composedName();
		_track = name.performer.isEmpty()
			? name.title
			: (name.performer + u" - "_q + name.title);
	}
	step.track = _track;

	const auto changed = _violet->advance(step);
	const auto power = std::max(glitch, _violet->glitch());
	if (changed || (power > 0.f) || (_glitch > 0.f)) {
		_live = _violet->live();
		tear(power, step.now);
		refresh(render(_live));
		for (const auto &rect : base::take(_tagRects)) {
			refresh(render(rect));
		}
		paintTags();
	}
	const auto moving = _violet->busy() || (power > 0.f);
	_timer.callOnce(moving ? kPulse : kIdle);
}

// Labels are painter text over the cells: a track title is not ASCII.
void Eye::paintTags() {
	if (!_violet || _frame.isNull()) {
		return;
	}
	const auto width = _cell.width();
	const auto height = _cell.height();
	// The frame has a pixel ratio: this view of it is in device pixels.
	auto view = QImage(
		_frame.bits(),
		_frame.width(),
		_frame.height(),
		_frame.bytesPerLine(),
		QImage::Format_RGB32);
	auto p = QPainter(&view);
	p.setFont(_font);
	const auto metrics = QFontMetrics(_font);
	for (const auto &tag : _violet->tags()) {
		const auto text = metrics.elidedText(
			tag.text,
			Qt::ElideRight,
			40 * width);
		const auto wide = std::min(
			metrics.horizontalAdvance(text) / width + 3,
			_columns);
		const auto tall = std::min(2, _rows);
		const auto cells = QRect(
			std::clamp(tag.cell.x(), 0, _columns - wide),
			std::clamp(tag.cell.y(), 0, _rows - tall),
			wide,
			tall);
		const auto box = QRect(
			cells.x() * width,
			cells.y() * height + height / 4,
			wide * width - 1,
			height * 3 / 2);
		p.fillRect(box, QColor::fromRgba(kBackdrop));
		p.setPen(QColor(200, 168, 255));
		p.drawRect(box);
		const auto gap = (box.height() - metrics.height()) / 2;
		p.drawText(box.x() + width, box.y() + gap + _ascent, text);
		// The next render of these cells puts the glyphs back.
		for (auto row = cells.y(); row <= cells.bottom(); ++row) {
			const auto index = row * _columns + cells.x();
			std::fill_n(begin(_inks) + index, wide, ~uint32(0));
		}
		_tagRects.push_back(cells);
		refresh(cells);
	}
}

void Eye::refresh(QRect cells) {
	if (cells.isEmpty()) {
		return;
	}
	const auto rect = toWidget(cells);
	_widget->update(rect);
	updateCovers(rect);
}

[[nodiscard]] auto &Eyes() {
	static auto result = base::flat_map<QWidget*, std::unique_ptr<Eye>>();
	return result;
}

// An update of a window does not reach its opaque children.
void UpdateOpaque(not_null<QWidget*> window) {
	for (const auto child : window->findChildren<QWidget*>()) {
		if (child->testAttribute(Qt::WA_OpaquePaintEvent)) {
			child->update();
		}
	}
}

} // namespace

bool Enabled() {
	return WhiteSettings::getInstance().eyeBackground();
}

bool Paint(
		QPainter &p,
		not_null<QWidget*> widget,
		QSize fill,
		int fromy,
		QRect clip) {
	if (!Enabled() || fill.isEmpty()) {
		return false;
	}
	const auto raw = widget.get();
	auto &eyes = Eyes();
	// Glass was switched: the eyes of the other level must stop.
	static auto Windows = false;
	if (std::exchange(Windows, raw->isWindow()) != raw->isWindow()) {
		eyes.clear();
	}
	auto i = eyes.find(raw);
	if (i == end(eyes)) {
		i = eyes.emplace(raw, std::make_unique<Eye>(widget)).first;
		QObject::connect(raw, &QObject::destroyed, [=] {
			Eyes().remove(raw);
		});
		if (raw->isWindow()) {
			// Bars painted before the eye have none under them.
			UpdateOpaque(widget);
		}
	}
	i->second->paint(p, fill, fromy, clip);
	return true;
}

bool PaintBehind(
		QPainter &p,
		not_null<QWidget*> widget,
		QRect area,
		bool live) {
	auto &eyes = Eyes();
	const auto i = Enabled() ? eyes.find(widget->window()) : end(eyes);
	return (i != end(eyes)) && i->second->copy(p, widget, area, live);
}

void KeepOut(not_null<QWidget*> widget) {
	if (KeptOut().emplace(widget).second) {
		QObject::connect(widget, &QObject::destroyed, [raw = widget.get()] {
			KeptOut().remove(raw);
		});
	}
}

QString KeyName(int key) {
#ifdef Q_OS_WIN
	WCHAR name[64] = { 0 };
	const auto scan = MapVirtualKeyW(UINT(key), MAPVK_VK_TO_VSC);
	// shortcut: arrows and other extended keys get numpad names.
	const auto size = GetKeyNameTextW(LONG(scan << 16), name, 64);
	return key ? QString::fromWCharArray(name, size) : QString();
#else // Q_OS_WIN
	return QString();
#endif // Q_OS_WIN
}

void Sync() {
	// A new eye picks up the chosen look.
	Eyes().clear();
	for (const auto widget : QApplication::topLevelWidgets()) {
		widget->update();
		UpdateOpaque(widget);
	}
}

} // namespace WhiteFeatures::EyeBackground
