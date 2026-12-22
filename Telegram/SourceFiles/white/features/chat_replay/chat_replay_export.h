// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

namespace WhiteFeatures::ChatReplay {

struct EncodeArgs {
	QString path;
	QSize size;
	int fps = 30;
	crl::time duration = 0;
	Fn<void(QImage &frame, crl::time now)> paint;
	Fn<bool(float progress)> progress;
	// Interleaved stereo; the video is silent without it.
	std::vector<int16> sound;
	int soundRate = 0;
};

struct Encoded {
	bool done = false;
	bool cancelled = false;
	QString error;
};

// Blocking, for a worker thread; a cancelled or failed file is removed.
[[nodiscard]] Encoded Encode(const EncodeArgs &args);

} // namespace WhiteFeatures::ChatReplay
