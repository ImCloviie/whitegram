/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QRectF>
#include <QtGui/QColor>

#include <array>
#include <optional>

namespace Whitegram::Music {

// Parts of the karaoke screen the editor can hide, move, resize and fade.
enum class KaraokeElement {
	NowCard,
	PlayerCard,
	LeftWidget,
	RightWidget,
	Lyrics,
	Island,
	StatusBar,
	Toast,
	Weather,
	Flower,
	PulseStrip,
	FactCard,
	TrackBar,
	Heartline,
	ProgressLine,
};
inline constexpr auto kKaraokeElementCount = 15;

// Effects of the karaoke screen that can be switched off, weakened or strengthened.
enum class KaraokeEffect {
	Particles,
	Glow,
	Light,
	MoodTint,
	Arches,
	WordEffects,
	WordGlow,
	WordPop,
	GlassBeat,
	CardMotion,
	SoftFocus,
	Interlude,
	Petals,
	Rays,
	SpeedLines,
	Sparks,
	Cracks,
	Film,
};
inline constexpr auto kKaraokeEffectCount = 18;
inline constexpr auto kKaraokePaperTheme = 4;
// The flower part can show a drawn girl instead.
inline constexpr auto kKaraokeGirlKind = 2;

struct KaraokeElementLook {
	// Place in fractions of the window; empty keeps the automatic layout.
	QRectF rect;
	int opacity = 100;
	// Used by the widget slots, the lyrics and the parts from the weather on; the other parts keep their older switches.
	bool on = true;
	// Parts from the flower on: an invalid colour is the designed white, the kind is 0 for the designed behaviour.
	QColor color;
	int kind = 0;
	// Glass plates, in percent: how much of the scene shows through, how frosted it is, how bright the thin rim is.
	int transparency = 80;
	int frost = 100;
	int edge = 35;

	friend bool operator==(const KaraokeElementLook &, const KaraokeElementLook &) = default;
};

struct KaraokeEffectLook {
	// Particles keep their older switch, this one is used by the rest.
	bool on = true;
	// Percent of the designed strength.
	int strength = 100;

	friend bool operator==(const KaraokeEffectLook &, const KaraokeEffectLook &) = default;
};

// Parts and effects that came after the first editor are off until somebody adds them.
[[nodiscard]] inline std::array<KaraokeElementLook, kKaraokeElementCount> DefaultKaraokeElements() {
	auto result = std::array<KaraokeElementLook, kKaraokeElementCount>();
	for (auto i = int(KaraokeElement::Flower); i != kKaraokeElementCount; ++i) {
		result[i].on = false;
	}
	return result;
}

[[nodiscard]] inline std::array<KaraokeEffectLook, kKaraokeEffectCount> DefaultKaraokeEffects() {
	auto result = std::array<KaraokeEffectLook, kKaraokeEffectCount>();
	for (auto i = int(KaraokeEffect::Petals); i != kKaraokeEffectCount; ++i) {
		result[i].on = false;
	}
	return result;
}

inline constexpr auto kIslandOpenings = 5;
[[nodiscard]] std::vector<QString> IslandOpeningNames(bool ru);

// Look of the karaoke screen and of the music island, kept as one settings value.
struct KaraokeStyle {
	// 0 cover and lyrics mood, 1 cover only, 2 lyrics mood only, 3 own colour, 4 a white screen.
	int theme = 0;
	QColor color = QColor(110, 80, 220);
	// Percent of black over the background.
	int dim = 0;
	// Percent of the background's own saturation.
	int saturation = 100;
	// 0 cards on the left, 1 cards on the right, 2 lyrics only.
	int layout = 0;
	bool cover = true;
	// The "now playing" card as glass instead of the cover art.
	bool coverGlass = false;
	bool player = true;
	bool widgets = true;
	bool pill = true;
	bool statusBar = true;
	bool toasts = true;
	bool particles = true;
	bool centered = false;
	// Who draws the karaoke: 0 the video card when it works, 1 the video card, 2 the processor.
	int render = 0;

	bool refraction = true;
	bool rim = true;
	// Percent of white over the glass.
	int glassTint = 6;
	int glassBlur = 3;
	int glassRadius = 30;

	// Bits of widget groups the user switched off.
	int hiddenGroups = 0;
	// Widget ids pinned to a slot, 0 lets the lyrics choose.
	int leftWidget = 0;
	int rightWidget = 0;
	// Seconds a widget stays while the lyrics ask for nothing.
	int rotation = 5;

	// Percent of the island's designed size.
	int islandScale = 100;
	bool islandGlass = false;
	// Percent of the cover colour over the island glass.
	int islandGlassTint = 45;
	// How the island opens, an index in IslandOpeningNames().
	int islandOpening = 0;
	// The island as its own window over all applications, and the screen it was dropped on.
	bool islandOnTop = false;
	QString islandScreen;

	std::array<KaraokeElementLook, kKaraokeElementCount> elements = DefaultKaraokeElements();
	std::array<KaraokeEffectLook, kKaraokeEffectCount> effects = DefaultKaraokeEffects();
	// Lyrics text colour and font family; invalid or empty keeps the designed look.
	QColor lyricsColor;
	QString lyricsFont;
	// Percent of the designed lyrics size, over the font scale of the settings.
	int lyricsScale = 100;
	// 0 scrolling lines, 1 the sung line alone, word by word.
	int lyricsMode = 0;

	friend bool operator==(const KaraokeStyle &, const KaraokeStyle &) = default;
};

// The part's own switch, and whether it is visible: a layout without cards or a hidden island hides the parts that follow them.
[[nodiscard]] bool ElementOn(const KaraokeStyle &style, KaraokeElement element);
[[nodiscard]] bool ElementShown(const KaraokeStyle &style, KaraokeElement element);
void SetElementOn(KaraokeStyle &style, KaraokeElement element, bool shown);
// Automatic places of the four cards on a 1920x1080 canvas, empty for a hidden one.
[[nodiscard]] std::array<QRectF, 4> KaraokeCardPlaces(const KaraokeStyle &style);
[[nodiscard]] const KaraokeElementLook &ElementLook(const KaraokeStyle &style, KaraokeElement element);
[[nodiscard]] bool EffectOn(const KaraokeStyle &style, KaraokeEffect effect);
void SetEffectOn(KaraokeStyle &style, KaraokeEffect effect, bool on);
// The effect's strength as a factor, 0 while it is off.
[[nodiscard]] double EffectFactor(const KaraokeStyle &style, KaraokeEffect effect);

[[nodiscard]] const KaraokeStyle &Style();
void SetStyle(const KaraokeStyle &style);
// Shows a style without saving it, for a drag in the editor; SetStyle or an empty value ends it.
void PreviewStyle(std::optional<KaraokeStyle> style);
[[nodiscard]] rpl::producer<> StyleChanges();

template <typename Change>
void UpdateStyle(Change &&change) {
	auto style = Style();
	change(style);
	SetStyle(style);
}

} // namespace Whitegram::Music
