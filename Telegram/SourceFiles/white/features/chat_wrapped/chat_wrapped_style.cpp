// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_wrapped/chat_wrapped_style.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtGui/QColor>

#include <cmath>
#include <numbers>

namespace WhiteFeatures::ChatWrapped {
namespace {

constexpr auto kSlideCount = 6;
constexpr auto kAllBlocks = 0x3FFFU;
constexpr auto kAllSlides = (1U << kSlideCount) - 1;
constexpr auto kTextContrast = 4.5;
constexpr auto kAccentContrast = 3.;

[[nodiscard]] double Linear(uint32 channel) {
	const auto c = (channel & 0xFFU) / 255.;
	return (c <= 0.03928)
		? (c / 12.92)
		: std::pow((c + 0.055) / 1.055, 2.4);
}

[[nodiscard]] double Luminance(uint32 rgb) {
	return 0.2126 * Linear(rgb >> 16)
		+ 0.7152 * Linear(rgb >> 8)
		+ 0.0722 * Linear(rgb);
}

[[nodiscard]] uint32 Mix(uint32 a, uint32 b, double k) {
	const auto channel = [&](int shift) {
		const auto from = double((a >> shift) & 0xFFU);
		const auto to = double((b >> shift) & 0xFFU);
		return uint32(std::lround(from + (to - from) * k)) << shift;
	};
	return channel(16) | channel(8) | channel(0);
}

// Moves the color to black or white until it reads well on the background.
[[nodiscard]] uint32 Readable(
		uint32 color,
		uint32 background,
		double ratio,
		bool *corrected) {
	const auto light = (Luminance(background) > 0.18);
	const auto target = light ? 0x000000U : 0xFFFFFFU;
	for (auto step = 0; step <= 20; ++step) {
		const auto result = Mix(color, target, step / 20.);
		if (Contrast(result, background) >= ratio) {
			if (step && corrected) {
				*corrected = true;
			}
			return result;
		}
	}
	if (corrected) {
		*corrected = true;
	}
	return target;
}

[[nodiscard]] Palette Derive(const Colors &colors, bool *corrected) {
	const auto ink = colors.background & 0xFFFFFFU;
	const auto text = Readable(
		colors.text,
		ink,
		kTextContrast,
		corrected);
	const auto accent = Readable(
		colors.accent,
		ink,
		kAccentContrast,
		corrected);
	const auto bright = Mix(accent, text, 0.45);
	const auto muted = Mix(text, ink, 0.38);
	return {
		.ink = ink,
		.accent = accent,
		.bright = Readable(bright, ink, kTextContrast, nullptr),
		.text = text,
		.muted = Readable(muted, ink, kTextContrast, nullptr),
		.dim = Mix(text, ink, 0.72),
	};
}

[[nodiscard]] QString Hex(uint32 rgb) {
	return QColor(QRgb(rgb | 0xFF000000U)).name();
}

[[nodiscard]] uint32 ParseHex(const QJsonValue &value, uint32 fallback) {
	const auto color = QColor(value.toString());
	return color.isValid() ? (color.rgb() & 0xFFFFFFU) : fallback;
}

[[nodiscard]] int Choice(
		const QJsonObject &object,
		const QString &key,
		int count,
		int fallback) {
	const auto value = object.value(key).toInt(fallback);
	return (value >= 0 && value < count) ? value : fallback;
}

[[nodiscard]] int Ranged(
		const QJsonObject &object,
		const QString &key,
		int from,
		int till,
		int fallback) {
	return std::clamp(object.value(key).toInt(fallback), from, till);
}

[[nodiscard]] QString Line(const QJsonValue &value, int limit) {
	return value.toString().simplified().left(limit);
}

[[nodiscard]] std::vector<Slide> ParseOrder(const QJsonArray &list) {
	auto result = std::vector<Slide>();
	auto seen = 0U;
	for (const auto &entry : list) {
		const auto index = entry.toInt(-1);
		if (index < 0
			|| index >= kSlideCount
			|| (seen & (1U << index))) {
			continue;
		}
		seen |= (1U << index);
		result.push_back(Slide(index));
	}
	for (const auto slide : Look().slides) {
		if (!(seen & (1U << int(slide)))) {
			result.push_back(slide);
		}
	}
	return result;
}

} // namespace

QJsonObject Pack(const Style &style) {
	auto order = QJsonArray();
	for (const auto slide : style.order) {
		order.push_back(int(slide));
	}
	return QJsonObject{
		{ u"theme"_q, int(style.theme) },
		{ u"background"_q, Hex(style.custom.background) },
		{ u"accent"_q, Hex(style.custom.accent) },
		{ u"text"_q, Hex(style.custom.text) },
		{ u"backdrop"_q, int(style.backdrop) },
		{ u"picture"_q, style.picture },
		{ u"dim"_q, style.dim },
		{ u"sansNumbers"_q, style.sansNumbers },
		{ u"scale"_q, style.scale },
		{ u"order"_q, order },
		{ u"slidesOff"_q, int(style.slidesOff) },
		{ u"blocksOff"_q, int(style.blocksOff) },
		{ u"title"_q, style.title },
		{ u"caption"_q, style.caption },
		{ u"names"_q, int(style.names) },
		{ u"myLabel"_q, style.myLabel },
		{ u"theirLabel"_q, style.theirLabel },
		{ u"mark"_q, int(style.mark) },
		{ u"markScale"_q, style.markScale },
	};
}

Style Unpack(const QJsonObject &object) {
	const auto base = Style();
	auto result = Style();
	result.theme = Theme(Choice(object, u"theme"_q, 6, 0));
	result.custom = {
		.background = ParseHex(
			object.value(u"background"_q),
			base.custom.background),
		.accent = ParseHex(
			object.value(u"accent"_q),
			base.custom.accent),
		.text = ParseHex(object.value(u"text"_q), base.custom.text),
	};
	result.backdrop = Backdrop(Choice(object, u"backdrop"_q, 4, 0));
	result.picture = object.value(u"picture"_q).toString();
	result.dim = Ranged(object, u"dim"_q, kDimMin, kDimMax, base.dim);
	result.sansNumbers = object.value(u"sansNumbers"_q).toBool();
	result.scale = Ranged(object, u"scale"_q, kScaleMin, kScaleMax, 100);
	result.order = ParseOrder(object.value(u"order"_q).toArray());
	result.slidesOff = uint32(object.value(u"slidesOff"_q).toInt())
		& kAllSlides;
	if (result.slidesOff == kAllSlides) {
		result.slidesOff = 0;
	}
	result.blocksOff = uint32(object.value(u"blocksOff"_q).toInt())
		& kAllBlocks;
	result.title = Line(object.value(u"title"_q), kTitleLimit);
	result.caption = Line(object.value(u"caption"_q), kCaptionLimit);
	result.names = Names(Choice(object, u"names"_q, 3, 0));
	result.myLabel = Line(object.value(u"myLabel"_q), kLabelLimit);
	result.theirLabel = Line(object.value(u"theirLabel"_q), kLabelLimit);
	result.mark = Align(Choice(object, u"mark"_q, 3, 0));
	result.markScale = Ranged(
		object,
		u"markScale"_q,
		kMarkScaleMin,
		kMarkScaleMax,
		100);
	return result;
}

Saved Load(const QString &path) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}
	const auto root = QJsonDocument::fromJson(file.readAll()).object();
	auto result = Saved{
		.last = Unpack(root.value(u"last"_q).toObject()),
	};
	for (const auto &entry : root.value(u"presets"_q).toArray()) {
		const auto preset = entry.toObject();
		const auto name = Line(
			preset.value(u"name"_q),
			kPresetNameLimit);
		const auto full = (int(result.presets.size())
			>= kPresetsLimit);
		if (name.isEmpty() || full) {
			continue;
		}
		result.presets.push_back({
			.name = name,
			.style = Unpack(preset.value(u"style"_q).toObject()),
		});
	}
	return result;
}

