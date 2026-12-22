// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/mini_games/chess_edit_plan.h"

namespace WhiteFeatures::MiniGames::Chess {

inline constexpr auto kSoundRate = 44100;

// Interleaved stereo.
struct EditSound {
	std::vector<int16_t> samples;
	int rate = kSoundRate;
};

// When every beat of the music sounds, in milliseconds of the video.
class EditBeats {
public:
	EditBeats() = default;
	explicit EditBeats(double period);
	EditBeats(std::vector<double> times, double period);

	[[nodiscard]] double period() const;
	[[nodiscard]] double timeOf(double beat) const;
	[[nodiscard]] double beatAt(double time) const;

private:
	std::vector<double> _times;
	double _period = 500.;

};

// A track of the user: the video starts at one of its beats.
struct EditMusic {
	EditSound sound;
	std::vector<int64_t> beats;
	double bpm = 0.;
	// The loudest part of the song, zero if there is none.
	int64_t chorus = 0;
};

// The bright video is faster, as its reference.
[[nodiscard]] EditBeats OwnBeats(bool bright);
// Beats of a comfortable tempo: a too fast or slow grid is regrouped.
[[nodiscard]] EditBeats MusicBeats(const EditMusic &music, int64_t from);
// Where to start the song for its loud part to begin with the first accent.
[[nodiscard]] int64_t MusicStart(const EditMusic &music, double dropBeat);

// The own music is written for the game: every hit is a move.
[[nodiscard]] EditSound ComposeEdit(const EditPlan &plan, bool bright);
[[nodiscard]] EditSound CutMusic(
	const EditMusic &music,
	int64_t from,
	double length);

} // namespace WhiteFeatures::MiniGames::Chess
