// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu_ui_settings.h"

#include <utility>

#include <QtCore/QString>

namespace AyuUiSettings {

QString monoFont;
double wideMultiplier = 1.0;
bool materialSwitches;
int avatarCorners = kMaxAvatarCorners;
TypingAnimation typingAnimation = TypingAnimation::Off;

void setMonoFont(QString newFont) {
	monoFont = std::move(newFont);
}

QString getMonoFont() {
	return monoFont;
}

void setWideMultiplier(double val) {
	wideMultiplier = val;
}

bool isWideMultiplied() {
	return abs(wideMultiplier - 1.0) > 0.01;
}

int getWideMultiplied(int width, double mult) {
	if (!isWideMultiplied()) {
		return width;
	}
	const auto res = width * (wideMultiplier * mult);
	return std::max(width, static_cast<int>(std::round(res)));
}

void setMaterialSwitches(bool val) {
	materialSwitches = val;
}

bool isMaterialSwitches() {
	return materialSwitches;
}

void setAvatarCorners(int val) {
	avatarCorners = val;
}

int getAvatarCorners() {
	return avatarCorners;
}

void setTypingAnimation(TypingAnimation val) {
	typingAnimation = val;
}

TypingAnimation getTypingAnimation() {
	return typingAnimation;
}

namespace {

[[nodiscard]] double EaseOutCubic(double t) {
	const auto inv = 1. - t;
	return 1. - inv * inv * inv;
}

[[nodiscard]] double EaseOutBack(double t) {
	constexpr auto c1 = 1.70158;
	constexpr auto c3 = c1 + 1.;
	const auto x = t - 1.;
	return 1. + c3 * x * x * x + c1 * x * x;
}

} // namespace

int TypingAnimationDuration(TypingAnimation mode) {
	switch (mode) {
	case TypingAnimation::Fade: return 320;
	case TypingAnimation::Rise: return 280;
	case TypingAnimation::Drop: return 280;
	case TypingAnimation::Pop: return 320;
	case TypingAnimation::Glow: return 520;
	case TypingAnimation::Decrypt: return 520;
	case TypingAnimation::DecryptFix: return 400;
	case TypingAnimation::Flash: return 450;
	case TypingAnimation::Strike: return 380;
	case TypingAnimation::Erase: return 140;
	case TypingAnimation::Off: break;
	}
	return 0;
}

TypingAnimationFrame ComputeTypingAnimationFrame(
		TypingAnimation mode,
		double progress) {
	const auto t = std::clamp(progress, 0., 1.);
	const auto eased = EaseOutCubic(t);
	auto result = TypingAnimationFrame();
	switch (mode) {
	case TypingAnimation::Fade:
		result.opacity = t * (2. - t);
		break;
	case TypingAnimation::Rise:
		result.opacity = std::min(1., t * 1.6);
		result.offsetY = (1. - eased) * 0.5;
		break;
	case TypingAnimation::Drop:
		result.opacity = std::min(1., t * 1.6);
		result.offsetY = -(1. - eased) * 0.5;
		break;
	case TypingAnimation::Pop:
		result.opacity = std::min(1., t * 2.5);
		result.scale = 0.35 + 0.65 * EaseOutBack(t);
		break;
	case TypingAnimation::Glow:
		result.opacity = std::min(1., t * 4.);
		result.scale = 1. + 0.12 * (1. - EaseOutCubic(std::min(1., t * 1.5)));
		result.accent = 1. - eased;
		break;
	case TypingAnimation::Flash:
		result.highlight = 1. - eased;
		result.accent = 0.6 * (1. - eased);
		break;
	case TypingAnimation::Strike:
		// Played backwards as a ghost: crossed out first, then dissolves.
		result.strike = std::min(1., (1. - t) * 3.);
		result.opacity = std::min(1., t * 1.5);
		break;
	case TypingAnimation::Erase:
		result.opacity = t;
		break;
	case TypingAnimation::Decrypt:
	case TypingAnimation::DecryptFix: {
		constexpr auto kReveal = 0.6;
		const auto after = std::max(t - kReveal, 0.) / (1. - kReveal);
		result.opacity = std::min(1., t * 6.);
		result.scramble = (t < kReveal);
		result.accent = result.scramble ? 0.85 : 0.85 * (1. - EaseOutCubic(after));
		result.split = result.scramble ? 0.07 : 0.07 * (1. - EaseOutCubic(after));
	} break;
	case TypingAnimation::Off:
		break;
	}
	return result;
}

CorrectionTiming ComputeCorrectionTiming(
		CorrectionAnimation mode,
		int ghostCount) {
	auto result = CorrectionTiming();
	switch (mode) {
	case CorrectionAnimation::Decrypt:
		result.chars = TypingAnimation::DecryptFix;
		result.charStep = 15;
		break;
	case CorrectionAnimation::Flip:
		result.chars = TypingAnimation::Rise;
		result.charStep = 20;
		result.charDelay = 80;
		result.ghosts = TypingAnimation::Drop;
		result.ghostStep = 20;
		break;
	case CorrectionAnimation::Flash:
		result.chars = TypingAnimation::Flash;
		break;
	case CorrectionAnimation::Retype:
		// Whole sequence fits ~450 ms however many letters change.
		result.ghosts = TypingAnimation::Erase;
		result.ghostStep = std::min(40, 120 / std::max(ghostCount, 1));
		result.ghostsFromEnd = true;
		result.chars = TypingAnimation::Pop;
		result.charStep = 40;
		result.charDelay = result.ghostStep * ghostCount + 60;
		break;
	case CorrectionAnimation::Strike:
		result.ghosts = TypingAnimation::Strike;
		result.chars = TypingAnimation::Fade;
		result.charDelay = 120;
		break;
	case CorrectionAnimation::Off:
		break;
	}
	return result;
}

QChar TypingScrambleChar(int seed, double progress) {
	static const auto kGlyphs = QString("#$%&*+<=>?@[]^_{}~/|01AEKMRXZ");
	constexpr auto kSteps = 14; // How many glyphs flicker by during the scramble.
	auto h = std::uint32_t(seed) * 2654435761U
		^ std::uint32_t(std::clamp(progress, 0., 1.) * kSteps) * 40503U;
	h ^= h >> 13;
	h *= 0x5bd1e995U;
	h ^= h >> 15;
	return kGlyphs[int(h % std::uint32_t(kGlyphs.size()))];
}

}