bool Store(const QString &path, const Saved &saved) {
	auto presets = QJsonArray();
	for (const auto &preset : saved.presets) {
		presets.push_back(QJsonObject{
			{ u"name"_q, preset.name },
			{ u"style"_q, Pack(preset.style) },
		});
	}
	const auto root = QJsonObject{
		{ u"last"_q, Pack(saved.last) },
		{ u"presets"_q, presets },
	};
	auto file = QSaveFile(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return false;
	}
	file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	return file.commit();
}

double Contrast(uint32 a, uint32 b) {
	const auto first = Luminance(a);
	const auto second = Luminance(b);
	const auto light = std::max(first, second);
	const auto dark = std::min(first, second);
	return (light + 0.05) / (dark + 0.05);
}

uint32 AccentFrom(const QImage &image) {
	if (image.isNull()) {
		return 0;
	}
	constexpr auto kSide = 24;
	const auto small = image.scaled(
		kSide,
		kSide,
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation).convertToFormat(
			QImage::Format_ARGB32);
	auto x = 0.;
	auto y = 0.;
	auto weight = 0.;
	for (auto row = 0; row != kSide; ++row) {
		for (auto column = 0; column != kSide; ++column) {
			const auto color = QColor::fromRgba(
				small.pixel(column, row));
			const auto hue = color.hsvHueF();
			const auto w = color.hsvSaturationF()
				* color.valueF()
				* color.alphaF();
			if (hue < 0. || w < 0.12) {
				continue;
			}
			const auto angle = hue * 2. * std::numbers::pi;
			x += std::cos(angle) * w;
			y += std::sin(angle) * w;
			weight += w;
		}
	}
	if (weight < kSide * kSide * 0.05) {
		return 0;
	}
	auto hue = std::atan2(y, x) / (2. * std::numbers::pi);
	if (hue < 0.) {
		hue += 1.;
	}
	return QColor::fromHsvF(float(hue), 0.62f, 0.92f).rgb() & 0xFFFFFFU;
}

