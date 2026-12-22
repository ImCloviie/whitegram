/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/features/music/voice_volume.h"

#include "base/call_delayed.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "media/audio/media_audio.h"
#include "settings.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtGui/QWheelEvent>

#include <atomic>

namespace Whitegram::Music {
namespace {

constexpr auto kSaveDelay = crl::time(500);

struct State {
	std::atomic<float64> volume = Core::Settings::kDefaultVolume;
	float64 remembered = Core::Settings::kDefaultVolume;
	bool loaded = false;
	bool saving = false;
	rpl::event_stream<> changes;
};

[[nodiscard]] State &Data() {
	static auto result = State();
	return result;
}

[[nodiscard]] QString Path() {
	return cWorkingDir() + u"tdata/voice_volume.json"_q;
}

void Save() {
	auto &data = Data();
	data.saving = false;
	auto file = QSaveFile(Path());
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	file.write(QJsonDocument(QJsonObject{
		{ u"volume"_q, data.volume.load() },
		{ u"remembered"_q, data.remembered },
	}).toJson(QJsonDocument::Compact));
	file.commit();
}

void SaveDelayed() {
	auto &data = Data();
	if (!data.saving) {
		data.saving = true;
		base::call_delayed(kSaveDelay, Save);
	}
}

} // namespace

float64 VoiceVolume() {
	return Data().volume.load();
}

rpl::producer<> VoiceVolumeChanges() {
	return Data().changes.events();
}

void LoadVoiceVolume() {
	auto &data = Data();
	if (data.loaded) {
		return;
	}
	data.loaded = true;
	const auto &settings = Core::App().settings();
	auto file = QFile(Path());
	const auto saved = file.open(QIODevice::ReadOnly)
		? QJsonDocument::fromJson(file.readAll()).object()
		: QJsonObject();
	const auto read = [&](const QString &key, float64 fallback) {
		return std::clamp(saved.value(key).toDouble(fallback), 0., 1.);
	};
	data.volume = read(u"volume"_q, settings.songVolume());
	data.remembered = read(u"remembered"_q, settings.rememberedSongVolume());
	if (saved.isEmpty()) {
		SaveDelayed();
	}
}

float64 PlayerVolume(AudioMsgId::Type type) {
	if (type != AudioMsgId::Type::Voice) {
		return Core::App().settings().songVolume();
	}
	LoadVoiceVolume();
	return VoiceVolume();
}

float64 RememberedPlayerVolume(AudioMsgId::Type type) {
	if (type != AudioMsgId::Type::Voice) {
		return Core::App().settings().rememberedSongVolume();
	}
	LoadVoiceVolume();
	return Data().remembered;
}

void SetPlayerVolume(AudioMsgId::Type type, float64 volume) {
	if (volume == PlayerVolume(type)) {
		return;
	} else if (type != AudioMsgId::Type::Voice) {
		Media::Player::mixer()->setSongVolume(volume);
		Core::App().settings().setSongVolume(volume);
		return;
	}
	Data().volume = volume;
	Data().changes.fire({});
	SaveDelayed();
}

void RememberPlayerVolume(AudioMsgId::Type type, float64 volume) {
	if (type != AudioMsgId::Type::Voice) {
		Core::App().settings().setRememberedSongVolume(volume);
		return;
	}
	LoadVoiceVolume();
	if (Data().remembered != volume) {
		Data().remembered = volume;
		SaveDelayed();
	}
}

rpl::producer<> PlayerVolumeChanges() {
	return rpl::merge(
		Core::App().settings().songVolumeChanges() | rpl::to_empty,
		VoiceVolumeChanges());
}

float64 VolumeAfterWheel(float64 volume, int delta) {
	constexpr auto kStep = 0.05;
	const auto result = std::clamp(
		volume + kStep * delta / float64(QWheelEvent::DefaultDeltasPerStep),
		0.,
		1.);
	// WHY: rounding leaves a trace above zero, and the mute button would then restore silence.
	return (result < 0.005) ? 0. : result;
}

} // namespace Whitegram::Music
