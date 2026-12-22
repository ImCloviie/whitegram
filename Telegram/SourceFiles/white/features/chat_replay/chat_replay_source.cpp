// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_replay/chat_replay_source.h"

#include "base/timer_rpl.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_forum_topic.h"
#include "data/data_media_types.h"
#include "data/data_messages.h"
#include "data/data_peer.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "data/data_replies_list.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/view/history_view_element.h"
#include "history/view/history_view_item_preview.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "main/main_session.h"
#include "ui/image/image.h"
#include "white/data/messages_storage.h"

namespace WhiteFeatures::ChatReplay {
namespace {

constexpr auto kSecond = crl::time(1000);
constexpr auto kRevisions = 50;
constexpr auto kDeletedLimit = 500;
constexpr auto kSliceWait = crl::time(3000);

struct Entry {
	int64 id = 0;
	uint64 from = 0;
	Message message;
};

[[nodiscard]] QImage Thumbnail(not_null<HistoryItem*> item) {
	const auto media = item->media();
	if (!media) {
		return QImage();
	} else if (const auto photo = media->photo()) {
		const auto view = photo->createMediaView();
		for (const auto size : {
				Data::PhotoSize::Large,
				Data::PhotoSize::Thumbnail,
				Data::PhotoSize::Small }) {
			if (const auto image = view->image(size)) {
				return image->original();
			}
		}
	} else if (const auto document = media->document()) {
		const auto view = document->createMediaView();
		if (const auto image = view->thumbnail()) {
			return image->original();
		}
	}
	return QImage();
}

[[nodiscard]] Entry FromItem(not_null<HistoryItem*> item) {
	auto result = Entry{
		.id = item->id.bare,
		.from = item->from()->id.value & PeerId::kChatTypeMask,
	};
	auto &message = result.message;
	message.out = item->out();
	message.author = item->from()->name();
	message.sent = crl::time(item->date()) * kSecond;
	message.thumbnail = Thumbnail(item);
	auto text = item->originalText().text;
	if (message.thumbnail.isNull() && item->media()) {
		text = item->toPreview({
			.hideSender = true,
			.generateImages = false,
		}).text.text;
	}
	auto at = message.sent;
	const auto edited = item->Get<HistoryMessageEdited>();
	if (edited && WhiteMessages::hasRevisions(item)) {
		using namespace WhiteMessages;
		auto rows = getEditedMessages(item, 0, 0, kRevisions);
		std::reverse(begin(rows), end(rows));
		for (const auto &row : rows) {
			const auto old = QString::fromStdString(row.text);
			message.texts.push_back({ at, old });
			const auto replaced = crl::time(row.entityCreateDate);
			at = std::max(at, replaced * kSecond);
		}
	}
	message.texts.push_back({ at, text });
	if (item->isDeleted()) {
		message.deleted = at;
	}
	return result;
}

[[nodiscard]] crl::time DeletedAt(
		const Message &message,
		const WhiteMessageBase &row) {
	const auto at = crl::time(row.entityCreateDate) * kSecond;
	return std::max(message.sent, at);
}

[[nodiscard]] Entry FromDeleted(
		not_null<Main::Session*> session,
		const WhiteMessageBase &row) {
	const auto self = session->userPeerId().value & PeerId::kChatTypeMask;
	const auto user = session->data().userLoaded(UserId(row.fromId));
	auto result = Entry{
		.id = row.messageId,
		.from = uint64(row.fromId),
	};
	auto &message = result.message;
	message.out = (uint64(row.fromId) == self);
	message.author = user ? user->name() : QString();
	message.sent = crl::time(row.date) * kSecond;
	message.texts.push_back({
		message.sent,
		QString::fromStdString(row.text),
	});
	message.deleted = DeletedAt(message, row);
	return result;
}

[[nodiscard]] std::vector<not_null<HistoryItem*>> Loaded(
		not_null<History*> history) {
	auto result = std::vector<not_null<HistoryItem*>>();
	for (const auto &block : history->blocks) {
		for (const auto &view : block->messages) {
			const auto item = view->data();
			if (item->isRegular() && !item->isService()) {
				result.push_back(item);
			}
		}
	}
	return result;
}

// With `deleted`, rows saved between the first and the last item join in.
[[nodiscard]] Source Finish(
		std::vector<not_null<HistoryItem*>> items,
		bool deleted,
		bool bottom,
		int limit) {
	auto result = Source();
	if (items.empty()) {
		return result;
	}
	const auto id = [](not_null<HistoryItem*> item) { return item->id; };
	ranges::sort(items, ranges::less(), id);
	auto entries = std::vector<Entry>();
	for (const auto &item : items) {
		entries.push_back(FromItem(item));
	}
	const auto first = items.front();
	const auto history = first->history();
	if (deleted) {
		const auto topic = first->topic()
			? first->topicRootId().bare
			: int64(0);
		const auto rows = WhiteMessages::getDeletedMessages(
			history->peer,
			topic,
			std::max(first->id.bare - 1, int64(0)),
			bottom ? 0 : (items.back()->id.bare + 1),
			kDeletedLimit);
		auto earliest = first->date();
		auto latest = first->date();
		for (const auto &item : items) {
			earliest = std::min(earliest, item->date());
			latest = std::max(latest, item->date());
		}
		const auto session = &history->session();
		for (const auto &row : rows) {
			// Rows of other times may share the id span.
			const auto outside = (row.date < earliest)
				|| (!bottom && row.date > latest);
			if (outside) {
				continue;
			}
			const auto id = int64(row.messageId);
			const auto i = ranges::find(entries, id, &Entry::id);
			if (i == end(entries)) {
				entries.push_back(FromDeleted(session, row));
			} else {
				auto &message = i->message;
				message.deleted = DeletedAt(message, row);
			}
		}
	}
	// A selection may hold migrated group messages: ids do not order it.
	const auto time = [](const Entry &entry) {
		return std::pair(entry.message.sent, entry.id);
	};
	ranges::sort(entries, ranges::less(), time);
	if (int(entries.size()) > limit) {
		entries.resize(limit);
	}
	auto authors = base::flat_map<uint64, int>();
	for (auto &entry : entries) {
		auto &message = entry.message;
		const auto index = int(authors.size());
		const auto known = authors.emplace(entry.from, index).first;
		message.authorIndex = known->second;
		const auto changed = message.deleted
			|| (message.texts.size() > 1);
		result.anyHistory |= changed;
		result.theirHistory |= (changed && !message.out);
		result.messages.push_back(std::move(message));
	}
	return result;
}

} // namespace

Source CollectFrom(not_null<HistoryItem*> from, int limit) {
	const auto history = from->history();
	auto items = Loaded(history);
	// `from` may lie outside the loaded blocks, e.g. in the pinned list.
	items.erase(
		ranges::remove_if(items, [&](not_null<HistoryItem*> item) {
			return item->id <= from->id;
		}),
		end(items));
	items.insert(begin(items), from);
	const auto bottom = history->loadedAtBottom();
	const auto reached = (int(items.size()) <= limit);
	auto result = Finish(items, true, bottom && reached, limit);
	result.cut = reached && !bottom;
	return result;
}

Source CollectLast(not_null<History*> history, int limit) {
	const auto all = Loaded(history);
	const auto from = std::max(int(all.size()) - limit, 0);
	const auto items = std::vector<not_null<HistoryItem*>>(
		begin(all) + from,
		end(all));
	const auto bottom = history->loadedAtBottom();
	auto result = Finish(items, true, bottom, limit);
	result.cut = !bottom;
	return result;
}

Source CollectItems(std::vector<not_null<HistoryItem*>> items) {
	const auto limit = int(items.size());
	return Finish(std::move(items), false, false, limit);
}

// The limit was applied while loading, deleted rows join on top of it.
Source CollectRange(std::vector<not_null<HistoryItem*>> items) {
	const auto limit = std::numeric_limits<int>::max();
	return Finish(std::move(items), true, false, limit);
}

void CollectTopic(
		not_null<Data::ForumTopic*> topic,
		HistoryItem *from,
		int limit,
		rpl::lifetime &lifetime,
		Fn<void(Source)> done) {
	const auto around = from
		? Data::MessagePosition{ from->fullId(), from->date() }
		: Data::MaxMessagePosition;
	const auto session = &topic->session();
	const auto apply = [=](const Data::MessagesSlice &slice) {
		auto items = std::vector<not_null<HistoryItem*>>();
		for (const auto &id : slice.ids) {
			const auto item = session->data().message(id);
			if (item && item->isRegular() && !item->isService()) {
				items.push_back(item);
			}
		}
		const auto count = int(items.size());
		const auto bottom = (slice.skippedAfter == 0);
		auto result = Finish(std::move(items), true, bottom, limit);
		result.cut = !bottom && (count < limit);
		done(std::move(result));
	};
	// The first slice holds only what is cached, so wait for the rest.
	const auto last = std::make_shared<Data::MessagesSlice>();
	auto full = topic->replies()->source(
		around,
		from ? 0 : (limit - 1),
		from ? (limit - 1) : 0
	) | rpl::filter([=](const Data::MessagesSlice &slice) {
		*last = slice;
		const auto skipped = from
			? slice.skippedAfter
			: slice.skippedBefore;
		return (int(slice.ids.size()) >= limit) || (skipped == 0);
	}) | rpl::to_empty;
	rpl::merge(
		std::move(full),
		base::timer_once(kSliceWait)
	) | rpl::take(1) | rpl::on_next([=] { apply(*last); }, lifetime);
}

} // namespace WhiteFeatures::ChatReplay
