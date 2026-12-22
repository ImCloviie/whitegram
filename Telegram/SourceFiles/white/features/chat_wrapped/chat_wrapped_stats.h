// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include <QtCore/QDate>
#include <QtCore/QHash>
#include <QtCore/QString>

#include <array>
#include <vector>

namespace WhiteFeatures::ChatWrapped {

enum class Kind : unsigned char {
	Text,
	Photo,
	Video,
	Voice,
	Round,
	Sticker,
	Gif,
	File,
	Other,
};

// One message as the counter sees it. The text is read and dropped.
struct Message {
	qint64 date = 0;
	quint64 author = 0;
	Kind kind = Kind::Text;
	QString text;
	quint64 sticker = 0;
	QString stickerEmoji;
};

struct Count {
	QString key;
	int value = 0;
};

struct StickerCount {
	quint64 id = 0;
	QString emoji;
	int value = 0;
};

struct Person {
	quint64 author = 0;
	int messages = 0;
	int firstOfDay = 0;
	int replies = 0;
	// Median of the measured replies in seconds, -1 without replies.
	qint64 replyMedian = -1;
};

struct Conversation {
	qint64 start = 0;
	qint64 end = 0;
	int messages = 0;
};

struct Result {
	int total = 0;
	qint64 first = 0;
	qint64 last = 0;
	int days = 0;
	int activeDays = 0;
	int streak = 0;
	std::vector<Person> people;
	std::array<int, 24> hours = {};
	std::array<int, 7> weekdays = {};
	int busiestHour = -1;
	QDate busiestDay;
	int busiestDayCount = 0;
	Conversation longest;
	std::vector<Count> words;
	std::vector<Count> emoji;
	std::vector<StickerCount> stickers;
	int laughs = 0;
	int photos = 0;
	int videos = 0;
	int voices = 0;
	int rounds = 0;
	int stickersSent = 0;
	int gifs = 0;
};

// A reply is a message after someone else's one, not later than this.
inline constexpr auto kReplyWindow = qint64(12 * 3600);
// Messages closer than this belong to one conversation.
inline constexpr auto kConversationGap = qint64(15 * 60);
inline constexpr auto kTopWords = 10;
inline constexpr auto kTopEmoji = 8;
inline constexpr auto kTopStickers = 5;

class Collector final {
public:
	// Days and hours are counted in local time: UTC plus this offset.
	explicit Collector(int utcOffset);

	// Messages may come in any order.
	void add(const Message &message);
	[[nodiscard]] int count() const {
		return int(_entries.size());
	}
	// The very first message of the chat, maybe outside of the period.
	void setStart(qint64 date) {
		_start = date;
	}
	[[nodiscard]] Result finish(qint64 now) const;

private:
	struct Entry {
		qint64 date = 0;
		quint64 author = 0;
	};

	void countText(const QString &text);

	int _utcOffset = 0;
	qint64 _start = 0;
	std::vector<Entry> _entries;
	QHash<QString, int> _words;
	QHash<QString, int> _emoji;
	QHash<quint64, StickerCount> _stickers;
	int _laughs = 0;
	int _photos = 0;
	int _videos = 0;
	int _voices = 0;
	int _rounds = 0;
	int _stickersSent = 0;
	int _gifs = 0;

};

} // namespace WhiteFeatures::ChatWrapped
