// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_replay/chat_replay_loader.h"

#include "base/unixtime.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_types.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"

namespace WhiteFeatures::ChatReplay {
namespace {

constexpr auto kPage = 100;
constexpr auto kMaxPages = 30;
constexpr auto kFloodPatience = 10;

struct Parsed {
	std::vector<PageMessage> page;
	int after = 0;
};

[[nodiscard]] std::vector<not_null<PeerData*>> Peers(
		not_null<History*> history,
		MsgId rootId) {
	const auto peer = history->peer;
	auto result = std::vector<not_null<PeerData*>>();
	if (const auto migrated = rootId ? nullptr : peer->migrateFrom()) {
		result.push_back(migrated);
	}
	result.push_back(peer);
	return result;
}

[[nodiscard]] int FloodSeconds(const QString &type) {
	const auto prefixes = { u"FLOOD_WAIT_"_q, u"FLOOD_PREMIUM_WAIT_"_q };
	for (const auto &prefix : prefixes) {
		if (type.startsWith(prefix)) {
			return std::max(type.mid(prefix.size()).toInt(), 1);
		}
	}
	return 0;
}

// `after` is how many messages are newer than the requested offset.
[[nodiscard]] Parsed Parse(
		not_null<PeerData*> peer,
		const MTPmessages_Messages &result) {
	const auto owner = &peer->owner();
	auto list = (const QVector<MTPMessage>*)nullptr;
	auto parsed = Parsed();
	const auto take = [&](const auto &data) {
		owner->processUsers(data.vusers());
		owner->processChats(data.vchats());
		peer->processTopics(data.vtopics());
		list = &data.vmessages().v;
	};
	result.match([&](const MTPDmessages_messages &data) {
		take(data);
		parsed.after = int(list->size());
	}, [&](const MTPDmessages_messagesSlice &data) {
		take(data);
		const auto count = data.vcount().v;
		parsed.after = data.voffset_id_offset().value_or(count);
	}, [&](const MTPDmessages_channelMessages &data) {
		if (const auto channel = peer->asChannel()) {
			channel->ptsReceived(data.vpts().v);
		}
		take(data);
		const auto count = data.vcount().v;
		parsed.after = data.voffset_id_offset().value_or(count);
	}, [](const MTPDmessages_messagesNotModified &) {
	});
	if (!list) {
		return parsed;
	}
	owner->processMessages(*list, NewMessageType::Existing);
	for (const auto &message : *list) {
		const auto id = IdFromMessage(message);
		const auto item = owner->message(peer->id, id);
		const auto usable = item
			&& item->isRegular()
			&& !item->isService();
		parsed.page.push_back({
			.id = id.bare,
			.date = DateFromMessage(message),
			.usable = usable,
		});
	}
	return parsed;
}

} // namespace

bool CanLoadRange(not_null<PeerData*> peer) {
	if (const auto chat = peer->asChat()) {
		return !chat->isForbidden();
	} else if (const auto channel = peer->asChannel()) {
		return !channel->isForbidden();
	}
	return true;
}

RangeLoader::RangeLoader(
		not_null<History*> history,
		MsgId rootId,
		Range range,
		int limit,
		Fn<void(RangeProgress)> progress,
		Fn<void(RangeResult)> done)
: _rootId(rootId)
, _range(range)
, _peers(Peers(history, rootId))
, _progress(std::move(progress))
, _done(std::move(done))
, _collector(range, limit, int(_peers.size()), kPage, kMaxPages)
, _api(&history->session().mtp())
, _retry([=] { _counting ? requestCount() : requestPage(); }) {
	requestPage();
}

void RangeLoader::requestPage() {
	_counting = false;
	const auto peer = _peers[_collector.step()];
	const auto done = [=](const MTPmessages_Messages &data) {
		_collector.feed(Parse(peer, data).page);
		_progress({ .found = _collector.found() });
		if (!_collector.finished()) {
			requestPage();
		} else if (_collector.cut()) {
			requestCounts();
		} else {
			finish();
		}
	};
	send(peer, _collector.request(), done);
}

// Two counts per chat, as the export does: newer than `from` and `till`.
void RangeLoader::requestCounts() {
	const auto now = base::unixtime::now();
	for (const auto &peer : _peers) {
		_counts.push_back({ peer, std::max(_range.from - 1, 0), 1 });
		if (_range.till < now) {
			_counts.push_back({ peer, _range.till, -1 });
		}
	}
	requestCount();
}

void RangeLoader::requestCount() {
	_counting = true;
	if (_countIndex == int(_counts.size())) {
		finish();
		return;
	}
	const auto count = _counts[_countIndex];
	const auto page = PageRequest{ .offsetDate = count.date, .limit = 1 };
	const auto done = [=](const MTPmessages_Messages &data) {
		_total += count.sign * Parse(count.peer, data).after;
		++_countIndex;
		requestCount();
	};
	send(count.peer, page, done);
}

void RangeLoader::send(
		not_null<PeerData*> peer,
		PageRequest page,
		Fn<void(const MTPmessages_Messages&)> done) {
	const auto fail = [=](const MTP::Error &error) { failed(error); };
	const auto request = [&](auto &&serialized) {
		_api.request(
			std::move(serialized)
		).done(std::move(done)).fail(fail).handleFloodErrors().send();
	};
	if (_rootId) {
		request(MTPmessages_GetReplies(
			peer->input(),
			MTP_int(_rootId),
			MTP_int(int32(page.offsetId)),
			MTP_int(page.offsetDate),
			MTP_int(page.addOffset),
			MTP_int(page.limit),
			MTP_int(0),
			MTP_int(0),
			MTP_long(0)));
	} else {
		request(MTPmessages_GetHistory(
			peer->input(),
			MTP_int(int32(page.offsetId)),
			MTP_int(page.offsetDate),
			MTP_int(page.addOffset),
			MTP_int(page.limit),
			MTP_int(0),
			MTP_int(0),
			MTP_long(0)));
	}
}

// A short flood wait is sat out, a long one ends with what is loaded.
void RangeLoader::failed(const MTP::Error &error) {
	const auto wait = FloodSeconds(error.type());
	if (wait > 0 && wait <= kFloodPatience) {
		_progress({ .found = _collector.found(), .wait = wait });
		_retry.callOnce(wait * crl::time(1000));
		return;
	} else if (_counting) {
		_total = 0;
		finish();
		return;
	}
	_collector.stop();
	_flood = wait;
	_error = wait ? QString() : error.type();
	finish();
}

void RangeLoader::finish() {
	auto result = RangeResult{
		.cut = _collector.cut(),
		.flood = _flood,
		.error = _error,
	};
	for (const auto &kept : _collector.result()) {
		const auto peer = _peers[kept.step];
		result.ids.push_back(FullMsgId(peer->id, MsgId(kept.id)));
	}
	const auto shown = int(result.ids.size());
	result.total = (_total >= shown) ? _total : 0;
	// The owner may destroy the loader in `done`, so call it later.
	crl::on_main(this, [=, done = _done] { done(result); });
}

} // namespace WhiteFeatures::ChatReplay
