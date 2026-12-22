// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_wrapped/chat_wrapped_stats.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QSet>

#include <algorithm>
#include <map>

namespace WhiteFeatures::ChatWrapped {
namespace {

constexpr auto kDay = qint64(86400);
constexpr auto kMinWord = 3;
constexpr auto kMaxWord = 24;

// Words that say nothing about a chat, Russian and English.
constexpr auto kStopWords = ""
	"это что как так вот там тут уже еще есть нет все всё был была было "
	"были быть буду будет будем будут будешь мне меня мной тебе тебя "
	"тобой его она они оно ему ней неё нее него ним ними них нем нём "
	"нас вас нам вам ими себя себе собой сам сама сами мой моя мое моё "
	"мои твой твоя твое твоё твои свой своя свое своё свои наш наша "
	"наше наши ваш ваша ваше ваши этот эта эти эту этой этом этим этих "
	"этого этому тот той том тех того тому тоже также только очень "
	"может могу можешь можно надо нужно просто потом сейчас щас когда "
	"тогда если чтобы чтоб чем или для без про под над при через после "
	"перед между кто где куда зачем почему какой какая какое какие "
	"который которая которое которые раз даже ведь вообще типа короче "
	"ладно хорошо ага угу неа окей ваще чего чем кого кому хотя хочу "
	"хочешь знаю знаешь думаю кстати значит вроде всем всех всего "
	"всегда никогда потому здесь тебе ещё где-то тоже весь вся всю его "
	"ага было будто пока более менее сегодня завтра вчера реально прям "
	"прямо норм нормально давай сказал сказала говорю the and you that "
	"was for are with his her they this have from had but not what all "
	"were when your can said there use each which she how their will "
	"other about out many then them these some would make like him into "
	"time has look two more see could than first been who its now did "
	"get come made may just yeah yes okay really know think got don "
	"dont didn didnt ive thats going well too also very much here where "
	"why our ours want can't cant isn wasn doesn should because there "
	"what's whats been being was were will would could there's lol "
	"you're youre i'm i've i'll it's that's gonna wanna";

[[nodiscard]] const QSet<QString> &StopWords() {
	static const auto result = [] {
		auto set = QSet<QString>();
		const auto words = QString::fromUtf8(kStopWords).split(
			QChar(' '),
			Qt::SkipEmptyParts);
		for (const auto &word : words) {
			set.insert(word);
		}
		return set;
	}();
	return result;
}

// Swear words never reach a card, in any form; e is written for yo.
constexpr auto kSwearRoots = ""
	"хуй хуе хуя хуи хую пизд мудак мудил пидор пидар гандон шлюх "
	"залуп ублюд говн дерьм долбоеб fuck shit bitch cunt dick pussy "
	"asshole bastard whore slut nigg";
constexpr auto kSwearStarts = ""
	"еб бля заеб уеб выеб отъеб отьеб наеб объеб обьеб проеб поеб съеб "
	"сьеб доеб разъеб разьеб въеб взъеб изъеб жоп срать сран дроч мраз "
	"херн хера херов пидр шалав";
constexpr auto kSwearWords = ""
	"сука суки суке суку сукой сучка сучки сучку сучара манда манды "
	"манде манду мандой хер педик педики педика ass";

[[nodiscard]] QStringList Split(const char *list) {
	return QString::fromUtf8(list).split(QChar(' '), Qt::SkipEmptyParts);
}

[[nodiscard]] bool Swear(const QString &word) {
	static const auto roots = Split(kSwearRoots);
	static const auto starts = Split(kSwearStarts);
	static const auto words = Split(kSwearWords);
	const auto contains = [&](const QString &root) {
		return word.contains(root);
	};
	const auto begins = [&](const QString &start) {
		return word.startsWith(start);
	};
	return words.contains(word)
		|| std::any_of(roots.begin(), roots.end(), contains)
		|| std::any_of(starts.begin(), starts.end(), begins);
}

// Links, mails, mentions, tags, commands and tokens with digits are skipped.
[[nodiscard]] const QRegularExpression &Skipped() {
	static const auto result = QRegularExpression(
		u"(?:https?://|www\\.)\\S+|\\S+@\\S+\\.\\S+|[@#/]\\w+"
		u"|[\\w.\\-]*\\d[\\w.\\-]*"_q,
		QRegularExpression::UseUnicodePropertiesOption
			| QRegularExpression::CaseInsensitiveOption);
	return result;
}

[[nodiscard]] qint64 FloorDiv(qint64 value, qint64 by) {
	const auto result = value / by;
	return (value % by < 0) ? (result - 1) : result;
}

[[nodiscard]] bool SkinTone(char32_t code) {
	return (code >= 0x1F3FB) && (code <= 0x1F3FF);
}

[[nodiscard]] bool Regional(char32_t code) {
	return (code >= 0x1F1E6) && (code <= 0x1F1FF);
}

[[nodiscard]] bool EmojiStart(char32_t code) {
	return ((code >= 0x1F000) && (code <= 0x1FAFF) && !SkinTone(code))
		|| ((code >= 0x2600) && (code <= 0x27BF))
		|| ((code >= 0x2300) && (code <= 0x23FF))
		|| ((code >= 0x2B05) && (code <= 0x2B55))
		|| (code == 0x203C)
		|| (code == 0x2049)
		|| (code == 0x3030)
		|| (code == 0x303D);
}

[[nodiscard]] bool Laugh(const QString &word) {
	if (word == u"лол"_q
		|| word == u"кек"_q
		|| word == u"lol"_q
		|| word == u"lmao"_q
		|| word == u"rofl"_q) {
		return true;
	}
	const auto check = [&](QChar a, QChar h) {
		auto as = 0;
		auto hs = 0;
		for (const auto c : word) {
			if (c == a) {
				++as;
			} else if (c == h) {
				++hs;
			} else {
				return false;
			}
		}
		return (as > 0) && (hs > 1);
	};
	return check(QChar(0x430), QChar(0x445))
		|| check(QChar('a'), QChar('h'));
}

template <typename Key>
[[nodiscard]] std::vector<Count> Top(
		const QHash<Key, int> &counts,
		int limit) {
	auto result = std::vector<Count>();
	result.reserve(counts.size());
	for (auto i = counts.cbegin(); i != counts.cend(); ++i) {
		result.push_back({ i.key(), i.value() });
	}
	const auto before = [](const Count &a, const Count &b) {
		return (a.value != b.value)
			? (a.value > b.value)
			: (a.key < b.key);
	};
	std::sort(result.begin(), result.end(), before);
	if (int(result.size()) > limit) {
		result.resize(limit);
	}
	return result;
}

[[nodiscard]] qint64 Median(std::vector<qint64> values) {
	if (values.empty()) {
		return -1;
	}
	std::sort(values.begin(), values.end());
	const auto middle = values.size() / 2;
	return (values.size() % 2)
		? values[middle]
		: (values[middle - 1] + values[middle]) / 2;
}

// Reads the emoji sequence that starts at codes[i], moving i to its end.
[[nodiscard]] QString ReadEmoji(const QList<uint> &codes, int &i) {
	const auto size = int(codes.size());
	const auto code = char32_t(codes[i]);
	auto result = QString::fromUcs4(&code, 1);
	if (Regional(code) && (i + 1 < size) && Regional(codes[i + 1])) {
		const auto second = char32_t(codes[++i]);
		result += QString::fromUcs4(&second, 1);
	}
	while (i + 1 < size) {
		const auto next = char32_t(codes[i + 1]);
		if (next == 0xFE0F) {
			++i;
		} else if (SkinTone(next) || next == 0x20E3) {
			result += QString::fromUcs4(&next, 1);
			++i;
		} else if (next == 0x200D && (i + 2 < size)) {
			const auto joined = char32_t(codes[i + 2]);
			result += QChar(0x200D);
			result += QString::fromUcs4(&joined, 1);
			i += 2;
		} else {
			break;
		}
	}
	return result;
}

} // namespace

Collector::Collector(int utcOffset)
: _utcOffset(utcOffset) {
}

void Collector::add(const Message &message) {
	_entries.push_back({ message.date, message.author });
	switch (message.kind) {
	case Kind::Photo: ++_photos; break;
	case Kind::Video: ++_videos; break;
	case Kind::Voice: ++_voices; break;
	case Kind::Round: ++_rounds; break;
	case Kind::Gif: ++_gifs; break;
	case Kind::Sticker: {
		++_stickersSent;
		if (message.sticker) {
			auto &sticker = _stickers[message.sticker];
			sticker.id = message.sticker;
			sticker.emoji = message.stickerEmoji;
			++sticker.value;
		}
	} break;
	default: break;
	}
	if (!message.text.isEmpty()) {
		countText(message.text);
	}
}

void Collector::countText(const QString &text) {
	auto cleaned = text;
	cleaned.replace(Skipped(), u" "_q);
	const auto codes = cleaned.toUcs4();
	const auto size = int(codes.size());
	auto word = QString();
	auto length = 0;
	const auto flush = [&] {
		if (length >= kMinWord && length <= kMaxWord) {
			if (Laugh(word)) {
				++_laughs;
			} else if (!StopWords().contains(word)
				&& !Swear(word)) {
				++_words[word];
			}
		}
		word.clear();
		length = 0;
	};
	for (auto i = 0; i < size; ++i) {
		const auto code = char32_t(codes[i]);
		if (EmojiStart(code)) {
			flush();
			++_emoji[ReadEmoji(codes, i)];
		} else if (QChar::isLetter(code)) {
			const auto lower = QChar::toLower(code);
			// "ё" and "е" are one letter in casual writing.
			const auto letter = (lower == 0x451)
				? char32_t(0x435)
				: lower;
			word += QString::fromUcs4(&letter, 1);
			++length;
		} else {
			flush();
		}
	}
	flush();
}

Result Collector::finish(qint64 now) const {
	auto result = Result();
	result.total = int(_entries.size());
	result.laughs = _laughs;
	result.photos = _photos;
	result.videos = _videos;
	result.voices = _voices;
	result.rounds = _rounds;
	result.stickersSent = _stickersSent;
	result.gifs = _gifs;
	result.words = Top(_words, kTopWords);
	result.emoji = Top(_emoji, kTopEmoji);
	for (const auto &sticker : _stickers) {
		result.stickers.push_back(sticker);
	}
	const auto before = [](const StickerCount &a, const StickerCount &b) {
		return (a.value != b.value)
			? (a.value > b.value)
			: (a.id < b.id);
	};
	std::sort(result.stickers.begin(), result.stickers.end(), before);
	if (int(result.stickers.size()) > kTopStickers) {
		result.stickers.resize(kTopStickers);
	}
	if (_entries.empty()) {
		return result;
	}

	auto entries = _entries;
	const auto earlier = [](const Entry &a, const Entry &b) {
		return a.date < b.date;
	};
	std::stable_sort(entries.begin(), entries.end(), earlier);
	const auto local = [&](qint64 date) { return date + _utcOffset; };
	const auto dayOf = [&](qint64 date) {
		return FloorDiv(local(date), kDay);
	};
	result.first = (_start > 0)
		? std::min(_start, entries.front().date)
		: entries.front().date;
	result.last = entries.back().date;
	result.days = int(dayOf(now) - dayOf(result.first) + 1);

	auto indices = QHash<quint64, int>();
	auto gaps = std::vector<std::vector<qint64>>();
	auto days = std::map<qint64, int>();
	const auto person = [&](quint64 author) -> int {
		const auto i = indices.constFind(author);
		if (i != indices.cend()) {
			return *i;
		}
		const auto index = int(result.people.size());
		indices.insert(author, index);
		result.people.push_back({ .author = author });
		gaps.emplace_back();
		return index;
	};
	auto current = Conversation();
	for (auto i = 0; i != int(entries.size()); ++i) {
		const auto &entry = entries[i];
		const auto index = person(entry.author);
		const auto day = dayOf(entry.date);
		++result.people[index].messages;
		++result.hours[int((local(entry.date) - day * kDay) / 3600)];
		++result.weekdays[int((day % 7 + 7 + 3) % 7)];
		const auto counted = ++days[day];
		const auto previous = (i > 0) ? &entries[i - 1] : nullptr;
		if (counted == 1) {
			++result.people[index].firstOfDay;
		}
		const auto gap = previous ? (entry.date - previous->date) : 0;
		if (previous
			&& previous->author != entry.author
			&& gap <= kReplyWindow) {
			gaps[index].push_back(gap);
		}
		if (!previous || gap > kConversationGap) {
			current = { entry.date, entry.date, 1 };
		} else {
			current.end = entry.date;
			++current.messages;
		}
		const auto &longest = result.longest;
		const auto length = current.end - current.start;
		const auto best = longest.end - longest.start;
		if (!longest.messages
			|| length > best
			|| (length == best
				&& current.messages > longest.messages)) {
			result.longest = current;
		}
	}
	for (auto i = 0; i != int(result.people.size()); ++i) {
		result.people[i].replies = int(gaps[i].size());
		result.people[i].replyMedian = Median(std::move(gaps[i]));
	}
	std::sort(
		result.people.begin(),
		result.people.end(),
		[](const Person &a, const Person &b) {
			return (a.messages != b.messages)
				? (a.messages > b.messages)
				: (a.author < b.author);
		});

	result.activeDays = int(days.size());
	auto run = 0;
	auto last = qint64();
	for (const auto &[day, count] : days) {
		run = (run && day == last + 1) ? (run + 1) : 1;
		last = day;
		result.streak = std::max(result.streak, run);
		if (count > result.busiestDayCount) {
			result.busiestDayCount = count;
			result.busiestDay = QDate(1970, 1, 1).addDays(day);
		}
	}
	const auto &hours = result.hours;
	for (auto hour = 0; hour != 24; ++hour) {
		const auto busiest = result.busiestHour;
		if (hours[hour]
			&& (busiest < 0 || hours[hour] > hours[busiest])) {
			result.busiestHour = hour;
		}
	}
	return result;
}

} // namespace WhiteFeatures::ChatWrapped
