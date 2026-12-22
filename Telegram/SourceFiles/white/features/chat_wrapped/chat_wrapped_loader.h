// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "base/timer.h"
#include "base/weak_ptr.h"
#include "white/features/chat_wrapped/chat_wrapped_stats.h"

class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace WhiteFeatures::ChatWrapped {

// More than this is not read: about 2000 requests of 100 messages.
inline constexpr auto kMessagesLimit = 200000;

[[nodiscard]] bool Available(not_null<PeerData*> peer);

struct Progress {
	int loaded = 0;
	// Messages in the whole chat, as the server reports them.
	int total = 0;
	QDate reached;
	int wait = 0;
};

struct Loaded {
	Result stats;
	bool truncated = false;
};

// Reads the history page by page; only the counts are kept.
class Loader final {
public:
	Loader(
		not_null<PeerData*> peer,
		TimeId since,
		Fn<void(Progress)> progress,
		Fn<void(Loaded)> done,
		Fn<void(QString)> failed);
	~Loader();

private:
	void requestStart();
	void request();
	void apply(const MTPmessages_Messages &result);
	void add(const MTPDmessage &data);
	void next();
	void finish();
	void report();

	const not_null<Main::Session*> _session;
	// The box may outlive the session when the account is switched.
	const base::weak_ptr<Main::Session> _alive;
	const TimeId _since = 0;
	const Fn<void(Progress)> _progress;
	const Fn<void(Loaded)> _done;
	const Fn<void(QString)> _failed;
	std::vector<not_null<PeerData*>> _peers;
	Collector _collector;
	base::Timer _waitTimer;
	base::Timer _tickTimer;
	mtpRequestId _requestId = 0;
	MsgId _offset = 0;
	int _total = 0;
	TimeId _reached = 0;
	crl::time _waitTill = 0;
	bool _truncated = false;

};

} // namespace WhiteFeatures::ChatWrapped
