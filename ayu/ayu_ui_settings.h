// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <QtCore/QChar>

namespace AyuUiSettings {

inline constexpr int kMaxAvatarCorners = 23;

void setMonoFont(QString newFont);
QString getMonoFont();

void setWideMultiplier(double val);

bool isWideMultiplied();
int getWideMultiplied(int width, double mult);

void setMaterialSwitches(bool val);
bool isMaterialSwitches();

void setAvatarCorners(int val);
int getAvatarCorners();

enum class TypingAnimation {
	Off = 0,
	Fade = 1,
	Rise = 2,
	Drop = 3,
	Pop = 4,
	Glow = 5,
	Decrypt = 6,

	// Correction-only modes, not offered for typing.
	DecryptFix = 7,
	Flash = 8,
	Strike = 9,
	Erase = 10,
};
inline constexpr int kTypingAnimationMax = 6;

void setTypingAnimation(TypingAnimation val);
TypingAnimation getTypingAnimation();

struct TypingAnimationFrame {
	double opacity = 1.;
	double offsetY = 0.; // In line heights, positive is down.
	double scale = 1.;
	double accent = 0.; // 1. is the accent color, 0. is the text color.
	bool scramble = false; // Draw a random glyph instead of the real one.
	double split = 0.; // Color fringe offset, in line heights.
	double highlight = 0.; // Accent background behind the glyph.
	double strike = 0.; // Part of the glyph width crossed out.
};

// Whitegram: how an autocorrected word changes in the input field.
enum class CorrectionAnimation {
	Off = 0,
	Decrypt = 1,
	Flip = 2,
	Flash = 3,
	Retype = 4,
	Strike = 5,
};
inline constexpr int kCorrectionAnimationMax = 5;

// New letters appear with `chars`, replaced ones leave as `ghosts` played back.
struct CorrectionTiming {
	TypingAnimation chars = TypingAnimation::Off;
	TypingAnimation ghosts = TypingAnimation::Off;
	int charStep = 0;
	int charDelay = 0;
	int ghostStep = 0;
	bool ghostsFromEnd = false;
};
[[nodiscard]] CorrectionTiming ComputeCorrectionTiming(
	CorrectionAnimation mode,
	int ghostCount);

// Stable "random" glyph for a scrambled character at a moment in time.
[[nodiscard]] QChar TypingScrambleChar(int seed, double progress);

[[nodiscard]] int TypingAnimationDuration(TypingAnimation mode);
[[nodiscard]] TypingAnimationFrame ComputeTypingAnimationFrame(
	TypingAnimation mode,
	double progress);

}
