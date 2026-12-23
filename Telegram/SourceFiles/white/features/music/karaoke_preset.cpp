/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/features/music/karaoke_preset.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>

#include <algorithm>

namespace Whitegram::Music {
namespace {

constexpr auto kFormat = "whitegram-karaoke-preset";
constexpr auto kMaxPresetBytes = 1024 * 1024;
constexpr auto kMaxNameLength = 64;
constexpr auto kMinRectSide = 0.02;
constexpr auto kMaxElementKind = 15;
// Smallest part a drag leaves, in fractions of the window.
constexpr auto kMinDragWidth = 0.04;
constexpr auto kMinDragHeight = 0.025;

[[nodiscard]] QString Text(const char *ru) {
	return QString::fromUtf8(ru);
}

[[nodiscard]] QRectF ReadRect(const QJsonObject &json) {
	const auto x = json.value(u"x"_q);
	const auto y = json.value(u"y"_q);
	const auto w = json.value(u"w"_q);
	const auto h = json.value(u"h"_q);
	if (!x.isDouble() || !y.isDouble() || !w.isDouble() || !h.isDouble()) {
		return QRectF();
	}
	const auto width = std::clamp(w.toDouble(), kMinRectSide, 1.);
	const auto height = std::clamp(h.toDouble(), kMinRectSide, 1.);
	return QRectF(
		std::clamp(x.toDouble(), 0., 1. - width),
		std::clamp(y.toDouble(), 0., 1. - height),
		width,
		height);
}

[[nodiscard]] bool IsCard(KaraokeElement element) {
	return (element == KaraokeElement::NowCard)
		|| (element == KaraokeElement::PlayerCard)
		|| (element == KaraokeElement::LeftWidget)
		|| (element == KaraokeElement::RightWidget);
}

template <typename Style>
[[nodiscard]] auto &Switch(Style &style, KaraokeElement element) {
	switch (element) {
	case KaraokeElement::NowCard: return style.cover;
	case KaraokeElement::PlayerCard: return style.player;
	case KaraokeElement::Island: return style.pill;
	case KaraokeElement::StatusBar: return style.statusBar;
	case KaraokeElement::Toast: return style.toasts;
	default: return style.elements[int(element)].on;
	}
}

} // namespace

QString KaraokeElementKey(KaraokeElement element) {
	switch (element) {
	case KaraokeElement::NowCard: return u"nowCard"_q;
	case KaraokeElement::PlayerCard: return u"playerCard"_q;
	case KaraokeElement::LeftWidget: return u"leftWidget"_q;
	case KaraokeElement::RightWidget: return u"rightWidget"_q;
	case KaraokeElement::Lyrics: return u"lyrics"_q;
	case KaraokeElement::Island: return u"island"_q;
	case KaraokeElement::StatusBar: return u"statusBar"_q;
	case KaraokeElement::Toast: return u"toast"_q;
	case KaraokeElement::Weather: return u"weather"_q;
	case KaraokeElement::Flower: return u"flower"_q;
	case KaraokeElement::PulseStrip: return u"pulseStrip"_q;
	case KaraokeElement::FactCard: return u"factCard"_q;
	case KaraokeElement::TrackBar: return u"trackBar"_q;
	case KaraokeElement::Heartline: return u"heartline"_q;
	case KaraokeElement::ProgressLine: return u"progressLine"_q;
	}
	return QString();
}

QString KaraokeEffectKey(KaraokeEffect effect) {
	switch (effect) {
	case KaraokeEffect::Particles: return u"particles"_q;
	case KaraokeEffect::Glow: return u"glow"_q;
	case KaraokeEffect::Light: return u"light"_q;
	case KaraokeEffect::MoodTint: return u"moodTint"_q;
	case KaraokeEffect::Arches: return u"arches"_q;
	case KaraokeEffect::WordEffects: return u"wordEffects"_q;
	case KaraokeEffect::WordGlow: return u"wordGlow"_q;
	case KaraokeEffect::WordPop: return u"wordPop"_q;
	case KaraokeEffect::GlassBeat: return u"glassBeat"_q;
	case KaraokeEffect::CardMotion: return u"cardMotion"_q;
	case KaraokeEffect::SoftFocus: return u"softFocus"_q;
	case KaraokeEffect::Interlude: return u"interlude"_q;
	case KaraokeEffect::Petals: return u"petals"_q;
	case KaraokeEffect::Rays: return u"rays"_q;
	case KaraokeEffect::SpeedLines: return u"speedLines"_q;
	case KaraokeEffect::Sparks: return u"sparks"_q;
	case KaraokeEffect::Cracks: return u"cracks"_q;
	case KaraokeEffect::Film: return u"film"_q;
	}
	return QString();
}

bool ElementOn(const KaraokeStyle &style, KaraokeElement element) {
	const auto slot = (element == KaraokeElement::LeftWidget)
		|| (element == KaraokeElement::RightWidget);
	return Switch(style, element) && (!slot || style.widgets);
}

bool ElementShown(const KaraokeStyle &style, KaraokeElement element) {
	const auto placed = !style.elements[int(element)].rect.isEmpty();
	if (!ElementOn(style, element)) {
		return false;
	} else if (IsCard(element)) {
		return placed || (style.layout != 2);
	} else if (element == KaraokeElement::Weather) {
		return placed || style.pill;
	}
	return true;
}

void SetElementOn(KaraokeStyle &style, KaraokeElement element, bool on) {
	const auto left = (element == KaraokeElement::LeftWidget);
	if (on && !style.widgets && (left || element == KaraokeElement::RightWidget)) {
		// The old switch hid both slots, so the other one stays hidden.
		style.widgets = true;
		Switch(style, left ? KaraokeElement::RightWidget : KaraokeElement::LeftWidget) = false;
	}
	Switch(style, element) = on;
}

std::array<QRectF, 4> KaraokeCardPlaces(const KaraokeStyle &style) {
	auto result = std::array<QRectF, 4>();
	const auto place = [&](KaraokeElement element, const QRectF &rect) {
		if (ElementShown(style, element)) {
			result[int(element)] = rect;
		}
	};
	// Cards stack from the top; a hidden one gives its place to the next.
	const auto x = (style.layout == 1) ? 1105. : 100.;
	auto y = 122.;
	place(KaraokeElement::NowCard, QRectF(x, y, 715., 315.));
	y += style.cover ? 335. : 0.;
	place(KaraokeElement::PlayerCard, QRectF(x, y, 715., 197.));
	y += style.player ? 225. : 0.;
	place(KaraokeElement::LeftWidget, QRectF(x, y, 350., 328.));
	place(KaraokeElement::RightWidget, QRectF(x + 366., y, 350., 328.));
	return result;
}

const KaraokeElementLook &ElementLook(const KaraokeStyle &style, KaraokeElement element) {
	return style.elements[int(element)];
}

bool EffectOn(const KaraokeStyle &style, KaraokeEffect effect) {
	return (effect == KaraokeEffect::Particles)
		? style.particles
		: style.effects[int(effect)].on;
}

void SetEffectOn(KaraokeStyle &style, KaraokeEffect effect, bool on) {
	if (effect == KaraokeEffect::Particles) {
		style.particles = on;
	} else {
		style.effects[int(effect)].on = on;
	}
}

double EffectFactor(const KaraokeStyle &style, KaraokeEffect effect) {
	return EffectOn(style, effect)
		? (style.effects[int(effect)].strength / 100.)
		: 0.;
}

KaraokeStyle ParseKaraokeStyle(const QJsonObject &json) {
	auto result = KaraokeStyle();
	const auto number = [&](const char *key, int &value, int min, int max) {
		value = std::clamp(json.value(QLatin1String(key)).toInt(value), min, max);
	};
	const auto flag = [&](const char *key, bool &value) {
		value = json.value(QLatin1String(key)).toBool(value);
	};
	number("theme", result.theme, 0, kKaraokePaperTheme);
	const auto color = QColor(json.value(u"color"_q).toString());
	if (color.isValid()) {
		result.color = color;
	}
	number("dim", result.dim, 0, 80);
	number("saturation", result.saturation, 0, 160);
	number("layout", result.layout, 0, 2);
	flag("cover", result.cover);
	flag("coverGlass", result.coverGlass);
	flag("player", result.player);
	flag("widgets", result.widgets);
	flag("pill", result.pill);
	flag("statusBar", result.statusBar);
	flag("toasts", result.toasts);
	flag("particles", result.particles);
	flag("centered", result.centered);
	// WHY: older builds stored the processor as "render" for everybody by default, so that key says nothing about the user's choice.
	number("renderer", result.render, 0, 2);
	flag("refraction", result.refraction);
	flag("rim", result.rim);
	number("glassTint", result.glassTint, 0, 40);
	number("glassBlur", result.glassBlur, 0, 12);
	number("glassRadius", result.glassRadius, 8, 48);
	number("hiddenGroups", result.hiddenGroups, 0, 0xFFFF);
	number("leftWidget", result.leftWidget, 0, 255);
	number("rightWidget", result.rightWidget, 0, 255);
	number("rotation", result.rotation, 2, 20);
	number("islandScale", result.islandScale, 80, 150);
	flag("islandGlass", result.islandGlass);
	number("islandGlassTint", result.islandGlassTint, 0, 90);
	number("islandOpening", result.islandOpening, 0, kIslandOpenings - 1);
	flag("islandOnTop", result.islandOnTop);
	result.islandScreen = json.value(u"islandScreen"_q).toString();

	const auto elements = json.value(u"elements"_q).toObject();
	for (auto i = 0; i != kKaraokeElementCount; ++i) {
		const auto element = KaraokeElement(i);
		const auto value = elements.value(KaraokeElementKey(element));
		if (!value.isObject()) {
			continue;
		}
		const auto object = value.toObject();
		auto &look = result.elements[i];
		look.rect = ReadRect(object);
		look.opacity = std::clamp(object.value(u"opacity"_q).toInt(look.opacity), 0, 100);
		look.transparency = std::clamp(object.value(u"transparency"_q).toInt(look.transparency), 0, 100);
		look.frost = std::clamp(object.value(u"frost"_q).toInt(look.frost), 0, 100);
		look.edge = std::clamp(object.value(u"edge"_q).toInt(look.edge), 0, 100);
		if (const auto on = object.value(u"on"_q); on.isBool()) {
			Switch(result, element) = on.toBool();
		}
		if (i >= int(KaraokeElement::Flower)) {
			const auto color = QColor(object.value(u"color"_q).toString());
			look.color = color.isValid() ? color : QColor();
			look.kind = std::clamp(object.value(u"kind"_q).toInt(), 0, kMaxElementKind);
		}
	}
	const auto effects = json.value(u"effects"_q).toObject();
	for (auto i = 0; i != kKaraokeEffectCount; ++i) {
		const auto effect = KaraokeEffect(i);
		const auto value = effects.value(KaraokeEffectKey(effect));
		if (!value.isObject()) {
			continue;
		}
		const auto object = value.toObject();
		auto &look = result.effects[i];
		look.strength = std::clamp(object.value(u"strength"_q).toInt(look.strength), 0, 200);
		if (const auto on = object.value(u"on"_q); on.isBool()) {
			SetEffectOn(result, effect, on.toBool());
		}
	}
	const auto lyricsColor = QColor(json.value(u"lyricsColor"_q).toString());
	if (lyricsColor.isValid()) {
		result.lyricsColor = lyricsColor;
	}
	result.lyricsFont = json.value(u"lyricsFont"_q).toString().trimmed().left(kMaxNameLength);
	number("lyricsScale", result.lyricsScale, 50, 200);
	number("lyricsMode", result.lyricsMode, 0, 1);
	return result;
}

QJsonObject SerializeKaraokeStyle(const KaraokeStyle &style) {
	auto elements = QJsonObject();
	for (auto i = 0; i != kKaraokeElementCount; ++i) {
		const auto element = KaraokeElement(i);
		const auto &look = style.elements[i];
		auto object = QJsonObject{
			{ u"on"_q, Switch(style, element) },
			{ u"opacity"_q, look.opacity },
		};
		if (!look.rect.isEmpty()) {
			object.insert(u"x"_q, look.rect.x());
			object.insert(u"y"_q, look.rect.y());
			object.insert(u"w"_q, look.rect.width());
			object.insert(u"h"_q, look.rect.height());
		}
		if (look.color.isValid()) {
			object.insert(u"color"_q, look.color.name());
		}
		if (look.kind) {
			object.insert(u"kind"_q, look.kind);
		}
		const auto designed = KaraokeElementLook();
		if (look.transparency != designed.transparency) {
			object.insert(u"transparency"_q, look.transparency);
		}
		if (look.frost != designed.frost) {
			object.insert(u"frost"_q, look.frost);
		}
		if (look.edge != designed.edge) {
			object.insert(u"edge"_q, look.edge);
		}
		elements.insert(KaraokeElementKey(element), object);
	}
	auto effects = QJsonObject();
	for (auto i = 0; i != kKaraokeEffectCount; ++i) {
		const auto effect = KaraokeEffect(i);
		effects.insert(KaraokeEffectKey(effect), QJsonObject{
			{ u"on"_q, EffectOn(style, effect) },
			{ u"strength"_q, style.effects[i].strength },
		});
	}
	return QJsonObject{
		{ u"theme"_q, style.theme },
		{ u"color"_q, style.color.name() },
		{ u"dim"_q, style.dim },
		{ u"saturation"_q, style.saturation },
		{ u"layout"_q, style.layout },
		{ u"cover"_q, style.cover },
		{ u"coverGlass"_q, style.coverGlass },
		{ u"player"_q, style.player },
		{ u"widgets"_q, style.widgets },
		{ u"pill"_q, style.pill },
		{ u"statusBar"_q, style.statusBar },
		{ u"toasts"_q, style.toasts },
		{ u"particles"_q, style.particles },
		{ u"centered"_q, style.centered },
		{ u"renderer"_q, style.render },
		{ u"refraction"_q, style.refraction },
		{ u"rim"_q, style.rim },
		{ u"glassTint"_q, style.glassTint },
		{ u"glassBlur"_q, style.glassBlur },
		{ u"glassRadius"_q, style.glassRadius },
		{ u"hiddenGroups"_q, style.hiddenGroups },
		{ u"leftWidget"_q, style.leftWidget },
		{ u"rightWidget"_q, style.rightWidget },
		{ u"rotation"_q, style.rotation },
		{ u"islandScale"_q, style.islandScale },
		{ u"islandGlass"_q, style.islandGlass },
		{ u"islandGlassTint"_q, style.islandGlassTint },
		{ u"islandOpening"_q, style.islandOpening },
		{ u"islandOnTop"_q, style.islandOnTop },
		{ u"islandScreen"_q, style.islandScreen },
		{ u"elements"_q, elements },
		{ u"effects"_q, effects },
		{ u"lyricsColor"_q, style.lyricsColor.isValid() ? style.lyricsColor.name() : QString() },
		{ u"lyricsFont"_q, style.lyricsFont },
		{ u"lyricsScale"_q, style.lyricsScale },
		{ u"lyricsMode"_q, style.lyricsMode },
	};
}

std::optional<KaraokePreset> ReadKaraokePreset(const QByteArray &data, QString *error) {
	const auto fail = [&](const char *reason) {
		if (error) {
			*error = Text(reason);
		}
		return std::optional<KaraokePreset>();
	};
	if (data.size() > kMaxPresetBytes) {
		return fail("Файл слишком большой для пресета.");
	}
	auto parse = QJsonParseError();
	const auto document = QJsonDocument::fromJson(data, &parse);
	if (parse.error != QJsonParseError::NoError || !document.isObject()) {
		return fail("Файл повреждён или это не пресет караоке.");
	}
	const auto json = document.object();
	if (json.value(u"format"_q).toString() != QLatin1String(kFormat)) {
		return fail("Это не пресет караоке Whitegram.");
	}
	const auto version = json.value(u"version"_q).toInt(0);
	if (version < 1) {
		return fail("В пресете нет версии формата.");
	} else if (version > kKaraokePresetVersion) {
		return fail("Пресет сделан в более новой версии Whitegram.");
	}
	const auto look = json.value(u"look"_q);
	if (!look.isObject()) {
		return fail("В пресете нет описания вида.");
	}
	auto name = json.value(u"name"_q).toString().simplified().left(kMaxNameLength);
	if (name.isEmpty()) {
		name = Text("Без названия");
	}
	return KaraokePreset{
		.name = std::move(name),
		.style = ParseKaraokeStyle(look.toObject()),
	};
}

QByteArray WriteKaraokePreset(const KaraokePreset &preset) {
	return QJsonDocument(QJsonObject{
		{ u"format"_q, QLatin1String(kFormat) },
		{ u"version"_q, kKaraokePresetVersion },
		{ u"name"_q, preset.name },
		{ u"look"_q, SerializeKaraokeStyle(preset.style) },
	}).toJson(QJsonDocument::Indented);
}

KaraokeStyle AppliedKaraokePreset(const KaraokeStyle &current, const KaraokeStyle &preset) {
	auto result = preset;
	result.render = current.render;
	result.islandScale = current.islandScale;
	result.islandGlass = current.islandGlass;
	result.islandGlassTint = current.islandGlassTint;
	result.islandOpening = current.islandOpening;
	result.islandOnTop = current.islandOnTop;
	result.islandScreen = current.islandScreen;
	return result;
}

QRectF DragKaraokePart(
		const QRectF &was,
		int edges,
		QPointF shift,
		QSizeF window,
		bool keepRatio) {
	const auto w = window.width();
	const auto h = window.height();
	if (!edges) {
		return QRectF(
			std::clamp(was.x() + shift.x(), 0., std::max(w - was.width(), 0.)),
			std::clamp(was.y() + shift.y(), 0., std::max(h - was.height(), 0.)),
			was.width(),
			was.height());
	}
	const auto left = (edges & kKaraokeEdgeLeft) != 0;
	const auto top = (edges & kKaraokeEdgeTop) != 0;
	const auto minWidth = w * kMinDragWidth;
	const auto minHeight = h * kMinDragHeight;
	const auto maxWidth = left ? was.right() : (w - was.left());
	const auto maxHeight = top ? was.bottom() : (h - was.top());
	const auto horizontal = left || (edges & kKaraokeEdgeRight);
	const auto vertical = top || (edges & kKaraokeEdgeBottom);
	auto width = was.width() + (!horizontal ? 0. : left ? -shift.x() : shift.x());
	auto height = was.height() + (!vertical ? 0. : top ? -shift.y() : shift.y());
	if (keepRatio) {
		const auto max = std::min(maxWidth / was.width(), maxHeight / was.height());
		const auto min = std::max(minWidth / was.width(), minHeight / was.height());
		const auto scale = std::clamp(
			std::max(width / was.width(), height / was.height()),
			std::min(min, max),
			max);
		width = was.width() * scale;
		height = was.height() * scale;
	} else {
		width = std::clamp(width, std::min(minWidth, maxWidth), maxWidth);
		height = std::clamp(height, std::min(minHeight, maxHeight), maxHeight);
	}
	return QRectF(
		left ? (was.right() - width) : was.left(),
		top ? (was.bottom() - height) : was.top(),
		width,
		height);
}

std::optional<KaraokePreset> LoadKaraokePreset(const QString &path, QString *error) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		if (error) {
			*error = Text("Не удалось открыть файл.");
		}
		return std::nullopt;
	}
	return ReadKaraokePreset(file.read(kMaxPresetBytes + 1), error);
}

