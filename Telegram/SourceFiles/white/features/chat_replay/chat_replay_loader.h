// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "base/timer.h"
#include "base/weak_ptr.h"
#include "data/data_msg_id.h"
#include "mtproto/sender.h"
#include "white/features/chat_replay/chat_replay_range.h"

class History;
class PeerData;

namespace WhiteFeatures::ChatReplay {

struct RangeProgress {
	int found = 0;
	int wait = 0;
};

// `total` counts every message of the range, 0 when it is unknown.
struct RangeResult {
	std::vector<FullMsgId> ids;
	int total = 0;
	bool cut = false;
	int flood = 0;
	QString error;
};

[[nodiscard]] bool CanLoadRange(not_null<PeerData*> peer);

// Loads a period of a chat or a topic; destroying it cancels requests.
class RangeLoader final : public base::has_weak_ptr {
public:
	RangeLoader(
		not_null<History*> history,
		MsgId rootId,
		Range range,
		int limit,
		Fn<void(RangeProgress)> progress,
		Fn<void(RangeResult)> done);

private:
	struct Count {
		not_null<PeerData*> peer;
		TimeId date = 0;
		int sign = 1;
	};

	void requestPage();
	void requestCounts();
	void requestCount();
	void send(
		not_null<PeerData*> peer,
		PageRequest page,
		Fn<void(const MTPmessages_Messages&)> done);
	void failed(const MTP::Error &error);
	void finish();

	const MsgId _rootId;
	const Range _range;
	const std::vector<not_null<PeerData*>> _peers;
	const Fn<void(RangeProgress)> _progress;
	const Fn<void(RangeResult)> _done;
	Collector _collector;
	MTP::Sender _api;
	base::Timer _retry;
	std::vector<Count> _counts;
	int _countIndex = 0;
	int _total = 0;
	int _flood = 0;
	QString _error;
	bool _counting = false;

};

} // namespace WhiteFeatures::ChatReplay
