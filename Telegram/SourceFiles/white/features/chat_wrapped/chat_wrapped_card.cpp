// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_wrapped/chat_wrapped_card.h"

#include "white/features/eye_background/eye_violet.h"

#include <QtCore/QDateTime>
#include <QtGui/QFontMetrics>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QRadialGradient>

#include <cmath>
#include <numeric>

namespace WhiteFeatures::ChatWrapped {
namespace {

using EyeBackground::kGlyphSet;
using EyeBackground::Violet;

constexpr auto kSide = 90;
constexpr auto kWidth = kCardWidth - 2 * kSide;
constexpr auto kRight = kCardWidth - kSide;
constexpr auto kStoryHeight = 1920;
constexpr auto kSquareHeight = 1080;
constexpr auto kMono = "Consolas";
constexpr auto kSans = "Segoe UI";
constexpr auto kFaceRamp = " .:-=+*#%@";
constexpr auto kWaitingEye = QRect(0, 30, kCardWidth, 400);
// Numbers from this size on follow the size setting.
constexpr auto kScaledFrom = 90;

// What the card being painted looks like; painting runs on one thread.
auto Tone = Palette();
auto SansNumbers = false;
auto NumberScale = 1.f;
auto SansFamily = QString();
auto Fades = true;
std::vector<QRect> *Probe = nullptr;
// Extra room before every block of a slide, so blocks fill its height.
auto Room = 0;
auto Gaps = 0;
auto Blocks = 0;
// The layout pass: only where the texts go matters, no glyphs are drawn.
auto Measuring = false;

void Begin(const Look &look) {
	Tone = look.palette;
	Fades = (look.backdrop != Backdrop::Picture);
	SansNumbers = look.sansNumbers;
	NumberScale = look.scale / 100.f;
	SansFamily = look.sans.isEmpty()
		? QString::fromLatin1(kSans)
		: look.sans;
}

void Note(QRect rect) {
	if (Probe) {
		Probe->push_back(rect);
	}
}

// Where the next block starts lower than its place in the plain layout.
[[nodiscard]] int Gap() {
	++Gaps;
	return Room;
}

[[nodiscard]] QColor Color(uint32 rgb, int alpha = 255) {
	return QColor(
		int((rgb >> 16) & 0xFFU),
		int((rgb >> 8) & 0xFFU),
		int(rgb & 0xFFU),
		alpha);
}

[[nodiscard]] uint32 Mix(uint32 a, uint32 b, float k) {
	const auto channel = [&](int shift) {
		const auto from = float((a >> shift) & 0xFFU);
		const auto to = float((b >> shift) & 0xFFU);
		return uint32(from + (to - from) * std::clamp(k, 0.f, 1.f))
			<< shift;
	};
	return channel(16) | channel(8) | channel(0);
}

[[nodiscard]] uint32 Hash(uint32 a, uint32 b, uint32 c = 0) {
	auto value = a * 0x9E3779B1U + b * 0x85EBCA77U + c * 0xC2B2AE3DU;
	value ^= value >> 15;
	value *= 0x2C1B3C6DU;
	value ^= value >> 12;
	return value;
}

[[nodiscard]] float Part(uint32 hash) {
	return float(hash & 0xFFFFU) / 65536.f;
}

[[nodiscard]] QFont Mono(int px, bool bold = false, int spacing = 0) {
	auto result = QFont(QString::fromLatin1(kMono));
	result.setStyleHint(QFont::Monospace);
	result.setPixelSize(px);
	result.setBold(bold);
	if (spacing) {
		result.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
	}
	return result;
}

[[nodiscard]] QFont Sans(int px, int weight = QFont::Normal) {
	auto result = QFont(SansFamily);
	result.setPixelSize(px);
	result.setWeight(QFont::Weight(weight));
	return result;
}

// A number in the font and size the look asks for.
[[nodiscard]] QFont Number(int px) {
	const auto size = (px >= kScaledFrom)
		? int(std::round(px * NumberScale))
		: px;
	return SansNumbers ? Sans(size, QFont::Bold) : Mono(size, true);
}

// A space between digits, drawn narrow: a mono space splits "26 044" apart.
[[nodiscard]] bool DigitGap(const QString &text, int i) {
	const auto c = text[i].unicode();
	return (c == 0x20 || c == 0xA0 || c == 0x202F || c == 0x2009)
		&& (i > 0)
		&& (i + 1 < text.size())
		&& text[i - 1].isDigit()
		&& text[i + 1].isDigit();
}

[[nodiscard]] std::vector<QString> Runs(const QString &text) {
	auto result = std::vector<QString>{ QString() };
	for (auto i = 0; i != int(text.size()); ++i) {
		if (DigitGap(text, i)) {
			result.emplace_back();
		} else {
			result.back() += text[i];
		}
	}
	return result;
}

[[nodiscard]] int Thin(const QFontMetrics &metrics) {
	return metrics.horizontalAdvance(QChar('0')) / 3;
}

[[nodiscard]] int Advance(const QFont &font, const QString &text) {
	const auto metrics = QFontMetrics(font);
	const auto runs = Runs(text);
	auto result = int(runs.size() - 1) * Thin(metrics);
	for (const auto &run : runs) {
		result += metrics.horizontalAdvance(run);
	}
	return result;
}

[[nodiscard]] QFont Fit(QFont font, const QString &text, int width) {
	while (font.pixelSize() > 20 && Advance(font, text) > width) {
		font.setPixelSize(font.pixelSize() - 4);
	}
	return font;
}

[[nodiscard]] QString Elide(
		const QFont &font,
		const QString &text,
		int width) {
	return QFontMetrics(font).elidedText(text, Qt::ElideRight, width);
}

[[nodiscard]] QString Group(int value) {
	auto digits = QString::number(std::abs(value));
	for (auto i = int(digits.size()) - 3; i > 0; i -= 3) {
		digits.insert(i, QChar(0x202F));
	}
	return (value < 0) ? (QChar('-') + digits) : digits;
}

[[nodiscard]] int Percent(int part, int whole) {
	return whole ? int(std::round(100. * part / whole)) : 0;
}

[[nodiscard]] float Ease(float t) {
	const auto left = 1.f - std::clamp(t, 0.f, 1.f);
	return 1.f - left * left * left;
}

// Hands out the opacity of each next element as the slide plays in.
class Stage final {
public:
	explicit Stage(float progress);

