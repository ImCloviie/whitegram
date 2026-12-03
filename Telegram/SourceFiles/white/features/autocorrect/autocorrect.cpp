// This file is part of Whitegram for Desktop.
#include "white/features/autocorrect/autocorrect.h"

#include "spellcheck/platform/platform_spellcheck.h"
#include "spellcheck/spellcheck_utils.h"
#include "styles/style_widgets.h"
#include "ui/text/text_entity.h"
#include "ui/widgets/fields/input_field.h"
#include "white/white_settings.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QKeyEvent>
#include <QtGui/QTextBlock>
#include <QtWidgets/QTextEdit>

#include <set>

namespace WhiteFeatures::Autocorrect {
namespace {

constexpr auto kMinWordLength = 3;

[[nodiscard]] bool IsWordChar(QChar ch) {
	return ch.isLetter() || ch == '\'' || ch == QChar(0x2019);
}

[[nodiscard]] bool IsMark(QChar ch) {
	return u",.!?:;"_q.contains(ch);
}

[[nodiscard]] bool IsTrailing(QChar ch) {
	return u".,!?;:)]}»\"…"_q.contains(ch);
}

[[nodiscard]] bool IsLeading(QChar ch) {
	return u"([{«\""_q.contains(ch);
}

[[nodiscard]] bool IsLineBreak(QChar ch) {
	return (ch == '\r')
		|| (ch == '\n')
		|| (ch == QChar::LineSeparator)
		|| (ch == QChar::ParagraphSeparator);
}

[[nodiscard]] bool IsTrigger(QChar ch) {
	return (ch == ' ') || IsLineBreak(ch) || u".,!?;:)"_q.contains(ch);
}

[[nodiscard]] bool IsLetters(const QString &word) {
	return !word.isEmpty() && ranges::all_of(word, IsWordChar);
}

// Optimal string alignment distance: a typo is a miss, an extra or a swap.
[[nodiscard]] int Distance(const QString &a, const QString &b) {
	const auto n = int(a.size());
	const auto m = int(b.size());
	auto d = std::vector<std::vector<int>>(n + 1, std::vector<int>(m + 1));
	for (auto i = 0; i <= n; ++i) {
		d[i][0] = i;
	}
	for (auto j = 0; j <= m; ++j) {
		d[0][j] = j;
	}
	for (auto i = 1; i <= n; ++i) {
		for (auto j = 1; j <= m; ++j) {
			const auto cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
			d[i][j] = std::min({
				d[i - 1][j] + 1,
				d[i][j - 1] + 1,
				d[i - 1][j - 1] + cost,
			});
			if (i > 1
				&& j > 1
				&& a[i - 1] == b[j - 2]
				&& a[i - 2] == b[j - 1]) {
				d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
			}
		}
	}
	return d[n][m];
}

auto SelfTesting = false;

void Trace(const QString &text) {
	if (SelfTesting) {
		LOG(("Whitegram autocorrect trace: %1").arg(text));
	}
}

// Words brought back by Backspace stay as typed until the app restarts.
[[nodiscard]] std::set<QString> &Rejected() {
	static auto result = std::set<QString>();
	return result;
}

[[nodiscard]] bool Correctable(const QString &word) {
	if (word.size() < kMinWordLength
		|| !IsLetters(word)
		|| ranges::any_of(word.mid(1), [](QChar c) { return c.isUpper(); })
		|| Rejected().contains(word.toLower())) {
		return false;
	}
	const auto &exceptions = WhiteSettings::getInstance()
		.autocorrectExceptions();
	return ranges::none_of(exceptions, [&](const QString &item) {
		return !item.compare(word, Qt::CaseInsensitive);
	});
}

// Styles a fix may go through: links, mentions and code stay untouched.
[[nodiscard]] bool PlainStyled(
		not_null<Ui::InputField*> field,
		int from,
		int till) {
	const auto part = field->getTextWithTagsPart(std::max(from, 0), till);
	for (const auto &tag : part.tags) {
		for (const auto &one : TextUtilities::SplitTags(tag.id)) {
			if (!one.isEmpty()
				&& one != Ui::InputField::kTagBold
				&& one != Ui::InputField::kTagItalic
				&& one != Ui::InputField::kTagUnderline
				&& one != Ui::InputField::kTagStrikeOut
				&& one != Ui::InputField::kTagSpoiler
				&& one != Ui::InputField::kTagBlockquote
				&& one != Ui::InputField::kTagBlockquoteCollapsed) {
				return false;
			}
		}
	}
	return true;
}

[[nodiscard]] QTextDocument *Document(not_null<Ui::InputField*> field) {
	return field->rawTextEdit()->document();
}

void Apply(not_null<Ui::InputField*> field, int base, const TextEdit &edit) {
	auto cursor = QTextCursor(Document(field));
	cursor.setPosition(base + edit.from);
	cursor.setPosition(base + edit.till, QTextCursor::KeepAnchor);
	cursor.beginEditBlock();
	if (edit.with.isEmpty()) {
		cursor.removeSelectedText();
	} else {
		cursor.insertText(edit.with, cursor.charFormat());
	}
	cursor.endEditBlock();
}

struct Word {
	int from = 0; // Document positions.
	int till = 0;
	QString text;
};

// The word finished by the just typed character, without quotes around it.
[[nodiscard]] std::optional<Word> FinishedWord(
		not_null<Ui::InputField*> field) {
	const auto cursor = field->rawTextEdit()->textCursor();
	if (cursor.hasSelection()) {
		return std::nullopt;
	}
	auto block = cursor.block();
	auto end = cursor.position() - block.position() - 1;
	if (end < 0) {
		// Enter started a new block, the word ends the previous one.
		block = block.previous();
		if (!block.isValid()) {
			return std::nullopt;
		}
		end = block.length() - 1;
	}
	const auto text = block.text();
	auto start = end;
	while (start > 0
		&& !text[start - 1].isSpace()
		&& text[start - 1] != QChar::ObjectReplacementCharacter) {
		--start;
	}
	auto from = start;
	auto till = end;
	while (till > from && IsTrailing(text[till - 1])) {
		--till;
	}
	while (from < till && IsLeading(text[from])) {
		++from;
	}
	const auto word = text.mid(from, till - from);
	if (!IsLetters(word)) {
		return std::nullopt;
	}
	return Word{
		.from = block.position() + from,
		.till = block.position() + till,
		.text = word,
	};
}

void FixTypo(not_null<Ui::InputField*> field) {
	const auto word = FinishedWord(field);
	Trace(u"finished word: "_q + (word ? word->text : u"-"_q));
	if (!word || !Correctable(word->text)) {
		return;
	}
	auto range = QTextCursor(Document(field));
	range.setPosition(word->from);
	range.setPosition(word->till, QTextCursor::KeepAnchor);
	const auto weak = QPointer<Ui::InputField>(field.get());
	Platform::Spellchecker::LookupWord(word->text, [=](
			bool correct,
			std::vector<QString> &&suggestions) {
		// The answer comes later: the word may be gone or edited by then.
		const auto current = range.selectedText();
		const auto from = range.selectionStart();
		const auto till = range.selectionEnd();
		Trace(u"lookup: %1 correct=%2 current=%3 suggestions=%4"_q.arg(
			word->text,
			QString::number(correct ? 1 : 0),
			current,
			QStringList(suggestions.begin(), suggestions.end()).join(',')));
		if (correct
			|| !weak
			|| current.compare(word->text, Qt::CaseInsensitive) != 0
			|| !Correctable(current)
			|| !PlainStyled(weak.data(), from, till)) {
			return;
		}
		const auto fix = PickCorrection(current, suggestions);
		Trace(u"fix: "_q + fix);
		if (fix.isEmpty()) {
			return;
		}
		const auto &settings = WhiteSettings::getInstance();
		weak->commitAutocorrection(
			from,
			till,
			fix,
			settings.autocorrectAnimation(),
			settings.autocorrectAnimateWholeWord());
	});
}

void Punctuate(
		not_null<Ui::InputField*> field,
		bool commas,
		bool capitalize) {
	const auto cursor = field->rawTextEdit()->textCursor();
	if (cursor.hasSelection()) {
		return;
	}
	const auto block = cursor.block();
	const auto at = cursor.position() - block.position();
	const auto edit = PunctuationEdit(
		block.text().left(at),
		commas,
		capitalize);
	if (edit && PlainStyled(
			field,
			block.position() + edit->from - 1,
			block.position() + at)) {
		Apply(field, block.position(), *edit);
	}
}

[[nodiscard]] bool InsideWord(not_null<Ui::InputField*> field) {
	const auto position = field->rawTextEdit()->textCursor().position();
	return Document(field)->characterAt(position).isLetterOrNumber();
}

struct Flags {
	bool fix = false;
	bool punctuation = false;
	bool commas = false;
	bool capitalize = false;
};

void Subscribe(not_null<Ui::InputField*> field, Fn<Flags()> flags) {
	field->autocorrectReverted() | rpl::on_next([](const QString &word) {
		Rejected().insert(word.toLower());
	}, field->lifetime());
	field->typedText() | rpl::on_next([=](const QString &typed) {
		Trace(u"typed: '%1' inside=%2"_q.arg(
			typed,
			QString::number(InsideWord(field) ? 1 : 0)));
		if (typed.size() != 1 || InsideWord(field)) {
			return;
		}
		const auto now = flags();
		if (now.punctuation) {
			Punctuate(field, now.commas, now.capitalize);
		}
		if (now.fix && IsTrigger(typed[0])) {
			FixTypo(field);
		}
	}, field->lifetime());
}

// Run with WHITEGRAM_AUTOCORRECT_SELFTEST=1, results go to log.txt.
void RunSelfTest() {
	SelfTesting = true;
	const auto report = [](bool ok, const QString &what) {
		LOG(("Whitegram autocorrect self-test: %1 %2"
			).arg(ok ? u"OK"_q : u"FAIL"_q, what));
	};
	const auto punctuated = [](
			const QString &text,
			bool commas = true,
			bool capitalize = true) {
		const auto edit = PunctuationEdit(text, commas, capitalize);
		return edit
			? (text.left(edit->from) + edit->with + text.mid(edit->till))
			: text;
	};
	const auto dotted = [](const QString &text) {
		const auto edit = FinalDotEdit(text);
		return edit
			? (text.left(edit->from) + edit->with + text.mid(edit->till))
			: text;
	};
	report(Distance(u"превет"_q, u"привет"_q) == 1, u"distance"_q);
	report(Distance(u"пирвет"_q, u"привет"_q) == 1, u"swap"_q);
	report(
		PickCorrection(u"превет"_q, { u"пребывать"_q, u"привет"_q })
			== u"привет"_q,
		u"closest"_q);
	report(
		PickCorrection(u"Превет"_q, { u"привет"_q }) == u"Привет"_q,
		u"capital"_q);
	report(
		PickCorrection(u"превет"_q, { u"privet"_q }).isEmpty(),
		u"script"_q);
	report(
		PickCorrection(u"кот"_q, { u"котлета"_q }).isEmpty(),
		u"far"_q);
	report(punctuated(u"слово ,"_q) == u"слово,"_q, u"space before"_q);
	report(punctuated(u"да,н"_q) == u"да, н"_q, u"space after"_q);
	report(punctuated(u"site.com"_q) == u"site.com"_q, u"domain"_q);
	report(punctuated(u"да  "_q) == u"да "_q, u"double space"_q);
	report(punctuated(u"привет "_q) == u"Привет "_q, u"capital"_q);
	report(
		punctuated(u"привет "_q, true, false) == u"привет "_q,
		u"no capital"_q);
	report(
		punctuated(u"да  "_q, true, false) == u"да "_q,
		u"no capital, double space"_q);
	report(
		punctuated(u"Да. нет "_q) == u"Да. Нет "_q,
		u"sentence capital"_q);
	report(
		punctuated(u"Я знаю что "_q) == u"Я знаю, что "_q,
		u"comma"_q);
	report(
		punctuated(u"Я знаю что "_q, false) == u"Я знаю что "_q,
		u"no commas"_q);
	report(
		punctuated(u"Ушёл потому что "_q) == u"Ушёл, потому что "_q,
		u"потому что"_q);
	report(
		punctuated(u"Я знаю, что "_q) == u"Я знаю, что "_q,
		u"comma present"_q);
	report(dotted(u"Привет как дела"_q) == u"Привет как дела."_q, u"dot"_q);
	report(dotted(u"Привет"_q) == u"Привет"_q, u"one word"_q);
	report(dotted(u"Как дела?"_q) == u"Как дела?"_q, u"mark"_q);
	report(
		dotted(u"Смотри https://t.me"_q) == u"Смотри https://t.me"_q,
		u"link"_q);

	const auto field = new Ui::InputField(
		nullptr,
		st::defaultInputField,
		Ui::InputField::Mode::MultiLine);
	field->resize(400, 100);
	// Settings may be off, the check turns every rule on for its own field.
	Subscribe(field, [] { return Flags{ true, true, true, true }; });
	const auto send = [=](int key, Qt::KeyboardModifiers mods, QString t) {
		auto e = QKeyEvent(QEvent::KeyPress, key, mods, t);
		QCoreApplication::sendEvent(field->rawTextEdit(), &e);
	};
	const auto type = [=](const QString &text) {
		field->setTextWithTags({});
		for (const auto ch : text) {
			const auto key = (ch == ' ') ? Qt::Key_Space : Qt::Key_unknown;
			send(key, Qt::NoModifier, QString(ch));
		}
	};
	// Spellchecker answers come asynchronously, so each check waits a bit.
	type(u"Я пишу превет "_q);
	QTimer::singleShot(1500, field, [=] {
		const auto fixed = field->getLastText();
		report(fixed == u"Я пишу привет "_q, fixed);
		send(Qt::Key_Z, Qt::ControlModifier, QString());
		const auto undone = field->getLastText();
		report(undone == u"Я пишу превет "_q, u"undo: "_q + undone);
		type(u"Тут превет "_q);
		QTimer::singleShot(1500, field, [=] {
			send(Qt::Key_Backspace, Qt::NoModifier, QString());
			const auto back = field->getLastText();
			report(back == u"Тут превет "_q, u"backspace: "_q + back);
			type(u"Снова превет "_q);
			QTimer::singleShot(1500, field, [=] {
				const auto kept = field->getLastText();
				report(kept == u"Снова превет "_q, u"rejected: "_q + kept);
				type(u"Ссылка https://exmple.com "_q);
				QTimer::singleShot(1500, field, [=] {
					const auto link = field->getLastText();
					report(
						link == u"Ссылка https://exmple.com "_q,
						u"link: "_q + link);
					Rejected().clear();
					SelfTesting = false;
					field->deleteLater();
				});
			});
		});
	});
}

} // namespace

QString PickCorrection(
		const QString &word,
		const std::vector<QString> &suggestions) {
	const auto lower = word.toLower();
	const auto script = ::Spellchecker::WordScript(word);
	const auto limit = (word.size() <= 4) ? 1 : 2;
	auto best = QString();
	auto bestDistance = limit + 1;
	for (const auto &suggestion : suggestions) {
		if (!IsLetters(suggestion)
			|| ::Spellchecker::WordScript(suggestion) != script) {
			continue;
		}
		const auto distance = Distance(lower, suggestion.toLower());
		if (distance > 0 && distance < bestDistance) {
			best = suggestion;
			bestDistance = distance;
		}
	}
	if (!best.isEmpty() && word[0].isUpper()) {
		best[0] = best[0].toUpper();
	}
	return best;
}

std::optional<TextEdit> PunctuationEdit(
		const QString &text,
		bool commas,
		bool capitalize) {
	static const auto kConjunctions = std::array{
		u"а"_q, u"но"_q, u"что"_q, u"чтобы"_q, u"если"_q, u"когда"_q,
		u"который"_q, u"которая"_q, u"которое"_q, u"которые"_q,
	};
	// "так что", "для того чтобы", "а если" take no comma inside.
	static const auto kNoCommaAfter = std::array{
		u"а"_q, u"и"_q, u"но"_q, u"или"_q, u"да"_q, u"не"_q, u"ни"_q,
		u"так"_q, u"то"_q, u"того"_q, u"чем"_q, u"вот"_q, u"только"_q,
		u"лишь"_q, u"именно"_q, u"же"_q, u"даже"_q,
	};
	const auto at = int(text.size());
	if (at < 2) {
		return std::nullopt;
	}
	const auto ch = [&](int i) {
		return (i >= 0 && i < at) ? text[i] : QChar();
	};
	const auto typed = text[at - 1];
	if (IsMark(typed) && ch(at - 2) == ' ' && ch(at - 3).isLetterOrNumber()) {
		return TextEdit{ at - 2, at - 1 };
	} else if (typed.isLetter() && IsMark(ch(at - 2)) && ch(at - 3).isLetter()) {
		// "site.com" and "a:b" stay, only "end.Next" gets a space.
		const auto mark = ch(at - 2);
		if ((mark != '.' && mark != ':') || typed.isUpper()) {
			return TextEdit{ at - 1, at - 1, u" "_q };
		}
		return std::nullopt;
	} else if (typed != ' ') {
		return std::nullopt;
	} else if (ch(at - 2) == ' ') {
		return TextEdit{ at - 2, at - 1 };
	}
	const auto wordStart = [&](int end) {
		while (end > 0 && !text[end - 1].isSpace()) {
			--end;
		}
		return end;
	};
	const auto start = wordStart(at - 1);
	auto from = start;
	auto till = at - 1;
	while (till > from && IsTrailing(text[till - 1])) {
		--till;
	}
	while (from < till && IsLeading(text[from])) {
		++from;
	}
	const auto word = text.mid(from, till - from);
	if (!IsLetters(word)) {
		return std::nullopt;
	}
	const auto before = text.left(start).trimmed();
	const auto sentenceStart = before.isEmpty()
		|| u".!?…"_q.contains(before.back());
	if (sentenceStart) {
		if (capitalize && word[0].isLower()) {
			return TextEdit{ from, from + 1, word.left(1).toUpper() };
		}
		return std::nullopt;
	} else if (!commas
		|| from != start
		|| till != at - 1
		|| !ranges::contains(kConjunctions, word)
		|| ch(start - 1) != ' '
		|| !ch(start - 2).isLetter()) {
		return std::nullopt;
	}
	const auto prevStart = wordStart(start - 1);
	const auto prev = text.mid(prevStart, start - 1 - prevStart).toLower();
	if (word == u"что"_q && prev == u"потому"_q) {
		if (ch(prevStart - 1) == ' ' && ch(prevStart - 2).isLetter()) {
			return TextEdit{ prevStart - 1, prevStart - 1, u","_q };
		}
		return std::nullopt;
	} else if (ranges::contains(kNoCommaAfter, prev)) {
		return std::nullopt;
	}
	return TextEdit{ start - 1, start - 1, u","_q };
}

std::optional<TextEdit> FinalDotEdit(const QString &text) {
	auto end = int(text.size());
	while (end > 0 && text[end - 1].isSpace()) {
		--end;
	}
	if (!end || !text[end - 1].isLetterOrNumber()) {
		return std::nullopt;
	}
	auto start = end;
	while (start > 0 && !text[start - 1].isSpace()) {
		--start;
	}
	const auto last = text.mid(start, end - start);
	const auto oneWord = text.left(start).trimmed().isEmpty();
	if (oneWord
		|| last.contains(u"://"_q)
		|| last.contains('.')
		|| last.startsWith('@')
		|| last.startsWith('#')
		|| last.startsWith('/')) {
		return std::nullopt;
	}
	return TextEdit{ end, end, u"."_q };
}

void FinishMessage(not_null<Ui::InputField*> field) {
	const auto &settings = WhiteSettings::getInstance();
	if (!settings.autoPunctuation() || !settings.autoPunctuationFinalDot()) {
		return;
	}
	// Plain text keeps one character per document position.
	const auto edit = FinalDotEdit(Document(field)->toPlainText());
	if (edit && PlainStyled(field, edit->from - 1, edit->from)) {
		Apply(field, 0, *edit);
	}
}

void Attach(not_null<Ui::InputField*> field) {
	static auto selfTested = false;
	if (!selfTested
		&& qEnvironmentVariableIsSet("WHITEGRAM_AUTOCORRECT_SELFTEST")) {
		selfTested = true;
		crl::on_main(RunSelfTest);
	}
	Subscribe(field, [] {
		const auto &settings = WhiteSettings::getInstance();
		return Flags{
			.fix = settings.autocorrectEnabled(),
			.punctuation = settings.autoPunctuation(),
			.commas = settings.autoPunctuationCommas(),
			.capitalize = settings.autoPunctuationCapitalize(),
		};
	});
}

} // namespace WhiteFeatures::Autocorrect