Palette MakePalette(const Style &style, uint32 avatar, bool *corrected) {
	if (corrected) {
		*corrected = false;
	}
	switch (style.theme) {
	case Theme::Violet: return Palette();
	case Theme::Crimson:
		return Derive({ 0x030304U, 0xD0303CU, 0xF2F5FCU }, nullptr);
	case Theme::Light:
		return Derive({ 0xF5F2FAU, 0x6A3FD0U, 0x17121FU }, nullptr);
	case Theme::Mono:
		return Derive({ 0x000000U, 0xC8C8C8U, 0xFFFFFFU }, nullptr);
	case Theme::Avatar: {
		const auto accent = avatar ? avatar : Palette().accent;
		const auto colors = Colors{
			Mix(0x050505U, accent, 0.08),
			accent,
			Mix(0xFFFFFFU, accent, 0.06),
		};
		return Derive(colors, nullptr);
	}
	case Theme::Custom: return Derive(style.custom, corrected);
	}
	return Palette();
}

Look MakeLook(
		const Style &style,
		uint32 avatar,
		const QImage &picture,
		const QString &sans) {
	const auto missing = (style.backdrop == Backdrop::Picture)
		&& picture.isNull();
	auto result = Look{
		.palette = MakePalette(style, avatar),
		.backdrop = missing ? Backdrop::Solid : style.backdrop,
		.picture = picture,
		.dim = style.dim,
		.sansNumbers = style.sansNumbers,
		.scale = style.scale,
		.sans = sans,
		.mark = style.mark,
		.markScale = style.markScale,
		.slides = {},
		.blocksOff = style.blocksOff,
	};
	for (const auto slide : style.order) {
		if (SlideOn(style, slide)) {
			result.slides.push_back(slide);
		}
	}
	return result;
}

bool SlideOn(const Style &style, Slide slide) {
	return !(style.slidesOff & (1U << int(slide)));
}

void SetSlideOn(Style &style, Slide slide, bool on) {
	const auto bit = (1U << int(slide));
	style.slidesOff = on
		? (style.slidesOff & ~bit)
		: (style.slidesOff | bit);
	if (style.slidesOff == kAllSlides) {
		style.slidesOff &= ~bit;
	}
}

bool BlockOn(const Style &style, Block block) {
	return !(style.blocksOff & uint32(block));
}

void SetBlockOn(Style &style, Block block, bool on) {
	const auto bit = uint32(block);
	style.blocksOff = on
		? (style.blocksOff & ~bit)
		: (style.blocksOff | bit);
}

} // namespace WhiteFeatures::ChatWrapped
