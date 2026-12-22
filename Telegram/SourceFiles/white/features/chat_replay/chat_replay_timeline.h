// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include <QtGui/QImage>

namespace WhiteFeatures::ChatReplay {

// One text a message had from `at` (real time, ms) on.
struct Revision {
	crl::time at = 0;
	QString text;
};

// A message as the replay plays it; `texts` has at least one entry.
struct Message {
	bool out = false;
	QString author;
	int authorIndex = 0;
	QImage thumbnail;
	crl::time sent = 0;
	std::vector<Revision> texts;
	crl::time deleted = 0;
};

enum class Kind : uchar {
	Typing,
	Appear,
	Edit,
	Delete,
	Gap,
	Hold,
};

struct Event {
	Kind kind = Kind::Hold;
	crl::time at = 0;
	crl::time duration = 0;
	int message = -1;
	int revision = 0;
	crl::time gap = 0;
};

struct Timeline {
	std::vector<Event> events;
	crl::time duration = 0;
};

// Without `history` edits and deletions are skipped, last texts shown.
[[nodiscard]] Timeline Build(
	const std::vector<Message> &messages,
	bool history);

// A bubble or, with message == -1, a "N hours later" chip.
struct Item {
	int message = -1;
	int revision = 0;
	crl::time gap = 0;
	float appear = 0.f;
	float edit = -1.f;
	float removed = -1.f;
};

struct State {
	std::vector<Item> items;
	int typing = -1;
	float typingProgress = 0.f;
	float progress = 0.f;
};

// Pure function of `now`: seeking both ways gives the same picture.
[[nodiscard]] State StateAt(const Timeline &timeline, crl::time now);

} // namespace WhiteFeatures::ChatReplay
