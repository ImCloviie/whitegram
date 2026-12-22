// This file is part of Whitegram for Desktop.
#pragma once

class HistoryItem;

namespace Main {
class Session;
} // namespace Main

namespace WhiteFeatures::VoiceTranscribe {

enum class ModelState {
	Missing,
	Downloading,
	Ready,
	Failed,
};

[[nodiscard]] bool Available();
[[nodiscard]] bool Local();

bool Request(not_null<HistoryItem*> item);
void Cancel(not_null<HistoryItem*> item);
void ButtonShown(not_null<HistoryItem*> item);

[[nodiscard]] TextWithEntities LocalMark();
[[nodiscard]] float64 TextOpacity(not_null<HistoryItem*> item);

[[nodiscard]] int CachedCount(not_null<Main::Session*> session);
void ClearCache(not_null<Main::Session*> session);

[[nodiscard]] rpl::producer<ModelState> ModelStateValue();
[[nodiscard]] rpl::producer<int> DownloadPercentValue();
void RefreshModelState();
void ToggleModelDownload();

} // namespace WhiteFeatures::VoiceTranscribe
