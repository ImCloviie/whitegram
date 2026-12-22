// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include <QtCore/QDate>

namespace WhiteFeatures::ChatReplay {

// Server dates in seconds, both included; `from` == 0 is the chat start.
struct Range {
	TimeId from = 0;
	TimeId till = 0;
};

enum class Preset : uchar {
	Today,
	Week,
	Month,
	All,
};

// Local calendar days, both included.
[[nodiscard]] Range DaysRange(QDate from, QDate till);
[[nodiscard]] Range PresetRange(Preset preset, QDate today);

// A message of a loaded page; service messages are not usable.
struct PageMessage {
	int64 id = 0;
	TimeId date = 0;
	bool usable = false;
};

// Arguments of messages.getHistory and messages.getReplies.
struct PageRequest {
	int64 offsetId = 0;
	TimeId offsetDate = 0;
	int addOffset = 0;
	int limit = 0;
};

// Step 0 is the group a supergroup was migrated from, if there is one.
struct Kept {
	int step = 0;
	int64 id = 0;
	TimeId date = 0;
};

// Walks pages from the range start and keeps the first `limit` messages.
class Collector final {
public:
	Collector(Range range, int limit, int steps, int page, int maxPages);

	[[nodiscard]] int step() const;
	[[nodiscard]] PageRequest request() const;
	void feed(const std::vector<PageMessage> &page);
	void stop();

	[[nodiscard]] bool finished() const;
	[[nodiscard]] bool cut() const;
	[[nodiscard]] int found() const;
	[[nodiscard]] std::vector<Kept> result() const;

private:
	Range _range;
	int _limit = 0;
	int _steps = 0;
	int _page = 0;
	int _maxPages = 0;
	int _step = 0;
	int _pages = 0;
	int64 _maxId = 0;
	bool _finished = false;
	bool _cut = false;
	std::vector<Kept> _kept;

};

} // namespace WhiteFeatures::ChatReplay