std::vector<KaraokePresetFile> LoadKaraokePresets(const QString &folder) {
	auto result = std::vector<KaraokePresetFile>();
	const auto files = QDir(folder).entryInfoList({ u"*.json"_q }, QDir::Files);
	for (const auto &info : files) {
		if (auto preset = LoadKaraokePreset(info.absoluteFilePath())) {
			result.push_back({ info.absoluteFilePath(), std::move(*preset) });
		}
	}
	std::stable_sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
		return a.preset.name.compare(b.preset.name, Qt::CaseInsensitive) < 0;
	});
	return result;
}

QString SaveKaraokePreset(const QString &folder, const KaraokePreset &preset, QString path) {
	if (path.isEmpty()) {
		const auto directory = QDir(folder);
		if (!directory.mkpath(u"."_q)) {
			return QString();
		}
		auto index = 1;
		do {
			path = directory.absoluteFilePath(u"preset-%1.json"_q.arg(index++));
		} while (QFile::exists(path));
	}
	auto file = QSaveFile(path);
	const auto data = WriteKaraokePreset(preset);
	return (file.open(QIODevice::WriteOnly)
		&& file.write(data) == data.size()
		&& file.commit()) ? path : QString();
}

std::vector<KaraokePreset> BuiltinKaraokePresets() {
	using Element = KaraokeElement;
	using Effect = KaraokeEffect;
	const auto strength = [](KaraokeStyle &style, Effect effect, int value) {
		style.effects[int(effect)].strength = value;
	};
	auto result = std::vector<KaraokePreset>();
	result.push_back({ Text("Стандартный"), KaraokeStyle() });

	auto text = KaraokeStyle();
	text.layout = 2;
	text.centered = true;
	text.dim = 20;
	text.statusBar = false;
	text.toasts = false;
	text.particles = false;
	strength(text, Effect::Glow, 60);
	strength(text, Effect::Light, 70);
	strength(text, Effect::WordPop, 70);
	result.push_back({ Text("Только текст"), text });

	auto club = KaraokeStyle();
	club.layout = 1;
	club.coverGlass = true;
	club.saturation = 140;
	strength(club, Effect::Particles, 180);
	strength(club, Effect::Glow, 160);
	strength(club, Effect::Light, 150);
	strength(club, Effect::WordGlow, 150);
	strength(club, Effect::WordPop, 160);
	strength(club, Effect::GlassBeat, 170);
	result.push_back({ Text("Клуб"), club });

	auto cinema = KaraokeStyle();
	cinema.theme = 3;
	cinema.color = QColor(30, 30, 36);
	cinema.dim = 45;
	cinema.saturation = 60;
	cinema.player = false;
	cinema.widgets = false;
	cinema.statusBar = false;
	cinema.toasts = false;
	cinema.particles = false;
	cinema.centered = true;
	cinema.lyricsColor = QColor(242, 230, 200);
	cinema.lyricsFont = u"Georgia"_q;
	cinema.elements[int(Element::NowCard)].rect = QRectF(0.03, 0.05, 0.2, 0.157);
	cinema.elements[int(Element::NowCard)].opacity = 85;
	cinema.elements[int(Element::Lyrics)].rect = QRectF(0.1, 0.5, 0.8, 0.5);
	strength(cinema, Effect::Glow, 40);
	strength(cinema, Effect::Light, 50);
	SetEffectOn(cinema, Effect::WordPop, false);
	SetEffectOn(cinema, Effect::Arches, false);
	result.push_back({ Text("Кино"), cinema });

	// After the owner's video: a grey scene, a flower that loses petals with the track, words one by one.
	auto flower = KaraokeStyle();
	flower.theme = 1;
	flower.saturation = 0;
	flower.dim = 62;
	flower.cover = false;
	flower.player = false;
	flower.widgets = false;
	flower.pill = false;
	flower.statusBar = false;
	flower.particles = false;
	flower.glassTint = 0;
	flower.glassRadius = 28;
	flower.lyricsMode = 1;
	const auto part = [&](Element element, QRectF rect) {
		SetElementOn(flower, element, true);
		flower.elements[int(element)].rect = rect;
	};
	part(Element::Lyrics, QRectF(0.074, 0.3, 0.56, 0.34));
	part(Element::Toast, QRectF(0.329, 0.042, 0.342, 0.104));
	part(Element::Flower, QRectF());
	part(Element::PulseStrip, QRectF());
	part(Element::FactCard, QRectF());
	part(Element::TrackBar, QRectF());
	part(Element::Heartline, QRectF());
	part(Element::ProgressLine, QRectF());
	for (const auto effect : {
			Effect::MoodTint,
			Effect::Arches,
			Effect::Glow,
			Effect::GlassBeat }) {
		SetEffectOn(flower, effect, false);
	}
	for (const auto effect : {
			Effect::Petals,
			Effect::Rays,
			Effect::SpeedLines,
			Effect::Sparks,
			Effect::Cracks,
			Effect::Film }) {
		SetEffectOn(flower, effect, true);
	}
	strength(flower, Effect::Light, 60);
	result.push_back({ Text("Цветок"), flower });

	// After the owner's video: black words come into focus one by one on a white screen, ink drops smear with the beat.
	auto paper = KaraokeStyle();
	paper.theme = kKaraokePaperTheme;
	paper.cover = false;
	paper.player = false;
	paper.widgets = false;
	paper.pill = false;
	paper.statusBar = false;
	paper.toasts = false;
	paper.centered = true;
	paper.lyricsMode = 1;
	paper.lyricsColor = QColor(12, 12, 14);
	paper.lyricsScale = 115;
	paper.elements[int(Element::Lyrics)].rect = QRectF(0.045, 0.24, 0.565, 0.48);
	for (auto &look : paper.elements) {
		// White text of a card needs a darker plate here.
		look.transparency = 25;
	}
	auto &girl = paper.elements[int(Element::Flower)];
	girl.on = true;
	girl.kind = kKaraokeGirlKind;
	girl.rect = QRectF(0.591, 0., 0.3672, 1.);
	result.push_back({ Text("Белый экран"), paper });
	return result;
}

} // namespace Whitegram::Music
