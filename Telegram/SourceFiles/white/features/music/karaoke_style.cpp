/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/features/music/karaoke_style.h"

#include "white/white_settings.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

namespace Whitegram::Music {
namespace {

struct State {
	QString raw;
	KaraokeStyle style;
	bool parsed = false;
	rpl::event_stream<> changes;
};

[[nodiscard]] State &Data() {
	static auto result = State();
	return result;
}

[[nodiscard]] KaraokeStyle Parse(const QString &raw) {
	auto result = KaraokeStyle();
	const auto json = QJsonDocument::fromJson(raw.toUtf8()).object();
	const auto number = [&](const char *key, int &value, int min, int max) {
		value = std::clamp(json.value(QLatin1String(key)).toInt(value), min, max);
	};
	const auto flag = [&](const char *key, bool &value) {
		value = json.value(QLatin1String(key)).toBool(value);
	};
	number("theme", result.theme, 0, 3);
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
	flag("gpu", result.gpu);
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
	return result;
}

[[nodiscard]] QString Serialize(const KaraokeStyle &style) {
	return QString::fromUtf8(QJsonDocument(QJsonObject{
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
		{ u"gpu"_q, style.gpu },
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
	}).toJson(QJsonDocument::Compact));
}

} // namespace

const KaraokeStyle &Style() {
	auto &data = Data();
	// The settings can be reloaded as a whole, so the stored text is the source of truth.
	const auto &raw = WhiteSettings::getInstance().musicKaraokeStyle();
	if (!data.parsed || data.raw != raw) {
		data.raw = raw;
		data.style = Parse(raw);
		data.parsed = true;
	}
	return data.style;
}

void SetStyle(const KaraokeStyle &style) {
	if (Style() == style) {
		return;
	}
	WhiteSettings::getInstance().setMusicKaraokeStyle(Serialize(style));
	Data().changes.fire({});
}

rpl::producer<> StyleChanges() {
	return Data().changes.events();
}

} // namespace Whitegram::Music
