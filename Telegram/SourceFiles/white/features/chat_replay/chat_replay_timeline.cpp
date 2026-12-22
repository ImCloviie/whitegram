// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_replay/chat_replay_timeline.h"

#include <algorithm>

namespace WhiteFeatures::ChatReplay {
namespace {

constexpr auto kTypingPerChar = crl::time(40);
constexpr auto kTypingMin = crl::time(450);
constexpr auto kTypingMax = crl::time(1300);
constexpr auto kAppear = crl::time(380);
constexpr auto kEdit = crl::time(1100);
constexpr auto kDelete = crl::time(900);
constexpr auto kChip = crl::time(1300);
constexpr auto kHold = crl::time(1500);
constexpr auto kLongPause = crl::time(30 * 60 * 1000);
constexpr auto kTarget = crl::time(20000);
constexpr auto kMinScale = 0.5;

[[nodiscard]] crl::time PauseFor(crl::time real) {
	return (real < 5000)
		? 250
		: (real < 60000)
		? 450
		: 700;
}

struct Real {
	crl::time at = 0;
	Kind kind = Kind::Appear;
	int message = 0;
	int revision = 0;
};

} // namespace

Timeline Build(const std::vector<Message> &messages, bool history) {
	auto real = std::vector<Real>();
	for (auto i = 0; i != int(messages.size()); ++i) {
		const auto &message = messages[i];
		if (message.texts.empty() || (!history && message.deleted)) {
			continue;
		}
		real.push_back({ message.sent, Kind::Appear, i, 0 });
		if (!history) {
			continue;
		}
		auto last = message.sent;
		for (auto j = 1; j < int(message.texts.size()); ++j) {
			// Clocks of two sources may disagree: keep the order.
			last = std::max(last, message.texts[j].at);
			real.push_back({ last, Kind::Edit, i, j });
		}
		if (message.deleted) {
			real.push_back({
				std::max(last, message.deleted),
				Kind::Delete,
				i,
				0,
			});
		}
	}
	const auto earlier = [](const Real &a, const Real &b) {
		return a.at < b.at;
	};
	std::stable_sort(begin(real), end(real), earlier);

	auto result = Timeline();
	auto &events = result.events;
	auto now = crl::time(0);
	auto previous = std::optional<crl::time>();
	const auto add = [&](Event event) {
		event.at = now;
		now += event.duration;
		events.push_back(event);
	};
	for (const auto &event : real) {
		if (previous) {
			const auto pause = event.at - *previous;
			if (pause >= kLongPause) {
				add({
					.kind = Kind::Gap,
					.duration = kChip,
					.gap = pause,
				});
			} else {
				now += PauseFor(pause);
			}
		}
		previous = event.at;
		const auto &message = messages[event.message];
		switch (event.kind) {
		case Kind::Appear: {
			const auto revision = history
				? 0
				: int(message.texts.size()) - 1;
			const auto length = crl::time(
				message.texts[revision].text.size());
			add({
				.kind = Kind::Typing,
				.duration = std::clamp(
					length * kTypingPerChar,
					kTypingMin,
					kTypingMax),
				.message = event.message,
			});
			add({
				.kind = Kind::Appear,
				.duration = kAppear,
				.message = event.message,
				.revision = revision,
			});
		} break;
		case Kind::Edit:
			add({
				.kind = Kind::Edit,
				.duration = kEdit,
				.message = event.message,
				.revision = event.revision,
			});
			break;
		case Kind::Delete:
			add({
				.kind = Kind::Delete,
				.duration = kDelete,
				.message = event.message,
			});
			break;
		default: break;
		}
	}
	add({ .kind = Kind::Hold, .duration = kHold });

	if (now > kTarget) {
		const auto scale = std::max(
			double(kTarget) / now,
			kMinScale);
		for (auto &event : events) {
			event.at = crl::time(event.at * scale);
			event.duration = crl::time(event.duration * scale);
		}
		now = events.back().at + events.back().duration;
	}
	result.duration = now;
	return result;
}

State StateAt(const Timeline &timeline, crl::time now) {
	auto result = State();
	result.progress = timeline.duration
		? std::clamp(float(now) / timeline.duration, 0.f, 1.f)
		: 1.f;
	const auto find = [&](int message) -> Item* {
		for (auto &item : result.items) {
			if (item.message == message) {
				return &item;
			}
		}
		return nullptr;
	};
	for (const auto &event : timeline.events) {
		if (event.at > now) {
			break;
		}
		const auto passed = float(now - event.at);
		const auto part = event.duration
			? std::clamp(passed / event.duration, 0.f, 1.f)
			: 1.f;
		switch (event.kind) {
		case Kind::Typing:
			if (part < 1.f) {
				result.typing = event.message;
				result.typingProgress = part;
			}
			break;
		case Kind::Appear:
			result.items.push_back({
				.message = event.message,
				.revision = event.revision,
				.appear = part,
			});
			break;
		case Kind::Edit:
			if (const auto item = find(event.message)) {
				item->revision = event.revision;
				item->edit = part;
			}
			break;
		case Kind::Delete:
			if (const auto item = find(event.message)) {
				item->removed = part;
			}
			break;
		case Kind::Gap:
			result.items.push_back({
				.gap = event.gap,
				.appear = part,
			});
			break;
		case Kind::Hold: break;
		}
	}
	return result;
}

} // namespace WhiteFeatures::ChatReplay