	[[nodiscard]] float next();

private:
	float _progress = 1.f;
	int _index = 0;

};

Stage::Stage(float progress)
: _progress(progress) {
}

float Stage::next() {
	const auto index = std::min(_index++, 11);
	return Ease((_progress * 1.6f - index * 0.09f) / 0.55f);
}

struct Marked {
	QString before;
	QString big;
	QString after;
};

[[nodiscard]] Marked Split(const QString &text) {
	const auto from = text.indexOf(u"**"_q);
	const auto till = (from >= 0) ? text.indexOf(u"**"_q, from + 2) : -1;
	if (till < 0) {
		return { .big = text };
	}
	return {
		.before = text.left(from),
		.big = text.mid(from + 2, till - from - 2),
		.after = text.mid(till + 2),
	};
}

void Draw(
		QPainter &p,
		int x,
		int baseline,
		const QFont &font,
		uint32 color,
		const QString &text,
		int alpha = 255) {
	p.setFont(font);
	p.setPen(Color(color, alpha));
	const auto metrics = QFontMetrics(font);
	for (const auto &run : Runs(text)) {
		if (!Measuring) {
			p.drawText(x, baseline, run);
		}
		const auto advance = metrics.horizontalAdvance(run);
		if (Probe && !run.trimmed().isEmpty()) {
			const auto ink = metrics.tightBoundingRect(run);
			Note(QRect(
				x + ink.x(),
				baseline + ink.y(),
				std::max(ink.width(), advance - ink.x()),
				ink.height()));
		}
		x += advance + Thin(metrics);
	}
}

// Wrapped text in a box; the font shrinks until the text fits it.
void DrawWrapped(
		QPainter &p,
		QRect box,
		QFont font,
		uint32 color,
		const QString &text) {
	const auto flags = int(Qt::TextWordWrap);
	auto bounds = QRect();
	while (true) {
		bounds = QFontMetrics(font).boundingRect(box, flags, text);
		if (font.pixelSize() <= 20
			|| bounds.height() <= box.height()) {
			break;
		}
		font.setPixelSize(font.pixelSize() - 2);
	}
	if (!Measuring) {
		p.setFont(font);
		p.setPen(Color(color));
		p.drawText(box, flags, text);
	}
	Note(bounds);
}

void DrawCentered(
		QPainter &p,
		int baseline,
		const QFont &font,
		uint32 color,
		const QString &text) {
	Draw(
		p,
		(kCardWidth - Advance(font, text)) / 2,
		baseline,
		font,
		color,
		text);
}

void DrawRight(
		QPainter &p,
		int right,
		int baseline,
		const QFont &font,
		uint32 color,
		const QString &text) {
	Draw(p, right - Advance(font, text), baseline, font, color, text);
}

// "**847** дней": the marked part big, the rest small, on one baseline.
void DrawMarked(
		QPainter &p,
		int x,
		int baseline,
		const QString &text,
		const QFont &big,
		const QFont &small,
		uint32 bigColor,
		uint32 smallColor,
		bool centered = false) {
	const auto parts = Split(text);
	const auto width = Advance(small, parts.before)
		+ Advance(big, parts.big)
		+ Advance(small, parts.after);
	auto left = centered ? (kCardWidth - width) / 2 : x;
	Draw(p, left, baseline, small, smallColor, parts.before);
	left += Advance(small, parts.before);
	Draw(p, left, baseline, big, bigColor, parts.big);
	left += Advance(big, parts.big);
	Draw(p, left, baseline, small, smallColor, parts.after);
}

[[nodiscard]] QFont FitMarked(
		QFont big,
		const QFont &small,
		const QString &text,
		int width) {
	const auto parts = Split(text);
	const auto rest = Advance(small, parts.before + parts.after);
	return Fit(big, parts.big, std::max(width - rest, 100));
}

void Glow(QPainter &p, QPointF center, float radius, int alpha) {
	auto gradient = QRadialGradient(center, radius);
	gradient.setColorAt(0., Color(Tone.accent, alpha));
	gradient.setColorAt(0.45, Color(Tone.accent, alpha / 3));
	gradient.setColorAt(1., Color(Tone.accent, 0));
	p.setPen(Qt::NoPen);
	p.setBrush(gradient);
	p.drawEllipse(center, radius, radius);
}

void Field(QPainter &p, int height, int seed, float thick = 1.f) {
	const auto font = Mono(24);
	const auto metrics = QFontMetrics(font);
	const auto cell = QSize(
		metrics.horizontalAdvance(QChar('M')),
		metrics.height());
	const auto ramp = QString::fromLatin1(".`:;+*");
	p.setFont(font);
	const auto columns = kCardWidth / cell.width() + 1;
	const auto rows = height / cell.height() + 1;
	for (auto row = 0; row != rows; ++row) {
		const auto y = row * cell.height();
		const auto edge = std::abs(y - height / 2.f) / (height / 2.f);
		const auto density = (0.03f + 0.2f * edge * edge * edge)
			* thick;
		for (auto column = 0; column != columns; ++column) {
			const auto hash = Hash(
				uint32(column),
				uint32(row),
				uint32(seed));
			if (Part(hash) >= density) {
				continue;
			}
			const auto index = (hash >> 16) % uint32(ramp.size());
			const auto glyph = ramp[int(index)];
			const auto alpha = int(
				(26 + int((hash >> 8) % 44U)) * thick);
			p.setPen(Color(
				((hash >> 20) & 1U) ? Tone.accent : Tone.dim,
				alpha));
			p.drawText(
				column * cell.width(),
				y + metrics.ascent(),
				QString(glyph));
		}
	}
}

// A picture filling the card, cut to its shape, kept for the next frames.
const QImage &Cover(const QImage &picture, QSize size) {
	static auto key = qint64();
	static auto cached = QImage();
	if (key != picture.cacheKey() || cached.size() != size) {
		const auto scaled = picture.scaled(
			size,
			Qt::KeepAspectRatioByExpanding,
			Qt::SmoothTransformation);
		cached = scaled.copy(
			(scaled.width() - size.width()) / 2,
			(scaled.height() - size.height()) / 2,
			size.width(),
			size.height());
		key = picture.cacheKey();
	}
	return cached;
}

void PaintBackdrop(QPainter &p, const Look &look, int height, int seed) {
	const auto rect = QRect(0, 0, kCardWidth, height);
	p.fillRect(rect, Color(Tone.ink));
	switch (look.backdrop) {
	case Backdrop::Eye: Field(p, height, seed); break;
	case Backdrop::Noise: Field(p, height, seed, 2.6f); break;
	case Backdrop::Solid: break;
	case Backdrop::Picture:
		p.drawImage(rect, Cover(look.picture, rect.size()));
		p.fillRect(rect, Color(Tone.ink, look.dim * 255 / 100));
		break;
	}
}

void FadeTo(QPainter &p, QRect rect, bool down) {
	if (!Fades) {
		return;
	}
	auto gradient = QLinearGradient(rect.topLeft(), rect.bottomLeft());
	gradient.setColorAt(down ? 0. : 1., Color(Tone.ink, 0));
	gradient.setColorAt(down ? 1. : 0., Color(Tone.ink, 255));
	p.fillRect(rect, gradient);
}

void Rule(QPainter &p, int baseline) {
	const auto font = Mono(22);
	const auto step = Advance(font, u"- "_q);
	auto line = QString();
	for (auto x = 0; x + step <= kWidth; x += step) {
		line += u"- "_q;
	}
	Draw(p, kSide, baseline, font, Tone.dim, line, 200);
}

// Glyph grid of the violet eye, kept between frames of one size.
struct EyeGrid {
	QSize area;
	int px = 0;
	QSize cell;
	int ascent = 0;
	int columns = 0;
	int rows = 0;
	std::vector<uint32> inks;
};

const EyeGrid &MakeEye(QSize area, int px) {
	static auto cached = EyeGrid();
	if (cached.area == area && cached.px == px) {
		return cached;
	}
	const auto font = Mono(px, true);
	const auto metrics = QFontMetrics(font);
	auto result = EyeGrid{
		.area = area,
		.px = px,
		.cell = QSize(
			std::max(metrics.horizontalAdvance(QChar('M')), 4),
			std::max(metrics.height(), 6)),
		.ascent = metrics.ascent(),
	};
	result.columns = area.width() / result.cell.width();
	result.rows = area.height() / result.cell.height();
	const auto size = QSizeF(
		result.columns * result.cell.width(),
		result.rows * result.cell.height());
	const auto unit = std::max(
		float(std::min(size.width() * 0.28, size.height() * 0.34)),
		10.f);
	auto violet = Violet();
	violet.resize(
		result.columns,
		result.rows,
		QSizeF(result.cell) / unit,
		size / 2. / unit);
	auto step = Violet::Step();
	step.dt = 0.04f;
	step.look = QPointF(0.35, -0.25);
	for (auto i = 0; i != 60; ++i) {
		step.now = crl::time(i * 40);
		[[maybe_unused]] const auto changed = violet.advance(step);
	}
	result.inks.resize(result.columns * result.rows);
	for (auto row = 0; row != result.rows; ++row) {
		for (auto column = 0; column != result.columns; ++column) {
			result.inks[row * result.columns + column]
				= violet.ink(column, row);
		}
	}
	cached = std::move(result);
	return cached;
}

// The violet ink of the eye moved onto the palette by its lightness.
[[nodiscard]] uint32 Recolor(uint32 rgb) {
	if (Tone == Palette()) {
		return rgb;
	}
	const auto lum = (0.3f * ((rgb >> 16) & 0xFFU)
		+ 0.59f * ((rgb >> 8) & 0xFFU)
		+ 0.11f * (rgb & 0xFFU)) / 255.f;
	return (lum < 0.5f)
		? Mix(Tone.dim, Tone.accent, lum * 2.f)
		: Mix(Tone.accent, Tone.text, (lum - 0.5f) * 2.f);
}

// The brand eye; rows show up top to bottom as the slide plays in.
void Eye(QPainter &p, QRect area, int px, float appear) {
	if (Measuring) {
		return;
	}
	const auto &grid = MakeEye(area.size(), px);
	const auto left = area.x()
		+ (area.width() - grid.columns * grid.cell.width()) / 2;
	const auto top = area.y()
		+ (area.height() - grid.rows * grid.cell.height()) / 2;
	const auto reveal = appear * (grid.rows + 4);
	p.setFont(Mono(px, true));
	for (auto row = 0; row != grid.rows; ++row) {
		if (row > reveal) {
			break;
		}
		const auto scan = std::clamp(
			1.f - (reveal - row) / 4.f,
			0.f,
			1.f);
		for (auto column = 0; column != grid.columns; ++column) {
			const auto ink
				= grid.inks[row * grid.columns + column];
			const auto glyph = int(ink >> 24);
			if (!glyph) {
				continue;
			}
			p.setPen(Color(Mix(
				Recolor(ink & 0xFFFFFFU),
				Tone.text,
				scan)));
			p.drawText(
				left + column * grid.cell.width(),
				top + row * grid.cell.height() + grid.ascent,
				QString(QChar(kGlyphSet[glyph])));
		}
	}
}

// A userpic as glyphs; without one a quiet sphere of noise.
void Face(QPainter &p, QRect rect, const QImage &userpic, int seed) {
	if (Measuring) {
		Note(rect.adjusted(-8, -8, 8, 8));
		return;
	}
	const auto font = Mono(std::max(rect.width() / 22, 6), true);
	const auto metrics = QFontMetrics(font);
	const auto cell = QSize(
		std::max(metrics.horizontalAdvance(QChar('M')), 3),
		std::max(
			int(metrics.horizontalAdvance(QChar('M')) * 1.85),
			5));
	const auto columns = std::max(rect.width() / cell.width(), 4);
	const auto rows = std::max(rect.height() / cell.height(), 4);
	const auto ramp = QString::fromLatin1(kFaceRamp);
	const auto picture = userpic.isNull()
		? QImage()
		: userpic.convertToFormat(QImage::Format_ARGB32).scaled(
			columns,
			rows,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
	auto lums = std::vector<float>(columns * rows, -1.f);
	auto low = 1.f;
	auto high = 0.f;
	for (auto row = 0; row != rows; ++row) {
		for (auto column = 0; column != columns; ++column) {
			const auto dx = (column + 0.5f) / columns * 2.f - 1.f;
			const auto dy = (row + 0.5f) / rows * 2.f - 1.f;
			const auto distance = std::hypot(dx, dy);
			if (distance > 1.f) {
				continue;
			}
			auto lum = 0.f;
			if (!picture.isNull()) {
				const auto pixel = picture.pixel(column, row);
				lum = (0.3f * qRed(pixel)
					+ 0.59f * qGreen(pixel)
					+ 0.11f * qBlue(pixel)) / 255.f;
			} else {
				const auto hash = Hash(
					uint32(column),
					uint32(row),
					seed);
				lum = (1.f - distance)
					* (0.35f + 0.65f * Part(hash));
			}
			lums[row * columns + column] = lum;
			low = std::min(low, lum);
			high = std::max(high, lum);
		}
	}
	const auto range = std::max(high - low, 0.05f);
	const auto left = rect.x()
		+ (rect.width() - columns * cell.width()) / 2;
	const auto top = rect.y()
		+ (rect.height() - rows * cell.height()) / 2;
	p.setFont(font);
	for (auto row = 0; row != rows; ++row) {
		for (auto column = 0; column != columns; ++column) {
			const auto lum = lums[row * columns + column];
			if (lum < 0.f) {
				continue;
			}
			const auto k = (lum - low) / range;
			const auto index = std::clamp(
				int(k * (ramp.size() - 1) + 0.5f),
				1,
				int(ramp.size()) - 1);
			p.setPen(Color(Mix(Tone.accent, Tone.text, k)));
			p.drawText(
				left + column * cell.width(),
				top + row * cell.height() + metrics.ascent(),
				QString(ramp[index]));
		}
	}
	p.setPen(QPen(Color(Tone.accent, 120), 2));
	p.setBrush(Qt::NoBrush);
	p.drawEllipse(QRectF(rect).adjusted(-8, -8, 8, 8));
	Note(rect.adjusted(-8, -8, 8, 8));
}

struct Frame {
	Format format = Format::Story;
	int height = kStoryHeight;
	int index = 0;
	int count = 1;

	[[nodiscard]] bool story() const {
		return format == Format::Story;
	}
	[[nodiscard]] int pick(int forStory, int forSquare) const {
		return story() ? forStory : forSquare;
	}
};

// The lowest line a block may reach above the mark.
[[nodiscard]] int Bottom(const Frame &f) {
	return f.height - f.pick(200, 130);
}

void Chrome(QPainter &p, const Card &card, const Frame &frame) {
	const auto top = frame.pick(110, 76);
	Draw(
		p,
		kSide,
		top,
		Mono(26, false, 4),
		Tone.accent,
		u"// CHAT WRAPPED"_q);
	DrawRight(
		p,
		kRight,
		top,
		Mono(26, false, 2),
		Tone.muted,
		u"%1 / %2"_q
			.arg(frame.index + 1, 2, 10, QChar('0'))
			.arg(frame.count, 2, 10, QChar('0')));
	Rule(p, top + frame.pick(40, 30));

	// The mark stays on every card; the look moves and sizes it a little.
	const auto &look = card.look;
	const auto scale = std::clamp(look.markScale, 90, 120) / 100.f;
	const auto px = int(std::round(34 * scale));
	const auto brand = Mono(px, true, int(std::round(14 * scale)));
	const auto eye = u"(@) "_q;
	const auto eyeFont = Mono(px, true);
	const auto width = Advance(eyeFont, eye)
		+ Advance(brand, card.phrases.brand);
	const auto place = [&](int length) {
		switch (look.mark) {
		case Align::Left: return kSide;
		case Align::Right: return kRight - length;
		case Align::Center: break;
		}
		return (kCardWidth - length) / 2;
	};
	const auto left = place(width);
	const auto baseline = frame.height - frame.pick(104, 62);
	Draw(p, left, baseline, eyeFont, Tone.accent, eye);
	Draw(
		p,
		left + Advance(eyeFont, eye),
		baseline,
		brand,
		Tone.text,
		card.phrases.brand);
	const auto tagline = Fit(
		Mono(22, false, 2),
		card.phrases.tagline,
		kWidth);
	const auto text = Elide(tagline, card.phrases.tagline, kWidth);
	Draw(
		p,
		place(Advance(tagline, text)),
		baseline + frame.pick(46, 34),
		tagline,
		Tone.muted,
		text);
}

void Title(
		QPainter &p,
		const Frame &frame,
		const QString &text,
		float appear) {
	p.setOpacity(appear);
	const auto font = Fit(
		Sans(frame.pick(84, 64), QFont::Bold),
		text,
		kWidth);
	Draw(
		p,
		kSide,
		frame.pick(320, 200) + int((1.f - appear) * 24),
		font,
		Tone.text,
		text);
	p.setOpacity(1.);
}

[[nodiscard]] QString NameOf(const Card &card, int index) {
	return (index < int(card.faces.size()))
		? card.faces[index].name
		: QString();
}

[[nodiscard]] QImage UserpicOf(const Card &card, int index) {
	return (index < int(card.faces.size()))
		? card.faces[index].userpic
		: QImage();
}

void PaintCoverNames(QPainter &p, const Card &card, const Frame &f, int y);

void PaintCover(QPainter &p, const Card &card, const Frame &f, Stage &stage) {
	const auto &r = card.stats;
	const auto eye = f.pick(720, 400);
	const auto eyeTop = f.pick(170, 100);
	const auto hero = QRect(0, eyeTop, kCardWidth, eye);
	if (card.look.backdrop == Backdrop::Noise) {
		const auto appear = stage.next();
		const auto side = eye - f.pick(120, 60);
		p.setOpacity(appear);
		Face(
			p,
			QRect(
				(kCardWidth - side) / 2,
				eyeTop + (eye - side) / 2,
				side,
				side),
			QImage(),
			3);
		p.setOpacity(1.);
	} else {
		Eye(p, hero, f.pick(20, 12), stage.next());
		FadeTo(
			p,
			QRect(
				0,
				eyeTop + eye - f.pick(160, 90),
				kCardWidth,
				f.pick(160, 90)),
			true);
		FadeTo(
			p,
			QRect(0, eyeTop, kCardWidth, f.pick(60, 30)),
			false);
	}

	auto y = eyeTop + eye + f.pick(60, 40) + Gap();
	auto a = stage.next();
	p.setOpacity(a);
	const auto label = Fit(
		Mono(f.pick(32, 26), false, 10),
		card.phrases.coverLabel,
		kWidth);
	DrawCentered(p, y, label, Tone.accent, card.phrases.coverLabel);

	a = stage.next();
	// A bigger number grows up into the label, so it moves down.
	y += int(std::round(f.pick(250, 190) * NumberScale));
	Glow(
		p,
		QPointF(kCardWidth / 2., y - f.pick(100, 70)),
		f.pick(460, 330),
		int(70 * a));
	p.setOpacity(a);
	const auto days = card.phrases.days(int(std::round(r.days * a)));
	const auto small = Sans(f.pick(68, 52), QFont::DemiBold);
	const auto big = FitMarked(
		Number(f.pick(300, 210)),
		small,
		card.phrases.days(r.days),
		kWidth);
	DrawMarked(
		p,
		0,
		y + int((1.f - a) * 30),
		days,
		big,
		small,
		Tone.text,
		Tone.text,
		true);

	a = stage.next();
	p.setOpacity(a);
	y += f.pick(96, 72);
	const auto since = card.phrases.since(
		QDateTime::fromSecsSinceEpoch(r.first).date());
	DrawCentered(
		p,
		y,
		Fit(Sans(f.pick(44, 34)), since, kWidth),
		Tone.muted,
		since);
	if (On(card, Block::CoverMessages)) {
		y += f.pick(70, 54);
		DrawMarked(
			p,
			0,
			y,
			card.phrases.messages(r.total),
			Number(f.pick(40, 32)),
			Sans(f.pick(40, 32)),
			Tone.bright,
			Tone.muted,
			true);
	}
	y += f.pick(56, 42);
	DrawCentered(
		p,
		y,
		Mono(f.pick(26, 22), false, 3),
		Tone.dim,
		card.phrases.period.toUpper());

	a = stage.next();
	p.setOpacity(a);
	PaintCoverNames(p, card, f, y);
	p.setOpacity(1.);
}

void PaintCoverNames(QPainter &p, const Card &card, const Frame &f, int y) {
	const auto &r = card.stats;
	if (!On(card, Block::CoverNames)
		|| (!card.group && r.people.size() < 2)) {
		return;
	}
	y += Gap();
	if (card.group) {
		y += f.pick(150, 60);
		const auto font = Fit(
			Sans(f.pick(54, 40), QFont::DemiBold),
			card.title,
			kWidth);
		DrawCentered(
			p,
			y,
			font,
			Tone.text,
			Elide(font, card.title, kWidth));
	} else if (f.story() && r.people.size() >= 2) {
		// Big enough to read on a 270 px wide thumbnail.
		y += 60;
		const auto size = 150;
		const auto shift = 200;
		const auto names = Sans(54, QFont::DemiBold);
		for (auto i = 0; i != 2; ++i) {
			const auto center = kCardWidth / 2
				+ (i ? shift : -shift);
			Face(
				p,
				QRect(center - size / 2, y, size, size),
				UserpicOf(card, i),
				i + 1);
			const auto name = Elide(
				names,
				NameOf(card, i),
				2 * shift - 20);
			Draw(
				p,
				center - Advance(names, name) / 2,
				y + size + 70,
				names,
				Tone.text,
				name);
		}
		DrawCentered(
			p,
			y + size / 2 + 16,
			Mono(48, true),
			Tone.accent,
			QString(QChar(0x00D7)));
	} else if (r.people.size() >= 2) {
		y += 56;
		const auto text = NameOf(card, 0)
			+ u"  \u00D7  "_q
			+ NameOf(card, 1);
		const auto font = Fit(
			Sans(44, QFont::DemiBold),
			text,
			kWidth);
		DrawCentered(
			p,
			y,
			font,
			Tone.text,
			Elide(font, text, kWidth));
	}
	p.setOpacity(1.);
}

// Who starts the day; returns where the next block goes.
[[nodiscard]] int PaintFirstOfDay(
		QPainter &p,
		const Card &card,
		const Frame &f,
		int y,
		float a) {
	const auto &people = card.stats.people;
	auto best = 0;
	auto days = 0;
	for (auto i = 0; i != int(people.size()); ++i) {
		days += people[i].firstOfDay;
		if (people[i].firstOfDay > people[best].firstOfDay) {
			best = i;
		}
	}
	if (!days) {
		return y;
	}
	y += Gap();
	const auto next = y + 230;
	p.setOpacity(a);
	Draw(
		p,
		kSide,
		y,
		Mono(f.pick(28, 24), false, 6),
		Tone.accent,
		card.phrases.firstLabel);
	y += f.pick(96, 74);
	const auto share = card.phrases.firstShare(Percent(
		people[best].firstOfDay,
		days));
	const auto shareFont = Mono(f.pick(44, 36), true);
	const auto name = Sans(f.pick(72, 54), QFont::Bold);
	Draw(
		p,
		kSide,
		y,
		name,
		Tone.text,
		Elide(
			name,
			NameOf(card, best),
			kWidth - Advance(shareFont, share) - 40));
	DrawRight(p, kRight, y, shareFont, Tone.bright, share);
	p.setOpacity(1.);
	return next;
}

void PaintPerDay(QPainter &p, const Card &card, int y, float a) {
	const auto &r = card.stats;
	if (r.activeDays < 1) {
		return;
	}
	y += Gap();
	p.setOpacity(a);
	Draw(
		p,
		kSide,
		y,
		Mono(28, false, 6),
		Tone.accent,
		card.phrases.perDay);
	const auto value = int(std::round(float(r.total) / r.activeDays * a));
	DrawMarked(
		p,
		kSide,
		y + 130,
		card.phrases.messages(value),
		Number(120),
		Sans(48, QFont::DemiBold),
		Tone.text,
		Tone.muted);
	p.setOpacity(1.);
}

void Bar(QPainter &p, int x, int baseline, int width, float share, int px) {
	const auto font = Mono(px, true);
	const auto step = Advance(font, u"#"_q);
	const auto cells = std::max(width / step, 1);
	const auto filled = int(std::round(
		cells * std::clamp(share, 0.f, 1.f)));
	auto full = QString(filled, QChar(0x2588));
	auto empty = QString(cells - filled, QChar(0x2591));
	// The halves touch by design, so the bar is one probed rect.
	const auto probe = std::exchange(Probe, nullptr);
	Draw(p, x, baseline, font, Tone.bright, full);
	Draw(p, x + filled * step, baseline, font, Tone.accent, empty, 150);
	Probe = probe;
	const auto metrics = QFontMetrics(font);
	Note(QRect(
		x,
		baseline - metrics.ascent(),
		cells * step,
		metrics.height()));
}

// Who starts the day and the daily average, one under the other.
void PaintTalkFacts(
		QPainter &p,
		const Card &card,
		const Frame &f,
		int y,
		Stage &stage) {
	if (On(card, Block::TalkFirst)) {
		y = PaintFirstOfDay(p, card, f, y, stage.next());
	}
	if (f.story() && On(card, Block::TalkPerDay)) {
		PaintPerDay(p, card, y, stage.next());
	}
}

void PaintTalk(QPainter &p, const Card &card, const Frame &f, Stage &stage) {
	const auto &r = card.stats;
	Title(p, f, card.phrases.talkTitle, stage.next());
	if (!card.group && r.people.size() >= 2) {
		const auto size = f.pick(240, 150);
		const auto top = f.pick(430, 250);
		const auto step = f.pick(330, 220);
		auto shift = 0;
		for (auto i = 0; i != 2; ++i) {
			const auto a = stage.next();
			p.setOpacity(a);
			shift += Gap();
			const auto y = top
				+ i * step
				+ shift
				+ int((1.f - a) * 24);
			const auto &person = r.people[i];
			Face(
				p,
				QRect(kSide, y, size, size),
				UserpicOf(card, i),
				i + 1);
			const auto x = kSide + size + f.pick(50, 40);
			const auto name = Sans(
				f.pick(46, 36),
				QFont::DemiBold);
			Draw(
				p,
				x,
				y + f.pick(62, 42),
				name,
				Tone.text,
				Elide(name, NameOf(card, i), kRight - x));
			const auto percent = u"%1%"_q.arg(Percent(
				person.messages,
				r.total));
			const auto percentFont = Number(f.pick(44, 34));
			const auto room = kRight
				- x
				- Advance(percentFont, percent)
				- 30;
			const auto count = Fit(
				Number(f.pick(136, 92)),
				Group(person.messages),
				room);
			Draw(
				p,
				x,
				y + f.pick(200, 130),
				count,
				Tone.text,
				Group(int(person.messages * a)));
			DrawRight(
				p,
				kRight,
				y + f.pick(200, 130),
				percentFont,
				Tone.bright,
				percent);
		}
		const auto a = stage.next();
		p.setOpacity(a);
		const auto share = float(r.people[0].messages)
			/ std::max(r.total, 1);
		shift += Gap();
		Bar(
			p,
			kSide,
			f.pick(1150, 730) + shift,
			kWidth,
			share * a,
			f.pick(48, 36));
		PaintTalkFacts(p, card, f, f.pick(1330, 830) + shift, stage);
	} else {
		const auto rows = std::min(
			int(r.people.size()),
			f.pick(5, 4));
		const auto top = f.pick(420, 250) + Gap();
		const auto step = f.pick(160, 122);
		const auto most = r.people.empty() ? 1 : r.people[0].messages;
		for (auto i = 0; i != rows; ++i) {
			const auto a = stage.next();
			p.setOpacity(a);
			const auto y = top + i * step;
			const auto &person = r.people[i];
			Draw(
				p,
				kSide,
				y + 62,
				Mono(40, true),
				Tone.accent,
				u"%1"_q.arg(i + 1, 2, 10, QChar('0')));
			const auto size = f.pick(104, 90);
			Face(
				p,
				QRect(kSide + 80, y, size, size),
				UserpicOf(card, i),
				i + 1);
			const auto x = kSide + 80 + size + 36;
			const auto count = Group(person.messages);
			const auto countFont = Number(44);
			const auto name = Sans(40, QFont::DemiBold);
			const auto room = kRight
				- x
				- Advance(countFont, count)
				- 30;
			Draw(
				p,
				x,
				y + 44,
				name,
				Tone.text,
				Elide(name, NameOf(card, i), room));
			DrawRight(
				p,
				kRight,
				y + 44,
				countFont,
				Tone.text,
				count);
			Bar(
				p,
				x,
				y + 92,
				kRight - x,
				a * person.messages / float(most),
				24);
		}
		const auto a = stage.next();
		p.setOpacity(a);
		const auto more = int(r.people.size()) - rows;
		if (more > 0) {
			Draw(
				p,
				kSide,
				top + rows * step + 20,
				Sans(36),
				Tone.muted,
				card.phrases.others(more));
		}
		const auto shift = top - f.pick(420, 250);
		PaintTalkFacts(p, card, f, f.pick(1360, 830) + shift, stage);
	}
	p.setOpacity(1.);
}

void Timeline(
		QPainter &p,
		const Frame &f,
		int baseline,
		qint64 start,
		qint64 end,
		float a) {
	const auto font = Mono(f.pick(34, 28), true);
	const auto step = Advance(font, u"#"_q);
	const auto cells = 48;
	const auto width = cells * step;
	const auto left = kSide + (kWidth - width) / 2;
	const auto from = QDateTime::fromSecsSinceEpoch(start).time();
	const auto first = (from.hour() * 60 + from.minute()) / 30;
	const auto length = int((end - start) / 1800) + 1;
	const auto metrics = QFontMetrics(font);
	Note(QRect(
		left,
		baseline - metrics.ascent(),
		width,
		metrics.height()));
	p.setFont(font);
	for (auto i = 0; i != cells && !Measuring; ++i) {
		const auto lit = ((i - first + cells) % cells)
			< std::min(length, cells);
		const auto shown = lit
			&& (((i - first + cells) % cells) < length * a);
		p.setPen(Color(
			shown ? Tone.bright : Tone.dim,
			shown ? 255 : 180));
		p.drawText(
			left + i * step,
			baseline,
			shown ? QString(QChar(0x2588)) : u"."_q);
	}
	const auto labels = Mono(f.pick(24, 20));
	for (auto hour = 0; hour <= 24; hour += 6) {
		const auto text = u"%1"_q.arg(hour, 2, 10, QChar('0'));
		const auto x = left
			+ hour * 2 * step
			- Advance(labels, text) / 2;
		Draw(
			p,
			x,
			baseline + f.pick(44, 36),
			labels,
			Tone.muted,
			text);
	}
}

void PaintRhythm(
		QPainter &p,
		const Card &card,
		const Frame &f,
		Stage &stage) {
	const auto &r = card.stats;
	Title(p, f, card.phrases.rhythmTitle, stage.next());

	const auto a = stage.next();
	const auto top = f.pick(430, 260) + Gap();
	const auto height = f.pick(660, 300);
	const auto font = Mono(f.pick(36, 24), true);
	const auto metrics = QFontMetrics(font);
	const auto columnWidth = kWidth / 24.f;
	const auto rows = height / metrics.height();
	const auto most = std::max(
		*std::max_element(r.hours.begin(), r.hours.end()),
		1);
	p.setFont(font);
	for (auto hour = 0; hour != 24 && !Measuring; ++hour) {
		const auto value = r.hours[hour];
		const auto level = float(value) / most * rows * a;
		const auto filled = value
			? std::max(int(std::ceil(level)), 1)
			: 0;
		const auto x = int(kSide
			+ hour * columnWidth
			+ (columnWidth
				- metrics.horizontalAdvance(QChar('#'))) / 2);
		const auto peak = (hour == r.busiestHour);
		for (auto k = 0; k != rows; ++k) {
			const auto y = top + height - k * metrics.height();
			if (k < filled) {
				const auto head = (k == filled - 1);
				const auto glyph = head
					? (peak ? '@' : '#')
					: ((k % 2) ? '+' : ':');
				const auto alpha = head
					? 255
					: 150 + 100 * k / std::max(rows, 1);
				p.setPen(Color(
					peak ? Tone.bright : Tone.accent,
					alpha));
				p.drawText(x, y, QString(QChar(glyph)));
			} else {
				p.setPen(Color(Tone.dim, 70));
				p.drawText(x, y, u"."_q);
			}
		}
	}
	const auto labels = Mono(f.pick(26, 22));
	for (auto hour = 0; hour <= 23; hour += 6) {
		const auto text = u"%1"_q.arg(hour, 2, 10, QChar('0'));
		const auto x = int(kSide + (hour + 0.5f) * columnWidth)
			- Advance(labels, text) / 2;
		Draw(
			p,
			x,
			top + height + f.pick(56, 44),
			labels,
			Tone.muted,
			text);
	}

	auto y = top + height + f.pick(150, 110);
	auto b = stage.next();
	p.setOpacity(b);
	if (r.busiestHour >= 0 && On(card, Block::RhythmPeak)) {
		y += Gap();
		Draw(
			p,
			kSide,
			y,
			Mono(f.pick(28, 24), false, 6),
			Tone.accent,
			card.phrases.peak);
		y += f.pick(160, 100);
		Draw(
			p,
			kSide,
			y,
			Number(f.pick(160, 100)),
			Tone.text,
			u"%1:00"_q.arg(r.busiestHour, 2, 10, QChar('0')));
		y += f.pick(40, 20);
	}
	b = stage.next();
	p.setOpacity(b);
	if (r.busiestDay.isValid() && On(card, Block::RhythmDay)) {
		const auto text = card.phrases.busiestDay(
			r.busiestDay,
			r.busiestDayCount);
		y += Gap();
		const auto box = QRect(kSide, y, kWidth, f.pick(120, 50));
		DrawWrapped(p, box, Sans(f.pick(40, 32)), Tone.muted, text);
		y += box.height();
	}
	b = stage.next();
	p.setOpacity(b);
	if (r.streak > 1 && On(card, Block::RhythmStreak)) {
		y += f.pick(130, 70) + Gap();
		DrawMarked(
			p,
			kSide,
			y,
			card.phrases.streak(r.streak),
			Number(f.pick(100, 64)),
			Sans(f.pick(44, 32), QFont::DemiBold),
			Tone.bright,
			Tone.text);
	}
	Q_UNUSED(a);
	p.setOpacity(1.);
}

int PaintLongest(
	QPainter &p,
	const Card &card,
	const Frame &f,
	int y,
	Stage &stage);
void PaintNight(
	QPainter &p,
	const Card &card,
	const Frame &f,
	int y,
	float a);

void PaintSpeed(QPainter &p, const Card &card, const Frame &f, Stage &stage) {
	const auto &r = card.stats;
	Title(p, f, card.phrases.speedTitle, stage.next());
	auto shown = 0;
	auto y = f.pick(430, 270);
	const auto longest = (r.longest.messages > 1)
		&& On(card, Block::SpeedLongest);
	// A square has room for the longest talk under two rows only.
	const auto rows = (card.group && (f.story() || !longest)) ? 3 : 2;
	const auto most = On(card, Block::SpeedReplies) ? rows : 0;
	for (auto i = 0; i != int(r.people.size()) && shown < most; ++i) {
		const auto &person = r.people[i];
		if (person.replyMedian < 0) {
			continue;
		}
		++shown;
		y += Gap();
		const auto a = stage.next();
		p.setOpacity(a);
		const auto duration = card.phrases.duration(
			qint64(std::round(person.replyMedian * a)));
		if (f.story() && !card.group) {
			Face(
				p,
				QRect(kSide, y, 110, 110),
				UserpicOf(card, i),
				i + 1);
			const auto name = Sans(46, QFont::DemiBold);
			Draw(
				p,
				kSide + 150,
				y + 48,
				name,
				Tone.text,
				Elide(name, NameOf(card, i), kWidth - 150));
			Draw(
				p,
				kSide + 150,
				y + 98,
				Sans(34),
				Tone.muted,
				card.phrases.repliesIn);
			const auto font = Fit(
				Number(110),
				card.phrases.duration(person.replyMedian),
				kWidth - 150);
			Draw(
				p,
				kSide + 150,
				y + 215,
				font,
				Tone.bright,
				duration);
			y += 275;
		} else {
			const auto font = Number(f.pick(84, 72));
			const auto name = Sans(
				f.pick(44, 38),
				QFont::DemiBold);
			const auto room = kWidth
				- Advance(font, duration)
				- 30;
			Draw(
				p,
				kSide,
				y + f.pick(46, 40),
				name,
				Tone.text,
				Elide(name, NameOf(card, i), room));
			Draw(
				p,
				kSide,
				y + f.pick(98, 86),
				Sans(f.pick(34, 30)),
				Tone.muted,
				card.phrases.repliesIn);
			DrawRight(
				p,
				kRight,
				y + f.pick(74, 64),
				font,
				Tone.bright,
				duration);
			y += f.pick(180, 150);
		}
	}
	if (longest) {
		y = PaintLongest(p, card, f, y + Gap(), stage);
	}
	if (On(card, Block::SpeedNight)) {
		PaintNight(p, card, f, y, stage.next());
	}
	p.setOpacity(1.);
}

[[nodiscard]] int Night(const Result &r) {
	return std::accumulate(r.hours.begin(), r.hours.begin() + 6, 0);
}

// Share of messages after midnight, where the slide has room for it.
void PaintNight(
		QPainter &p,
		const Card &card,
		const Frame &f,
		int y,
		float a) {
	const auto night = Night(card.stats);
	// Whether it fits is decided in the plain layout, without the gaps.
	const auto plain = y - Gaps * Room + f.pick(174, 114);
	if (!night || plain > Bottom(f)) {
		return;
	}
	const auto top = y + f.pick(90, 50) + Gap();
	const auto bottom = top + f.pick(84, 64);
	p.setOpacity(a);
	Draw(
		p,
		kSide,
		top,
		Mono(f.pick(28, 24), false, 6),
		Tone.accent,
		card.phrases.nightTitle);
	const auto text = card.phrases.nightShare(Percent(
		night,
		card.stats.total));
	const auto small = Sans(f.pick(40, 32));
	const auto big = FitMarked(
		Number(f.pick(64, 52)),
		small,
		text,
		kWidth);
	DrawMarked(
		p,
		kSide,
		bottom,
		text,
		big,
		small,
		Tone.bright,
		Tone.muted);
	p.setOpacity(1.);
}

int PaintLongest(
		QPainter &p,
		const Card &card,
		const Frame &f,
		int y,
		Stage &stage) {
	const auto &r = card.stats;
	const auto a = stage.next();
	p.setOpacity(a);
	y += f.pick(90, 40);
	Draw(
		p,
		kSide,
		y,
		Mono(f.pick(28, 24), false, 6),
		Tone.accent,
		card.phrases.longestTitle);
	y += f.pick(170, 110);
	const auto length = r.longest.end - r.longest.start;
	Draw(
		p,
		kSide,
		y,
		Fit(
			Number(f.pick(160, 100)),
			card.phrases.duration(length),
			kWidth),
		Tone.text,
		card.phrases.duration(qint64(length * a)));
	y += f.pick(80, 56);
	const auto messages = card.phrases.longestMessages(
		r.longest.messages);
	const auto span = card.phrases.span(r.longest.start, r.longest.end);
	if (f.story()) {
		DrawMarked(
			p,
			kSide,
			y,
			messages,
			Number(40),
			Sans(40),
			Tone.bright,
			Tone.muted);
		y += 64;
		Draw(
			p,
			kSide,
			y,
			Fit(Sans(40), span, kWidth),
			Tone.text,
			span);
		y += 130;
	} else {
		const auto line = Split(messages);
		Draw(
			p,
			kSide,
			y,
			Fit(
				Sans(32),
				line.before
					+ line.big
					+ line.after
					+ u"  ·  "_q
					+ span,
				kWidth),
			Tone.muted,
			line.before
				+ line.big
				+ line.after
				+ u"  ·  "_q
				+ span);
		y += 70;
	}
	Timeline(p, f, y, r.longest.start, r.longest.end, stage.next());
	p.setOpacity(1.);
	return y + f.pick(44, 36);
}

void EmojiRow(
		QPainter &p,
		const Card &card,
		int y,
		int size,
		int count,
		float a) {
	const auto &list = card.stats.emoji;
	const auto shown = std::min(int(list.size()), count);
	if (!shown || !card.drawEmoji) {
		return;
	}
	const auto gap = (shown > 1)
		? std::min((kWidth - shown * size) / (shown - 1), size / 2)
		: 0;
	const auto labels = Mono(std::max(size / 4, 20), true);
	for (auto i = 0; i != shown; ++i) {
		const auto x = kSide + i * (size + gap);
		const auto k = std::clamp(a * 1.4f - i * 0.08f, 0.f, 1.f);
		p.setOpacity(k);
		const auto rise = int((1.f - k) * size / 3);
		const auto rect = QRect(x, y + rise, size, size);
		if (!Measuring) {
			card.drawEmoji(p, list[i].key, rect);
		}
		Note(rect);
		const auto text = QChar(0x00D7) + Group(list[i].value);
		Draw(
			p,
			x + (size - Advance(labels, text)) / 2,
			y + size + size / 3 + 4,
			labels,
			Tone.muted,
			text);
	}
	p.setOpacity(1.);
}

void PaintWords(QPainter &p, const Card &card, const Frame &f, Stage &stage) {
	const auto &r = card.stats;
	Title(p, f, card.phrases.wordsTitle, stage.next());
	const auto wide = !On(card, Block::Words) || r.words.empty();
	auto y = wide ? f.pick(560, 330) : f.pick(430, 270);
	if (!wide) {
		y += Gap();
		auto a = stage.next();
		p.setOpacity(a);
		const auto &top = r.words.front();
		Draw(p, kSide, y + 20, Mono(28, true), Tone.accent, u"01"_q);
		const auto count = Group(top.value);
		const auto countFont = Number(f.pick(56, 44));
		const auto room = kWidth - Advance(countFont, count) - 40;
		const auto word = Fit(
			Sans(f.pick(120, 88), QFont::Bold),
			top.key,
			room);
		Glow(
			p,
			QPointF(kSide + 200, y + f.pick(90, 60)),
			f.pick(300, 200),
			int(50 * a));
		p.setOpacity(a);
		Draw(
			p,
			kSide,
			y + f.pick(150, 100),
			word,
			Tone.text,
			Elide(word, top.key, room));
		DrawRight(
			p,
			kRight,
			y + f.pick(150, 100),
			countFont,
			Tone.bright,
			count);
		y += f.pick(260, 170);
		const auto rows = std::min(int(r.words.size()), f.pick(8, 5));
		const auto mono = Mono(f.pick(34, 28), true);
		const auto number = Number(f.pick(34, 28));
		const auto sans = Sans(f.pick(44, 34), QFont::DemiBold);
		for (auto i = 1; i < rows; ++i) {
			a = stage.next();
			p.setOpacity(a);
			const auto &entry = r.words[i];
			Draw(
				p,
				kSide,
				y,
				mono,
				Tone.accent,
				u"%1"_q.arg(i + 1, 2, 10, QChar('0')));
			const auto x = kSide + f.pick(80, 66);
			const auto text = Elide(sans, entry.key, 560);
			Draw(p, x, y, sans, Tone.text, text);
			const auto value = Group(entry.value);
			const auto right = kRight
				- Advance(number, value)
				- 20;
			const auto dot = Advance(mono, u"."_q);
			auto leader = QString();
			for (auto lx = x + Advance(sans, text) + 20;
				lx + dot <= right; lx += dot) {
				leader += QChar('.');
			}
			Draw(
				p,
				right - Advance(mono, leader),
				y,
				mono,
				Tone.dim,
				leader);
			DrawRight(p, kRight, y, number, Tone.bright, value);
			y += f.pick(80, 56);
		}
		y += f.pick(40, 10);
	}
	if (!r.emoji.empty() && On(card, Block::Emoji)) {
		y += Gap();
		const auto a = stage.next();
		p.setOpacity(a);
		Draw(
			p,
			kSide,
			y + 20,
			Mono(f.pick(28, 24), false, 6),
			Tone.accent,
			card.phrases.emojiTitle);
		p.setOpacity(1.);
		const auto size = wide ? f.pick(150, 120) : f.pick(120, 84);
		EmojiRow(p, card, y + f.pick(56, 42), size, wide ? 5 : 6, a);
		y += f.pick(56, 42) + size + size / 3 + f.pick(60, 20);
	}
	if (r.laughs > 0 && On(card, Block::Laughs)) {
		const auto a = stage.next();
		p.setOpacity(a);
		y += (wide ? f.pick(260, 150) : f.pick(110, 60)) + Gap();
		const auto small = Sans(f.pick(44, 32), QFont::DemiBold);
		const auto big = FitMarked(
			Number(wide ? f.pick(140, 100) : f.pick(100, 64)),
			small,
			card.phrases.laughs(r.laughs),
			kWidth);
		DrawMarked(
			p,
			kSide,
			y,
			card.phrases.laughs(int(r.laughs * a)),
			big,
			small,
			Tone.bright,
			Tone.text);
	}
	p.setOpacity(1.);
}

void PaintMedia(QPainter &p, const Card &card, const Frame &f, Stage &stage) {
	const auto &r = card.stats;
	Title(p, f, card.phrases.mediaTitle, stage.next());
	struct Line {
		int count = 0;
		const std::function<QString(int)> *text = nullptr;
	};
	const auto lines = std::vector<Line>{
		{ r.voices, &card.phrases.voices },
		{ r.rounds, &card.phrases.rounds },
		{ r.photos, &card.phrases.photos },
		{ r.videos, &card.phrases.videos },
		{ r.stickersSent, &card.phrases.stickers },
	};
	auto y = f.pick(580, 360);
	auto shown = 0;
	for (const auto &line : lines) {
		if (!line.count || shown == f.pick(5, 4)) {
			continue;
		}
		++shown;
		y += Gap();
		const auto a = stage.next();
		p.setOpacity(a);
		const auto text = (*line.text)(
			int(std::round(line.count * a)));
		const auto small = Sans(f.pick(54, 38), QFont::DemiBold);
		const auto big = FitMarked(
			Number(f.pick(160, 96)),
			small,
			(*line.text)(line.count),
			kWidth);
		DrawMarked(
			p,
			kSide,
			y + int((1.f - a) * 24),
			text,
			big,
			small,
			Tone.text,
			Tone.muted);
		y += f.pick(210, 135);
	}
	if (!r.stickers.empty()
		&& card.drawEmoji
		&& On(card, Block::MediaSticker)) {
		const auto a = stage.next();
		p.setOpacity(a);
		const auto size = f.pick(150, 100);
		const auto top = y - f.pick(60, 50) + Gap();
		Glow(
			p,
			QPointF(kSide + size / 2., top + size / 2.),
			size,
			int(80 * a));
		p.setOpacity(a);
		const auto rect = QRect(kSide, top, size, size);
		if (!Measuring) {
			card.drawEmoji(p, r.stickers.front().emoji, rect);
		}
		Note(rect);
		const auto x = kSide + size + 50;
		const auto label = Fit(
			Mono(f.pick(28, 24), false, 6),
			card.phrases.topSticker,
			kRight - x);
		Draw(
			p,
			x,
			top + size / 2 - f.pick(10, 6),
			label,
			Tone.accent,
			card.phrases.topSticker);
		Draw(
			p,
			x,
			top + size - f.pick(4, 0),
			Number(f.pick(72, 52)),
			Tone.text,
			QChar(0x00D7) + Group(r.stickers.front().value));
	}
	p.setOpacity(1.);
}

// Finds where the blocks end, then gives the free height to the gaps.
template <typename Body>
void Spread(const Frame &f, Body &&body) {
	static auto device = QImage(
		1,
		1,
		QImage::Format_ARGB32_Premultiplied);
	auto rects = std::vector<QRect>();
	const auto probe = std::exchange(Probe, &rects);
	Room = Gaps = 0;
	Measuring = true;
	{
		auto q = QPainter(&device);
		auto stage = Stage(1.f);
		body(q, stage);
	}
	Measuring = false;
	Probe = probe;
	auto bottom = 0;
	for (const auto &rect : rects) {
		bottom = std::max(bottom, rect.y() + rect.height());
	}
	const auto free = Bottom(f) - bottom;
	// The last block sits on the bottom line, a lone one half a gap up.
	const auto share = (Gaps > 1) ? float(Gaps) : 1.5f;
	Room = (Gaps > 0 && free > 0) ? int(free / share) : 0;
	Blocks = std::exchange(Gaps, 0);
}

[[nodiscard]] bool Replies(const Result &r) {
	const auto measured = [](const Person &person) {
		return person.replyMedian >= 0;
	};
	return std::any_of(r.people.begin(), r.people.end(), measured);
}

[[nodiscard]] bool Shown(const Card &card, Slide slide) {
	const auto &r = card.stats;
	switch (slide) {
	case Slide::Cover: return true;
	case Slide::Talk: return !r.people.empty();
	case Slide::Rhythm: return (r.total > 0);
	case Slide::Speed:
		return (Replies(r) && On(card, Block::SpeedReplies))
			|| (r.longest.messages > 1
				&& On(card, Block::SpeedLongest))
			|| (Night(r) > 0 && On(card, Block::SpeedNight));
	case Slide::Words:
		return (!r.words.empty() && On(card, Block::Words))
			|| (!r.emoji.empty() && On(card, Block::Emoji))
			|| (r.laughs > 0 && On(card, Block::Laughs));
	case Slide::Media:
		return r.voices
			|| r.rounds
			|| r.photos
			|| r.videos
			|| r.stickersSent
			|| (!r.stickers.empty()
				&& On(card, Block::MediaSticker));
	}
	return false;
}

} // namespace

int CardHeight(Format format) {
	return (format == Format::Story) ? kStoryHeight : kSquareHeight;
}

bool On(const Card &card, Block block) {
	return !(card.look.blocksOff & uint32(block));
}

std::vector<Slide> Slides(const Card &card) {
	auto result = std::vector<Slide>();
	for (const auto slide : card.look.slides) {
		if (Shown(card, slide)) {
			result.push_back(slide);
		}
	}
	if (result.empty()) {
		result.push_back(Slide::Cover);
	}
	return result;
}

void SetProbe(std::vector<QRect> *rects) {
	Probe = rects;
}

int LastBlocks() {
	return Blocks;
}

void Paint(
		QPainter &p,
		const Card &card,
		Slide slide,
		Format format,
		float progress) {
	const auto slides = Slides(card);
	const auto found = std::find(slides.begin(), slides.end(), slide);
	const auto frame = Frame{
		.format = format,
		.height = CardHeight(format),
		.index = int(found - slides.begin()),
		.count = int(slides.size()),
	};
	Begin(card.look);
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	PaintBackdrop(p, card.look, frame.height, int(slide) + 1);
	if (slide != Slide::Cover && card.look.backdrop != Backdrop::Solid) {
		Glow(
			p,
			QPointF(kCardWidth * 0.85, frame.height * 0.18),
			520,
			34);
	}
	Chrome(p, card, frame);
	const auto body = [&](QPainter &q, Stage &stage) {
		switch (slide) {
		case Slide::Cover: PaintCover(q, card, frame, stage); break;
		case Slide::Talk: PaintTalk(q, card, frame, stage); break;
		case Slide::Rhythm: PaintRhythm(q, card, frame, stage); break;
		case Slide::Speed: PaintSpeed(q, card, frame, stage); break;
		case Slide::Words: PaintWords(q, card, frame, stage); break;
		case Slide::Media: PaintMedia(q, card, frame, stage); break;
		}
	};
	Spread(frame, body);
	auto stage = Stage(progress);
	body(p, stage);
	Room = Gaps = 0;
	p.restore();
}

void PaintWaitingBack(QPainter &p, const Look &look) {
	Begin(look);
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	PaintBackdrop(p, look, kWaitingHeight, 7);
	if (look.backdrop != Backdrop::Solid) {
		Glow(p, QPointF(kCardWidth / 2., 230), 420, 40);
	}
	Eye(p, kWaitingEye, 12, 1.f);
	p.restore();
}

void PaintWaitingFront(
		QPainter &p,
		const Look &look,
		float scan,
		float fraction,
		const QString &status,
		const QString &detail) {
	Begin(look);
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	const auto &eye = kWaitingEye;
	const auto band = 90;
	const auto y = eye.y() - band + int(scan * (eye.height() + band));
	auto gradient = QLinearGradient(0, y, 0, y + band);
	gradient.setColorAt(0., Color(Tone.bright, 0));
	gradient.setColorAt(0.5, Color(Tone.bright, 70));
	gradient.setColorAt(1., Color(Tone.bright, 0));
	p.fillRect(QRect(0, y, kCardWidth, band).intersected(eye), gradient);
	FadeTo(p, QRect(0, eye.bottom() - 80, kCardWidth, 80), true);

	const auto text = Fit(Sans(44, QFont::DemiBold), status, kWidth);
	DrawCentered(p, 500, text, Tone.text, status);
	if (fraction >= 0.f) {
		Bar(
			p,
			kSide,
			570,
			kWidth,
			std::clamp(fraction, 0.f, 1.f),
			30);
	}
	const auto small = Fit(Mono(30), detail, kWidth);
	DrawCentered(
		p,
		(fraction >= 0.f) ? 625 : 570,
		small,
		Tone.muted,
		detail);
	p.restore();
}

QImage Render(const Card &card, Slide slide, Format format) {
	auto result = QImage(
		kCardWidth,
		CardHeight(format),
		QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::black);
	auto p = QPainter(&result);
	Paint(p, card, slide, format, 1.f);
	p.end();
	return result;
}

} // namespace WhiteFeatures::ChatWrapped
