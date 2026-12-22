/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "data/data_audio_msg_id.h"

namespace Whitegram::Music {

// Volume of voice and round video messages, kept apart from the music; safe on any thread.
[[nodiscard]] float64 VoiceVolume();
[[nodiscard]] rpl::producer<> VoiceVolumeChanges();

// Reads the saved value once; the first run starts from the music volume.
void LoadVoiceVolume();

// The volume of the player of this type: voice messages have their own, the rest share the music one.
[[nodiscard]] float64 PlayerVolume(AudioMsgId::Type type);
[[nodiscard]] float64 RememberedPlayerVolume(AudioMsgId::Type type);
void SetPlayerVolume(AudioMsgId::Type type, float64 volume);
void RememberPlayerVolume(AudioMsgId::Type type, float64 volume);
[[nodiscard]] rpl::producer<> PlayerVolumeChanges();

// The volume after the mouse wheel turned by this angle delta over a volume bar.
[[nodiscard]] float64 VolumeAfterWheel(float64 volume, int delta);

} // namespace Whitegram::Music
