// This file is part of Whitegram for Desktop.
#pragma once

namespace WhiteFeatures::LiveTranscribe {

struct Language {
	QString code;
	QString name;
	QString pack;
};

struct Text {
	QString committed;
	QString pending;
};

enum class ModelState {
	Missing,
	Downloading,
	Ready,
	Failed,
};

// False when the build has no tinyasr (cargo was missing at configure time).
[[nodiscard]] bool Available();
[[nodiscard]] const std::vector<Language> &Languages();

// State of the model files for the language chosen in the settings.
[[nodiscard]] rpl::producer<ModelState> ModelStateValue();
// 0..100 while downloading.
[[nodiscard]] rpl::producer<int> DownloadPercentValue();
void RefreshModelState();
void DownloadModel();
// What the bubble says while the feature is on but the model is not there; empty otherwise.
[[nodiscard]] QString ModelHint();
[[nodiscard]] rpl::producer<QString> ModelHintValue();

// Main thread. Start does nothing when the feature is off or the model is missing.
void Start();
void Stop();
[[nodiscard]] rpl::producer<Text> Updates();

// Any thread: mono 16-bit samples from the recorder.
void Feed(const short *samples, int count, int frequency);

} // namespace WhiteFeatures::LiveTranscribe
