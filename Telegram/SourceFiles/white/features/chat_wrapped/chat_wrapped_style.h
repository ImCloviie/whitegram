// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/chat_wrapped/chat_wrapped_card.h"

class QJsonObject;

namespace WhiteFeatures::ChatWrapped {

enum class Theme {
	Violet,
	Crimson,
	Light,
	Mono,
	Avatar,
	Custom,
};

enum class Names {
	Real,
	Hidden,
	Custom,
};

struct Colors {
	uint32 background = 0x0B0912U;
	uint32 accent = 0x9669E1U;
	uint32 text = 0xF4F0FFU;

	friend inline bool operator==(
		const Colors &,
		const Colors &) = default;
};

inline constexpr auto kTitleLimit = 28;
inline constexpr auto kCaptionLimit = 48;
inline constexpr auto kLabelLimit = 20;
inline constexpr auto kPresetNameLimit = 24;
inline constexpr auto kPresetsLimit = 12;
inline constexpr auto kScaleMin = 85;
inline constexpr auto kScaleMax = 115;
inline constexpr auto kMarkScaleMin = 90;
inline constexpr auto kMarkScaleMax = 120;
inline constexpr auto kDimMin = 20;
inline constexpr auto kDimMax = 85;

// Everything the user can tune; kept between runs and in presets.
struct Style {
	Theme theme = Theme::Violet;
	Colors custom;
	Backdrop backdrop = Backdrop::Eye;
	QString picture;
	int dim = 60;
	bool sansNumbers = false;
	int scale = 100;
	std::vector<Slide> order = Look().slides;
	// Bits of 1 << int(Slide) for the slides turned off.
	uint32 slidesOff = 0;
	uint32 blocksOff = 0;
	QString title;
	QString caption;
	Names names = Names::Real;
	QString myLabel;
	QString theirLabel;
	Align mark = Align::Center;
	int markScale = 100;

	friend inline bool operator==(const Style &, const Style &) = default;
};

struct Preset {
	QString name;
	Style style;
};

struct Saved {
	Style last;
	std::vector<Preset> presets;
};

[[nodiscard]] QJsonObject Pack(const Style &style);
// Clamps every value: the file may be edited by hand.
[[nodiscard]] Style Unpack(const QJsonObject &object);

[[nodiscard]] Saved Load(const QString &path);
[[nodiscard]] bool Store(const QString &path, const Saved &saved);

// WCAG contrast ratio of two colors, from 1 to 21.
[[nodiscard]] double Contrast(uint32 a, uint32 b);
// The main hue of a userpic, 0 for a gray one.
[[nodiscard]] uint32 AccentFrom(const QImage &image);

// Colors of a theme, pushed apart where text would be hard to read.
[[nodiscard]] Palette MakePalette(
	const Style &style,
	uint32 avatar,
	bool *corrected = nullptr);

// The style as the renderer takes it; a missing picture becomes solid.
[[nodiscard]] Look MakeLook(
	const Style &style,
	uint32 avatar,
	const QImage &picture,
	const QString &sans);

[[nodiscard]] bool SlideOn(const Style &style, Slide slide);
void SetSlideOn(Style &style, Slide slide, bool on);
[[nodiscard]] bool BlockOn(const Style &style, Block block);
void SetBlockOn(Style &style, Block block, bool on);

} // namespace WhiteFeatures::ChatWrapped
