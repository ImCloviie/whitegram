/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/features/music/karaoke_style.h"

#include "white/features/music/karaoke_preset.h"

#include "white/white_settings.h"

#include <QtCore/QJsonDocument>

namespace Whitegram::Music {
namespace {

struct State {
	QString raw;
	KaraokeStyle style;
	std::optional<KaraokeStyle> preview;
	bool parsed = false;
	rpl::event_stream<> changes;
};

[[nodiscard]] State &Data() {
	static auto result = State();
	return result;
}

[[nodiscard]] KaraokeStyle Parse(const QString &raw) {
	return ParseKaraokeStyle(QJsonDocument::fromJson(raw.toUtf8()).object());
}

[[nodiscard]] QString Serialize(const KaraokeStyle &style) {
	return QString::fromUtf8(
		QJsonDocument(SerializeKaraokeStyle(style)).toJson(QJsonDocument::Compact));
}

} // namespace

std::vector<QString> IslandOpeningNames(bool ru) {
	const auto name = [&](const char *russian, const char *english) {
		return QString::fromUtf8(ru ? russian : english);
	};
	return {
		name("Пружина", "Spring"),
		name("Плавная", "Smooth"),
		name("Шторка", "Curtain"),
		name("Каскад", "Cascade"),
		name("Желе", "Jelly"),
	};
}

const KaraokeStyle &Style() {
	auto &data = Data();
	if (data.preview) {
		return *data.preview;
	}
	// The settings can be reloaded as a whole, so the stored text is the source of truth.
	const auto &raw = WhiteSettings::getInstance().musicKaraokeStyle();
	const auto same = (data.raw.constData() == raw.constData()) || (data.raw == raw);
	if (!data.parsed || !same) {
		data.raw = raw;
		data.style = Parse(raw);
		data.parsed = true;
	}
	return data.style;
}

void SetStyle(const KaraokeStyle &style) {
	// The argument may be the previewed style itself, which ends here.
	const auto saved = style;
	const auto shown = Style();
	Data().preview = std::nullopt;
	if (!(Style() == saved)) {
		WhiteSettings::getInstance().setMusicKaraokeStyle(Serialize(saved));
	}
	if (!(shown == saved)) {
		Data().changes.fire({});
	}
}

void PreviewStyle(std::optional<KaraokeStyle> style) {
	const auto shown = Style();
	Data().preview = std::move(style);
	if (!(shown == Style())) {
		Data().changes.fire({});
	}
}

rpl::producer<> StyleChanges() {
	return Data().changes.events();
}

} // namespace Whitegram::Music
