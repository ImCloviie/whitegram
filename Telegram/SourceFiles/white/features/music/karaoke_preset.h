/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "white/features/music/karaoke_style.h"

#include <QtCore/QJsonObject>

#include <optional>
#include <vector>

namespace Whitegram::Music {

// A karaoke look saved as a file: a name and the whole style, drawing stays in the client.
struct KaraokePreset {
	QString name;
	KaraokeStyle style;
};

inline constexpr auto kKaraokePresetVersion = 1;

// The style as the settings and preset files keep it; unknown keys are ignored, values are clamped.
[[nodiscard]] KaraokeStyle ParseKaraokeStyle(const QJsonObject &json);
[[nodiscard]] QJsonObject SerializeKaraokeStyle(const KaraokeStyle &style);

// Null with a reason in error for a broken file, another format or a newer version.
[[nodiscard]] std::optional<KaraokePreset> ReadKaraokePreset(
	const QByteArray &data,
	QString *error = nullptr);
[[nodiscard]] QByteArray WriteKaraokePreset(const KaraokePreset &preset);

// The preset's look over the current style; the render choice and the island of the main window stay as they are.
[[nodiscard]] KaraokeStyle AppliedKaraokePreset(
	const KaraokeStyle &current,
	const KaraokeStyle &preset);

[[nodiscard]] QString KaraokeElementKey(KaraokeElement element);
[[nodiscard]] QString KaraokeEffectKey(KaraokeEffect effect);

[[nodiscard]] std::vector<KaraokePreset> BuiltinKaraokePresets();

// Edges of a part that follow the mouse in the editor, none moves the whole part.
inline constexpr auto kKaraokeEdgeLeft = 1;
inline constexpr auto kKaraokeEdgeTop = 2;
inline constexpr auto kKaraokeEdgeRight = 4;
inline constexpr auto kKaraokeEdgeBottom = 8;

// The part after a drag: inside the window, not too small, the edges that were not taken stay.
[[nodiscard]] QRectF DragKaraokePart(
	const QRectF &was,
	int edges,
	QPointF shift,
	QSizeF window,
	bool keepRatio);

// The user's own presets, one file each.
struct KaraokePresetFile {
	QString path;
	KaraokePreset preset;
};

[[nodiscard]] std::optional<KaraokePreset> LoadKaraokePreset(
	const QString &path,
	QString *error = nullptr);
[[nodiscard]] std::vector<KaraokePresetFile> LoadKaraokePresets(const QString &folder);
// Makes a new file when the path is empty; returns the path, empty on a failure.
QString SaveKaraokePreset(
	const QString &folder,
	const KaraokePreset &preset,
	QString path = QString());

} // namespace Whitegram::Music
