// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_prefs.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>

#include <algorithm>
#include <cmath>

namespace WhiteFeatures::MiniGames {
namespace {

constexpr auto kMinSide = 240;
constexpr auto kMaxSide = 4000;
constexpr auto kTextContrast = 3.;

[[nodiscard]] QString Key(const char *name) {
	return QString::fromLatin1(name);
}

[[nodiscard]] QColor Rgb(unsigned value) {
	return QColor(
		int((value >> 16) & 0xFF),
		int((value >> 8) & 0xFF),
		int(value & 0xFF));
}

[[nodiscard]] QColor ReadColor(const QJsonValue &value) {
	const auto text = value.toString();
	if (text.size() != 7 || text.at(0) != QChar('#')) {
		return QColor();
	}
	auto ok = false;
	const auto parsed = text.mid(1).toUInt(&ok, 16);
	return ok ? Rgb(parsed) : QColor();
}

[[nodiscard]] QJsonValue WriteColor(QColor color) {
	return color.isValid()
		? QJsonValue(color.name(QColor::HexRgb))
		: QJsonValue(QString());
}

[[nodiscard]] QString ModeName(ViewMode mode) {
	switch (mode) {
	case ViewMode::Side: return Key("side");
	case ViewMode::Float: return Key("float");
	case ViewMode::Full: break;
	}
	return Key("full");
}

[[nodiscard]] QString BackdropName(Backdrop backdrop) {
	switch (backdrop) {
	case Backdrop::Glass: return Key("glass");
	case Backdrop::Custom: return Key("custom");
	case Backdrop::Theme: break;
	}
	return Key("theme");
}

[[nodiscard]] int ReadInt(
		const QJsonObject &data,
		const char *name,
		int fallback,
		int min,
		int max) {
	const auto value = data.value(Key(name));
	return value.isDouble()
		? std::clamp(value.toInt(fallback), min, max)
		: fallback;
}

[[nodiscard]] Look ReadLook(const QJsonObject &data) {
	auto result = Look();
	const auto backdrop = data.value(Key("backdrop")).toString();
	result.bg = ReadColor(data.value(Key("bg")));
	result.backdrop = (backdrop == Key("glass"))
		? Backdrop::Glass
		: (backdrop == Key("custom") && result.bg.isValid())
		? Backdrop::Custom
		: Backdrop::Theme;
	result.glass = ReadInt(
		data,
		"glass",
		result.glass,
		kGlassMin,
		kGlassMax);
	result.accent = ReadColor(data.value(Key("accent")));
	result.light = ReadColor(data.value(Key("light")));
	result.dark = ReadColor(data.value(Key("dark")));
	result.board = ReadInt(data, "board", 0, -1, kBoardPresets - 1);
	if (result.board < 0
		&& (!result.light.isValid() || !result.dark.isValid())) {
		result.board = 0;
	}
	result.flat = data.value(Key("flat")).toBool();
	result.mines = ReadInt(data, "mines", 0, 0, kMinesPresets - 1);
	result.radius = ReadInt(data, "radius", result.radius, 0, kRadiusMax);
	result.columnLeft = data.value(Key("columnLeft")).toBool();
	result.premove = data.value(Key("premove")).toBool(true);
	result.analysis = data.value(Key("analysis")).toBool(true);
	return result;
}

[[nodiscard]] QJsonObject WriteLook(const Look &look) {
	return QJsonObject{
		{ Key("backdrop"), BackdropName(look.backdrop) },
		{ Key("glass"), look.glass },
		{ Key("bg"), WriteColor(look.bg) },
		{ Key("accent"), WriteColor(look.accent) },
		{ Key("board"), look.board },
		{ Key("light"), WriteColor(look.light) },
		{ Key("dark"), WriteColor(look.dark) },
		{ Key("flat"), look.flat },
		{ Key("mines"), look.mines },
		{ Key("radius"), look.radius },
		{ Key("columnLeft"), look.columnLeft },
		{ Key("premove"), look.premove },
		{ Key("analysis"), look.analysis },
	};
}

[[nodiscard]] double Channel(int value) {
	const auto part = value / 255.;
	return (part <= 0.03928)
		? (part / 12.92)
		: std::pow((part + 0.055) / 1.055, 2.4);
}

[[nodiscard]] double Luminance(QColor color) {
	return 0.2126 * Channel(color.red())
		+ 0.7152 * Channel(color.green())
		+ 0.0722 * Channel(color.blue());
}

} // namespace

Leaders ParseLeaders(const QJsonObject &data) {
	const auto row = [](const QJsonValue &value) {
		const auto item = value.toObject();
		const auto id = item.value(Key("userId")).toString();
		const auto name = item.value(Key("name")).toString();
		return LeaderRow{
			.rank = item.value(Key("rank")).toInt(),
			.userId = id.toULongLong(),
			.name = name.simplified(),
			.score = item.value(Key("score")).toInt(),
			.losses = item.value(Key("losses")).toInt(),
		};
	};
	const auto valid = [](const LeaderRow &row) {
		return (row.rank > 0)
			&& row.userId
			&& (row.score > 0)
			&& !row.name.isEmpty();
	};
	auto result = Leaders{
		.board = data.value(Key("board")).toString(),
		.visible = data.value(Key("visible")).toBool(),
	};
	for (const auto &value : data.value(Key("rows")).toArray()) {
		if (const auto parsed = row(value); valid(parsed)) {
			result.rows.push_back(parsed);
		}
	}
	if (const auto me = row(data.value(Key("me"))); valid(me)) {
		result.me = me;
	}
	const auto total = data.value(Key("total")).toInt();
	result.total = std::max(total, int(result.rows.size()));
	return result;
}

Prefs PrefsFromJson(const QByteArray &json) {
	auto result = Prefs();
	const auto data = QJsonDocument::fromJson(json).object();
	const auto mode = data.value(Key("mode")).toString();
	result.mode = (mode == Key("side"))
		? ViewMode::Side
		: (mode == Key("float"))
		? ViewMode::Float
		: ViewMode::Full;
	result.sideWidth = ReadInt(data, "sideWidth", 0, 0, kMaxSide);
	const auto rect = data.value(Key("float")).toArray();
	// An empty rect is "not placed yet", not a 240 pixel window at 0, 0.
	const auto placed = (rect.size() == 4)
		&& (rect.at(2).toInt() > 0)
		&& (rect.at(3).toInt() > 0);
	if (placed) {
		result.floating = QRect(
			std::clamp(rect.at(0).toInt(), 0, kMaxSide),
			std::clamp(rect.at(1).toInt(), 0, kMaxSide),
			std::clamp(rect.at(2).toInt(), kMinSide, kMaxSide),
			std::clamp(rect.at(3).toInt(), kMinSide, kMaxSide));
	}
	const auto level = data.value(Key("minesLevel")).toString();
	if (level == Key("medium") || level == Key("hard")) {
		result.minesLevel = level;
	}
	// A file without the key is of a player who never hid: shown.
	result.leaderboard = data.value(Key("leaderboard")).toBool(true);
	const auto best = data.value(Key("best")).toObject();
	for (const auto name : { "easy", "medium", "hard" }) {
		const auto seconds = best.value(Key(name)).toInt();
		if (seconds > 0) {
			result.best.insert(Key(name), seconds);
		}
	}
	result.look = ReadLook(data.value(Key("look")).toObject());
	return result;
}

QByteArray PrefsToJson(const Prefs &prefs) {
	const auto rect = prefs.floating;
	const auto data = QJsonObject{
		{ Key("mode"), ModeName(prefs.mode) },
		{ Key("sideWidth"), prefs.sideWidth },
		{
			Key("float"),
			QJsonArray{
				rect.x(),
				rect.y(),
				rect.width(),
				rect.height(),
			},
		},
		{ Key("minesLevel"), prefs.minesLevel },
		{ Key("best"), prefs.best },
		{ Key("leaderboard"), prefs.leaderboard },
		{ Key("look"), WriteLook(prefs.look) },
	};
	return QJsonDocument(data).toJson(QJsonDocument::Compact);
}

BoardColors BoardPreset(int index) {
	switch (index) {
	case 1: return { Rgb(0xF0D9B5), Rgb(0xB58863) };
	case 2: return { Rgb(0xEEEED2), Rgb(0x769656) };
	case 3: return { Rgb(0xDEE3E6), Rgb(0x8CA2AD) };
	case 4: return { Rgb(0xE8E8E8), Rgb(0x9A9A9A) };
	}
	return {};
}

MinesColors MinesPreset(int index) {
	if (index == 1) {
		return {
			.tile = Rgb(0xBDBDBD),
			.open = Rgb(0xE4E4E4),
			.ink = Rgb(0x202020),
			.numbers = {
				Rgb(0x0000FF),
				Rgb(0x008000),
				Rgb(0xE00000),
				Rgb(0x000080),
				Rgb(0x800000),
				Rgb(0x007070),
				Rgb(0x000000),
				Rgb(0x707070),
			},
		};
	} else if (index == 2) {
		return {
			.tile = Rgb(0x3A3F4B),
			.open = Rgb(0x1E2128),
			.ink = Rgb(0xEEEEEE),
			.numbers = {
				Rgb(0x4FC3F7),
				Rgb(0x81C784),
				Rgb(0xFF8A65),
				Rgb(0xBA68C8),
				Rgb(0xFFD54F),
				Rgb(0x4DD0E1),
				Rgb(0xFFFFFF),
				Rgb(0xB0BEC5),
			},
		};
	}
	return {};
}

double Contrast(QColor a, QColor b) {
	const auto first = Luminance(a);
	const auto second = Luminance(b);
	return (std::max(first, second) + 0.05)
		/ (std::min(first, second) + 0.05);
}

QColor ReadableOn(QColor bg) {
	// Pure white and black: only they give 4.5 on every middle tone.
	const auto light = Rgb(0xFFFFFF);
	const auto dark = Rgb(0x000000);
	return (Contrast(light, bg) >= Contrast(dark, bg)) ? light : dark;
}

QColor Legible(QColor color, QColor bg) {
	if (Contrast(color, bg) >= kTextContrast) {
		return color;
	}
	const auto text = ReadableOn(bg);
	const auto mixed = QColor(
		(color.red() + 2 * text.red()) / 3,
		(color.green() + 2 * text.green()) / 3,
		(color.blue() + 2 * text.blue()) / 3);
	return (Contrast(mixed, bg) >= kTextContrast) ? mixed : text;
}

Fate FateOfError(const QString &code) {
	if (code == Key("not_found") || code == Key("forbidden")) {
		return Fate::Gone;
	} else if (code == Key("not_active") || code == Key("finished")) {
		return Fate::Refetch;
	}
	return Fate::Keep;
}

bool DeadRoom(const QString &status, bool known) {
	return !known
		|| (status == Key("declined"))
		|| (status == Key("cancelled"))
		|| (status == Key("expired"));
}

QString PollQuery(int version) {
	return (version < 0)
		? QString()
		: QString::fromLatin1("?since=%1").arg(version);
}

Fit FitField(QSize cells, QSize area, int minimum, int maximum) {
	const auto columns = std::max(cells.width(), 1);
	const auto rows = std::max(cells.height(), 1);
	const auto wide = std::max(area.width(), 0);
	const auto tall = std::max(area.height(), 0);
	const auto straight = std::min(wide / columns, tall / rows);
	const auto across = std::min(wide / rows, tall / columns);
	auto result = Fit();
	// The turn is only for a field that is too small as it is.
	result.turned = (straight < minimum) && (across > straight);
	result.cell = std::clamp(
		result.turned ? across : straight,
		minimum,
		std::max(maximum, minimum));
	result.content = QSize(
		result.cell * (result.turned ? rows : columns),
		result.cell * (result.turned ? columns : rows));
	result.reach = QPoint(
		std::max(result.content.width() - wide, 0),
		std::max(result.content.height() - tall, 0));
	return result;
}

} // namespace WhiteFeatures::MiniGames
