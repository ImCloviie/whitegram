// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/chat_replay/chat_replay_timeline.h"

class History;
class HistoryItem;

namespace Data {
class ForumTopic;
} // namespace Data

namespace WhiteFeatures::ChatReplay {

struct Source {
	std::vector<Message> messages;
	bool cut = false;
	bool theirHistory = false;
	bool anyHistory = false;
};

// Loaded messages only; `cut` tells that newer ones were not loaded.
[[nodiscard]] Source CollectFrom(not_null<HistoryItem*> from, int limit);
[[nodiscard]] Source CollectLast(not_null<History*> history, int limit);
[[nodiscard]] Source CollectItems(
	std::vector<not_null<HistoryItem*>> items);

// Messages of a period loaded from the server, with deleted ones there.
[[nodiscard]] Source CollectRange(
	std::vector<not_null<HistoryItem*>> items);

// A forum topic keeps its messages in its replies list, not in blocks.
void CollectTopic(
	not_null<Data::ForumTopic*> topic,
	HistoryItem *from,
	int limit,
	rpl::lifetime &lifetime,
	Fn<void(Source)> done);

} // namespace WhiteFeatures::ChatReplay
