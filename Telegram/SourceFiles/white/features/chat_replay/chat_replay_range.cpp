// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_replay/chat_replay_range.h"

#include <QtCore/QDateTime>

namespace WhiteFeatures::ChatReplay {
namespace {

[[nodiscard]] TimeId Start(QDate date) {
	return TimeId(date.startOfDay().toSecsSinceEpoch());
}

} // namespace

Range DaysRange(QDate from, QDate till) {
	return { Start(from), Start(till.addDays(1)) - 1 };
}

Range PresetRange(Preset preset, QDate today) {
	switch (preset) {
	case Preset::Today: return DaysRange(today, today);
	case Preset::Week: return DaysRange(today.addDays(-6), today);
	case Preset::Month: return DaysRange(today.addDays(-29), today);
	case Preset::All: break;
	}
	return { 0, DaysRange(today, today).till };
}

Collector::Collector(
		Range range,
		int limit,
		int steps,
		int page,
		int maxPages)
: _range(range)
, _limit(limit)
, _steps(steps)
, _page(page)
, _maxPages(maxPages) {
}

int Collector::step() const {
	return _step;
}

// A negative add_offset turns a page towards newer messages.
PageRequest Collector::request() const {
	if (_maxId) {
		return { _maxId + 1, 0, -_page, _page };
	} else if (_range.from > 0) {
		// Messages sent exactly at offset_date count as older ones.
		return { 0, _range.from - 1, -_page, _page };
	}
	return { 1, 0, -_page, _page };
}

void Collector::feed(const std::vector<PageMessage> &page) {
	if (_finished) {
		return;
	}
	++_pages;
	auto newest = _maxId;
	auto beyond = false;
	for (const auto &message : page) {
		newest = std::max(newest, message.id);
		if (message.date > _range.till) {
			beyond = true;
			continue;
		} else if (message.date < _range.from || !message.usable) {
			continue;
		}
		const auto same = [&](const Kept &kept) {
			return kept.step == _step && kept.id == message.id;
		};
		if (std::none_of(begin(_kept), end(_kept), same)) {
			_kept.push_back({ _step, message.id, message.date });
		}
	}
	const auto ended = (newest == _maxId)
		|| (int(page.size()) < _page);
	_maxId = newest;
	if (int(_kept.size()) > _limit) {
		_finished = _cut = true;
	} else if (beyond) {
		_finished = true;
	} else if (ended) {
		_maxId = 0;
		_finished = (++_step >= _steps);
	} else if (_pages >= _maxPages) {
		_finished = _cut = true;
	}
}

void Collector::stop() {
	_finished = _cut = true;
}

bool Collector::finished() const {
	return _finished;
}

bool Collector::cut() const {
	return _cut;
}

int Collector::found() const {
	return int(_kept.size());
}

std::vector<Kept> Collector::result() const {
	auto result = _kept;
	const auto earlier = [](const Kept &a, const Kept &b) {
		return (a.step != b.step)
			? (a.step < b.step)
			: (a.date != b.date)
			? (a.date < b.date)
			: (a.id < b.id);
	};
	std::sort(begin(result), end(result), earlier);
	if (int(result.size()) > _limit) {
		result.resize(_limit);
	}
	return result;
}

} // namespace WhiteFeatures::ChatReplay
