// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "rpl/producer.h"

namespace WhiteFeatures::ConnectionBypass {

enum class State {
	Direct, // Connected without bypass.
	Searching,
	Active, // Connected through bypass.
	Failed, // Neither way works.
};

void init();
void reevaluate(bool forceRestart = false, bool userInitiated = false);
void shutdown();

[[nodiscard]] bool modeSwitchLocked();
[[nodiscard]] rpl::producer<bool> modeSwitchLockedValue();
[[nodiscard]] rpl::producer<State> stateValue();

} // namespace AyuFeatures::ConnectionBypass
