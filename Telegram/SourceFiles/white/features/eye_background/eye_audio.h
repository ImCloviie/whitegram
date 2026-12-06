// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

namespace WhiteFeatures::EyeBackground {

// All values are 0..1, relative to the loudest recent sound.
struct Sound {
	float level = 0.;
	float bass = 0.;
	float mid = 0.;
	float high = 0.;
	bool beat = false;
};

// Levels of what the default output plays; samples are not kept or sent.
class Levels final {
public:
	Levels();
	~Levels();

	// Turns the samples played since the last call into levels.
	[[nodiscard]] Sound read();

private:
	struct Private;
	const std::unique_ptr<Private> _private;

};

} // namespace WhiteFeatures::EyeBackground
