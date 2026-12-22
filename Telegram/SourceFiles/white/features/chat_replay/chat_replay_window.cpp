// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_replay/chat_replay_window.h"

#include "core/file_utilities.h"
#include "data/data_forum_topic.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_thread.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_instance.h"
#include "lang_auto.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "settings/settings_common.h"
#include "ui/boxes/calendar_box.h"
#include "ui/effects/animations.h"
#include "ui/layers/box_content.h"
#include "ui/layers/show.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/painter.h"
#include "ui/vertical_list.h"
#include "white/features/chat_replay/chat_replay_export.h"
#include "white/features/chat_replay/chat_replay_loader.h"
#include "white/features/chat_replay/chat_replay_painter.h"
#include "white/features/chat_replay/chat_replay_source.h"
#include "white/features/privacy_blur/privacy_blur.h"
#include "window/window_session_controller.h"

#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtGui/QKeyEvent>

namespace WhiteFeatures::ChatReplay {
namespace {

constexpr auto kFromLimit = 40;
constexpr auto kLastLimit = 30;
constexpr auto kRangeLimit = 100;
constexpr auto kVideoWidth = 1080;
constexpr auto kPreviewHeight = 440;
constexpr auto kFps = 30;
constexpr auto kSeekStep = crl::time(2000);
constexpr auto kSpeeds = std::array{ 1, 2, 4 };

[[nodiscard]] bool Ru() {
	return Lang::GetInstance().id().startsWith(u"ru"_q);
}

[[nodiscard]] QString Text(
		bool ru,
		const char *russian,
		const char *english) {
	return QString::fromUtf8(ru ? russian : english);
}

// 1 час, 2 часа, 5 часов.
[[nodiscard]] int RuForm(int count) {
	const auto last = count % 10;
	const auto tens = count % 100;
	return (last == 1 && tens != 11)
		? 0
		: (last >= 2 && last <= 4 && (tens < 10 || tens >= 20))
		? 1
		: 2;
}

[[nodiscard]] QString Gap(crl::time gap, bool ru) {
	struct Unit {
		int count = 0;
		std::array<const char*, 3> russian;
		const char *english = nullptr;
	};
	const auto minutes = int(gap / 60000);
	const auto hours = minutes / 60;
	const auto days = hours / 24;
	const auto unit = (days >= 2)
		? Unit{ days, { "день", "дня", "дней" }, "day" }
		: (hours >= 1)
		? Unit{ hours, { "час", "часа", "часов" }, "hour" }
		: Unit{
			std::max(minutes, 1),
			{ "минуту", "минуты", "минут" },
			"minute",
		};
	const auto count = QString::number(unit.count);
	if (ru) {
		const auto word = unit.russian[RuForm(unit.count)];
		return u"спустя "_q + count + ' ' + QString::fromUtf8(word);
	}
	const auto plural = (unit.count == 1) ? "" : "s";
	return count + ' ' + unit.english + plural + u" later"_q;
}

[[nodiscard]] QString Messages(int count, bool ru) {
	const auto number = QString::number(count);
	if (!ru) {
		return number + ((count == 1) ? " message" : " messages");
	}
	const auto forms = std::array{
		"сообщение",
		"сообщения",
		"сообщений",
	};
	return number + ' ' + QString::fromUtf8(forms[RuForm(count)]);
}

[[nodiscard]] QString When(crl::time at, bool ru) {
	const auto locale = QLocale(ru ? QLocale::Russian : QLocale::English);
	const auto date = QDateTime::fromMSecsSinceEpoch(at);
	return locale.toString(date, u"d MMMM, HH:mm"_q);
}

[[nodiscard]] QDate DateOf(TimeId at) {
	return QDateTime::fromSecsSinceEpoch(at).date();
}

[[nodiscard]] QString Day(TimeId at, bool ru) {
	const auto locale = QLocale(ru ? QLocale::Russian : QLocale::English);
	return locale.toString(DateOf(at), u"d MMMM yyyy"_q);
}

[[nodiscard]] QString PresetText(Preset preset, bool ru) {
	switch (preset) {
	case Preset::Today: return Text(ru, "Сегодня", "Today");
	case Preset::Week: return Text(ru, "Неделя", "Week");
	case Preset::Month: return Text(ru, "Месяц", "Month");
	case Preset::All: break;
	}
	return Text(ru, "Весь чат", "Whole chat");
}

// The line under the replay when a period did not fit or did not load.
[[nodiscard]] QString RangeNote(
		const RangeResult &result,
		int shown,
		bool ru) {
	const auto count = Messages(shown, ru);
	if (!result.error.isEmpty()) {
		return Text(
			ru,
			"Загрузилось не всё (%1): показаны первые %2.",
			"Not all loaded (%1): showing the first %2."
		).arg(result.error, count);
	} else if (result.flood) {
		return Text(
			ru,
			"Telegram ограничил загрузку на %1 с: "
			"показаны первые %2.",
			"Telegram limited loading for %1 s: "
			"showing the first %2."
		).arg(result.flood).arg(count);
	} else if (!result.cut) {
		return QString();
	} else if (result.total > shown) {
		return Text(
			ru,
			"Показаны первые %1 из %2 в промежутке: сузьте даты, "
			"чтобы увидеть дальше.",
			"Showing the first %1 of %2 in the period: narrow "
			"the dates to see further."
		).arg(count).arg(result.total);
	}
	return Text(
		ru,
		"Показаны первые %1, в промежутке есть ещё.",
		"Showing the first %1, the period has more."
	).arg(count);
}

struct Scope {
	not_null<History*> history;
	MsgId rootId = 0;
};

// A supergroup replays with the group it was migrated from.
[[nodiscard]] Scope ScopeOf(not_null<History*> history, MsgId rootId) {
	const auto peer = history->peer->migrateToOrMe();
	return { history->owner().history(peer), rootId };
}

class ReplayBox final : public Ui::BoxContent {
public:
	ReplayBox(QWidget*, Scope scope, Source source);
	~ReplayBox();

protected:
	void prepare() override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	struct Export {
		std::atomic<bool> cancelled = false;
		int percent = -1;
	};
	struct Period {
		Range range;
		std::optional<Preset> preset;
	};

	[[nodiscard]] Look look() const;
	[[nodiscard]] QSize videoSize() const;
	[[nodiscard]] QString summary() const;
	void setupPreview(not_null<Ui::VerticalLayout*> content);
	void layoutPreview(int width);
	void setupControls(not_null<Ui::VerticalLayout*> content);
	void setupRange(not_null<Ui::VerticalLayout*> content);
	void setupPresets(not_null<Ui::VerticalLayout*> content);
	void setupToggles(not_null<Ui::VerticalLayout*> content);
	void setupHistoryToggle(not_null<Ui::VerticalLayout*> content);
	void addToggle(
		not_null<Ui::VerticalLayout*> content,
		QString text,
		bool *value);
	void rebuild();
	void applySource();
	[[nodiscard]] QString historyText() const;
	void refreshPeriod();
	void chooseDate(bool from);
	void applyRange(Range range, std::optional<Preset> preset);
	void showLoading(RangeProgress progress);
	void applyLoaded(RangeResult result);
	void cancelLoading();
	void refreshButtons();
	void togglePlay();
	void seek(crl::time now);
	void tick(crl::time now);
	void chooseFile();
	void startExport(const QString &path);
	void showProgress(int percent);
	void finishExport(const Encoded &result);
	void paintPreview();
	void paintPlay();
	void paintSpeed();
	void paintChip(not_null<Ui::AbstractButton*> chip, Preset preset);

	const Scope _scope;
	const not_null<PeerData*> _peer;
	Source _source;
	const bool _ru = false;
	QImage _avatar;
	bool _hideNames = true;
	bool _blurMedia = true;
	bool _history = false;
	bool _square = false;
	std::unique_ptr<Painter> _painter;
	Ui::RpWidget *_holder = nullptr;
	Ui::RpWidget *_preview = nullptr;
	Ui::AbstractButton *_play = nullptr;
	Ui::AbstractButton *_speed = nullptr;
	Ui::MediaSlider *_slider = nullptr;
	Ui::Animations::Basic _animation;
	rpl::variable<QString> _status;
	QImage _frame;
	crl::time _now = 0;
	crl::time _last = 0;
	int _speedIndex = 0;
	bool _playing = true;
	bool _seeking = false;
	std::shared_ptr<Export> _export;
	Period _shown;
	Period _period;
	QString _rangeNote;
	std::unique_ptr<RangeLoader> _loader;
	std::vector<not_null<Ui::AbstractButton*>> _chips;
	rpl::variable<QString> _fromText;
	rpl::variable<QString> _tillText;
	rpl::variable<QString> _historyText;
	rpl::variable<bool> _historyOn;
	rpl::variable<bool> _historyShown;

};

ReplayBox::ReplayBox(QWidget*, Scope scope, Source source)
: _scope(scope)
, _peer(scope.history->peer)
, _source(std::move(source))
, _ru(Ru()) {
	_peer->loadUserpic();
	auto view = _peer->createUserpicView();
	_avatar = PeerData::GenerateUserpicImage(_peer, view, 256);
	const auto &messages = _source.messages;
	const auto first = TimeId(messages.front().sent / 1000);
	const auto last = TimeId(messages.back().sent / 1000);
	_shown = _period = { DaysRange(DateOf(first), DateOf(last)) };
	refreshPeriod();
	applySource();
	_animation.init([=](crl::time now) { tick(now); });
}

ReplayBox::~ReplayBox() {
	if (_export) {
		_export->cancelled = true;
	}
}

Look ReplayBox::look() const {
	const auto ru = _ru;
	const auto group = !_peer->isUser();
	const auto hidden = group
		? Text(ru, "Группа", "Group")
		: Text(ru, "Собеседник", "Contact");
	return {
		.title = _hideNames ? hidden : _peer->name(),
		.avatar = _hideNames ? QImage() : _avatar,
		.group = group,
		.history = _history,
		.hideNames = _hideNames,
		.blurMedia = _blurMedia,
		.font = st::normalFont->f.family(),
		.edited = Text(ru, "изменено", "edited"),
		.deleted = Text(ru, "удалено", "deleted"),
		.typing = Text(ru, "печатает…", "typing…"),
		.member = [=](int index) {
			const auto name = Text(ru, "Участник", "Member");
			return name + ' ' + QString::number(index + 1);
		},
		.gap = [=](crl::time gap) { return Gap(gap, ru); },
		.date = [=](crl::time at) { return When(at, ru); },
	};
}

QSize ReplayBox::videoSize() const {
	const auto height = _square ? kVideoWidth : (kVideoWidth * 16 / 9);
	return QSize(kVideoWidth, height);
}

QString ReplayBox::summary() const {
	const auto &messages = _source.messages;
	auto result = Messages(int(messages.size()), _ru);
	if (!messages.empty()) {
		const auto from = When(messages.front().sent, _ru);
		const auto till = When(messages.back().sent, _ru);
		result += u" · "_q + from + u" – "_q + till;
	}
	if (_source.cut) {
		const auto cut = Text(
			_ru,
			"Дальше не загружено: пролистайте чат вниз "
			"и откройте снова.",
			"Newer messages are not loaded: scroll the chat "
			"down and open again.");
		result += '\n' + cut;
	}
	if (!_rangeNote.isEmpty()) {
		result += '\n' + _rangeNote;
	}
	return result;
}

void ReplayBox::prepare() {
	setTitle(rpl::single(Text(_ru, "Реплей чата", "Chat replay")));

	auto owned = object_ptr<Ui::VerticalLayout>(this);
	const auto content = owned.data();
	setupPreview(content);
	setupControls(content);
	content->add(
		object_ptr<Ui::FlatLabel>(
			content,
			_status.value(),
			st::boxDividerLabel),
		st::boxRowPadding);
	_status = summary();
	setupRange(content);
	setupToggles(content);
	setInnerWidget(std::move(owned));
	// Requests belong to this session: stop them before it goes away.
	_peer->session().account().sessionChanges(
	) | rpl::on_next([=](Main::Session*) {
		_loader = nullptr;
		closeBox();
	}, lifetime());
	setDimensionsToContent(st::boxWideWidth, content);
	refreshButtons();
	_animation.start();
}

void ReplayBox::setupPreview(not_null<Ui::VerticalLayout*> content) {
	_holder = content->add(object_ptr<Ui::RpWidget>(content));
	_preview = Ui::CreateChild<Ui::RpWidget>(_holder);
	PrivacyBlur::Watch(_preview, PrivacyBlur::Part::Messages);
	_holder->widthValue() | rpl::on_next([=](int width) {
		layoutPreview(width);
	}, _holder->lifetime());
	_preview->paintRequest() | rpl::on_next([=] {
		paintPreview();
	}, _preview->lifetime());
}

void ReplayBox::layoutPreview(int width) {
	const auto skip = st::boxRowPadding.left();
	const auto video = videoSize();
	const auto most = style::ConvertScale(kPreviewHeight);
	const auto inner = std::min(
		width - 2 * skip,
		most * video.width() / video.height());
	const auto height = inner * video.height() / video.width();
	_preview->setGeometry((width - inner) / 2, skip / 2, inner, height);
	_holder->resize(width, height + skip);
}

void ReplayBox::setupControls(not_null<Ui::VerticalLayout*> content) {
	const auto size = st::defaultContinuousSlider.seekSize.height() * 3;
	const auto row = content->add(object_ptr<Ui::RpWidget>(content));
	row->resize(st::boxWideWidth, size + st::boxRowPadding.left() / 2);
	_play = Ui::CreateChild<Ui::AbstractButton>(row);
	_speed = Ui::CreateChild<Ui::AbstractButton>(row);
	_slider = Ui::CreateChild<Ui::MediaSlider>(
		row,
		st::defaultContinuousSlider);
	_play->setClickedCallback([=] { togglePlay(); });
	_speed->setClickedCallback([=] {
		_speedIndex = (_speedIndex + 1) % int(kSpeeds.size());
		_speed->update();
	});
	_play->paintRequest() | rpl::on_next([=] {
		paintPlay();
	}, _play->lifetime());
	_speed->paintRequest() | rpl::on_next([=] {
		paintSpeed();
	}, _speed->lifetime());
	_slider->setChangeProgressCallback([=](float64 value) {
		_seeking = true;
		seek(crl::time(value * _painter->duration()));
	});
	_slider->setChangeFinishedCallback([=](float64 value) {
		_seeking = false;
		seek(crl::time(value * _painter->duration()));
	});
	row->widthValue() | rpl::on_next([=](int width) {
		const auto skip = st::boxRowPadding.left();
		const auto seek = st::defaultContinuousSlider.seekSize;
		_play->setGeometry(skip, 0, size, size);
		_speed->setGeometry(width - skip - size, 0, size, size);
		const auto left = skip + size + skip / 2;
		_slider->setGeometry(
			left,
			(size - seek.height()) / 2,
			width - 2 * left,
			seek.height());
	}, row->lifetime());
}

void ReplayBox::addToggle(
		not_null<Ui::VerticalLayout*> content,
		QString text,
		bool *value) {
	Settings::AddButtonWithIcon(
		content,
		rpl::single(std::move(text)),
		st::settingsButtonNoIcon
	)->toggleOn(rpl::single(*value))->toggledValue(
	) | rpl::skip(1) | rpl::on_next([=](bool toggled) {
		*value = toggled;
		rebuild();
	}, content->lifetime());
}

void ReplayBox::setupToggles(not_null<Ui::VerticalLayout*> content) {
	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(
		content,
		rpl::single(Text(_ru, "Что будет в видео", "In the video")));
	addToggle(
		content,
		Text(_ru, "Скрыть имена и аватарки", "Hide names and photos"),
		&_hideNames);
	addToggle(
		content,
		Text(_ru, "Размыть медиа", "Blur media"),
		&_blurMedia);
	setupHistoryToggle(content);
	addToggle(content, Text(_ru, "Квадрат 1:1", "Square 1:1"), &_square);
	Ui::AddSkip(content);
}

void ReplayBox::setupHistoryToggle(not_null<Ui::VerticalLayout*> content) {
	const auto wrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			content,
			object_ptr<Ui::VerticalLayout>(content)));
	const auto inner = wrap->entity();
	Settings::AddButtonWithIcon(
		inner,
		_historyText.value(),
		st::settingsButtonNoIcon
	)->toggleOn(_historyOn.value())->toggledValue(
	) | rpl::skip(1) | rpl::on_next([=](bool toggled) {
		if (_history != toggled) {
			_history = toggled;
			rebuild();
		}
	}, inner->lifetime());
	wrap->toggleOn(_historyShown.value());
}

QString ReplayBox::historyText() const {
	const auto changed = [](const Message &message) {
		const auto edited = (message.texts.size() > 1);
		return !message.out && (message.deleted || edited);
	};
	const auto theirs = ranges::count_if(_source.messages, changed);
	auto result = Text(
		_ru,
		"Показывать удалённые и правки",
		"Show deleted and edited");
	if (theirs) {
		result += Text(_ru, " (чужих: ", " (others': ")
			+ QString::number(theirs)
			+ ')';
	}
	return result;
}

void ReplayBox::setupRange(not_null<Ui::VerticalLayout*> content) {
	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(
		content,
		rpl::single(Text(_ru, "Промежуток", "Period")));
	if (!CanLoadRange(_peer)) {
		content->add(
			object_ptr<Ui::FlatLabel>(
				content,
				Text(
					_ru,
					"Нет доступа к истории чата: "
					"промежуток не выбрать.",
					"No access to the chat history: "
					"no period to pick."),
				st::boxDividerLabel),
			st::boxRowPadding);
		return;
	}
	setupPresets(content);
	const auto add = [&](QString text, rpl::producer<QString> value) {
		return Settings::AddButtonWithLabel(
			content,
			rpl::single(std::move(text)),
			std::move(value),
			st::settingsButtonNoIcon);
	};
	const auto from = add(Text(_ru, "С", "From"), _fromText.value());
	from->setClickedCallback([=] { chooseDate(true); });
	const auto till = add(Text(_ru, "По", "Till"), _tillText.value());
	till->setClickedCallback([=] { chooseDate(false); });
}

void ReplayBox::setupPresets(not_null<Ui::VerticalLayout*> content) {
	const auto skip = st::boxRowPadding.left();
	const auto height = st::normalFont->height * 2;
	const auto row = content->add(object_ptr<Ui::RpWidget>(content));
	row->resize(st::boxWideWidth, height + skip / 2);
	const auto presets = {
		Preset::Today,
		Preset::Week,
		Preset::Month,
		Preset::All,
	};
	for (const auto preset : presets) {
		const auto chip = Ui::CreateChild<Ui::AbstractButton>(row);
		chip->setClickedCallback([=] {
			const auto today = QDate::currentDate();
			applyRange(PresetRange(preset, today), preset);
		});
		chip->paintRequest() | rpl::on_next([=] {
			paintChip(chip, preset);
		}, chip->lifetime());
		_chips.push_back(chip);
	}
	row->widthValue() | rpl::on_next([=](int width) {
		const auto count = int(_chips.size());
		const auto gap = skip / 2;
		const auto free = width - 2 * skip - (count - 1) * gap;
		const auto each = free / count;
		for (auto i = 0; i != count; ++i) {
			const auto left = skip + i * (each + gap);
			_chips[i]->setGeometry(left, 0, each, height);
		}
	}, row->lifetime());
}

void ReplayBox::refreshPeriod() {
	const auto &range = _period.range;
	_fromText = range.from
		? Day(range.from, _ru)
		: Text(_ru, "начало чата", "the chat start");
	_tillText = Day(range.till, _ru);
	for (const auto &chip : _chips) {
		chip->update();
	}
}

void ReplayBox::chooseDate(bool from) {
	const auto today = QDate::currentDate();
	const auto at = from ? _period.range.from : _period.range.till;
	const auto current = at ? DateOf(at) : today;
	const auto callback = [=](QDate date, Fn<void()> close) {
		const auto day = DaysRange(date, date);
		auto range = _period.range;
		if (from) {
			range.from = day.from;
			range.till = std::max(range.till, day.till);
		} else {
			range.till = day.till;
			range.from = std::min(range.from, day.from);
		}
		close();
		applyRange(range, std::nullopt);
	};
	uiShow()->showBox(Box<Ui::CalendarBox>(Ui::CalendarBoxArgs{
		.month = current,
		.highlighted = current,
		.callback = crl::guard(this, callback),
		.maxDate = today,
	}));
}

void ReplayBox::applyRange(Range range, std::optional<Preset> preset) {
	if (_export) {
		return;
	}
	_period = { range, preset };
	refreshPeriod();
	_loader = std::make_unique<RangeLoader>(
		_scope.history,
		_scope.rootId,
		range,
		kRangeLimit,
		[=](RangeProgress progress) { showLoading(progress); },
		[=](RangeResult result) { applyLoaded(std::move(result)); });
	showLoading({});
	refreshButtons();
}

void ReplayBox::showLoading(RangeProgress progress) {
	auto text = Text(_ru, "Загружаю сообщения…", "Loading messages…");
	if (progress.found) {
		const auto found = std::min(progress.found, kRangeLimit);
		text += ' ' + QString::number(found);
	}
	if (progress.wait) {
		const auto wait = Text(
			_ru,
			"Telegram просит подождать %1 с.",
			"Telegram asks to wait %1 s.");
		text += ' ' + wait.arg(progress.wait);
	}
	_status = text;
}

void ReplayBox::applyLoaded(RangeResult result) {
	_loader = nullptr;
	const auto owner = &_scope.history->owner();
	auto items = std::vector<not_null<HistoryItem*>>();
	for (const auto &id : result.ids) {
		if (const auto item = owner->message(id)) {
			items.push_back(item);
		}
	}
	if (items.empty()) {
		// Nothing to show: keep the replay and its period.
		auto reason = Text(
			_ru,
			"За этот промежуток сообщений нет.",
			"There are no messages in this period.");
		if (!result.error.isEmpty()) {
			const auto failed = Text(
				_ru,
				"Не удалось загрузить промежуток: %1",
				"Could not load the period: %1");
			reason = failed.arg(result.error);
		} else if (result.flood) {
			const auto wait = Text(
				_ru,
				"Telegram просит подождать %1 с.",
				"Telegram asks to wait %1 s.");
			reason = wait.arg(result.flood);
		}
		cancelLoading();
		showToast(reason);
		return;
	}
	const auto shown = int(items.size());
	_source = CollectRange(std::move(items));
	_shown = _period;
	_rangeNote = RangeNote(result, shown, _ru);
	applySource();
	_status = summary();
	refreshButtons();
}

void ReplayBox::cancelLoading() {
	_loader = nullptr;
	_period = _shown;
	refreshPeriod();
	_status = summary();
	refreshButtons();
}

void ReplayBox::applySource() {
	// Someone else's deleted or edited text is shown only after a click.
	_history = _source.anyHistory && !_source.theirHistory;
	_historyText = historyText();
	_historyShown = _source.anyHistory;
	_historyOn = _history;
	_now = 0;
	_painter = std::make_unique<Painter>(_source.messages, look());
	if (_preview) {
		_preview->update();
	}
}

void ReplayBox::rebuild() {
	_painter = std::make_unique<Painter>(_source.messages, look());
	_now = std::min(_now, _painter->duration());
	layoutPreview(_holder->width());
	_preview->update();
}

void ReplayBox::refreshButtons() {
	clearButtons();
	if (_export) {
		addButton(tr::lng_cancel(), [=] {
			if (_export) {
				_export->cancelled = true;
			}
		});
		return;
	} else if (_loader) {
		const auto stop = [=] {
			crl::on_main(this, [=] { cancelLoading(); });
		};
		const auto label = Text(
			_ru,
			"Остановить загрузку",
			"Stop loading");
		addButton(rpl::single(label), stop);
		addButton(tr::lng_close(), [=] { closeBox(); });
		return;
	}
	addButton(
		rpl::single(Text(_ru, "Сохранить видео", "Save video")),
		[=] { chooseFile(); });
	addButton(tr::lng_close(), [=] { closeBox(); });
}

void ReplayBox::togglePlay() {
	_playing = !_playing;
	if (_playing && _now >= _painter->duration()) {
		_now = 0;
	}
	_play->update();
}

void ReplayBox::seek(crl::time now) {
	_now = std::clamp(now, crl::time(0), _painter->duration());
	_preview->update();
}

void ReplayBox::tick(crl::time now) {
	const auto passed = _last ? (now - _last) : crl::time(0);
	_last = now;
	if (_playing && !_seeking && !_export) {
		_now += passed * kSpeeds[_speedIndex];
		if (_now > _painter->duration()) {
			_now = 0;
		}
		_preview->update();
	}
	if (!_seeking) {
		const auto duration = _painter->duration();
		_slider->setValue(duration ? (float64(_now) / duration) : 0.);
	}
}

void ReplayBox::chooseFile() {
	if (_export) {
		return;
	}
	const auto name = filedialogDefaultName(
		u"whitegram_replay"_q,
		u".mp4"_q);
	FileDialog::GetWritePath(
		this,
		Text(_ru, "Сохранить видео", "Save video"),
		u"MP4 (*.mp4)"_q,
		name,
		crl::guard(this, [=](QString &&path) { startExport(path); }));
}

// The file is written only where the user chose, nothing leaves the device.
void ReplayBox::startExport(const QString &path) {
	if (_export || path.isEmpty()) {
		return;
	}
	const auto state = std::make_shared<Export>();
	_export = state;
	refreshButtons();
	_status = Text(_ru, "Сохраняю видео…", "Saving the video…");

	const auto weak = QPointer<ReplayBox>(this);
	const auto size = videoSize();
	const auto progress = [=](float value) {
		const auto percent = int(value * 100);
		if (percent != state->percent) {
			state->percent = percent;
			crl::on_main(weak, [=] { showProgress(percent); });
		}
		return !state->cancelled.load();
	};
	crl::async([=, messages = _source.messages, look = look()] {
		auto painter = Painter(messages, look);
		const auto paint = [&](QImage &frame, crl::time now) {
			painter.paint(frame, now);
		};
		const auto result = Encode({
			.path = path,
			.size = size,
			.fps = kFps,
			.duration = painter.duration(),
			.paint = paint,
			.progress = progress,
		});
		crl::on_main(weak, [=] { finishExport(result); });
	});
}

void ReplayBox::showProgress(int percent) {
	const auto text = Text(_ru, "Сохраняю видео…", "Saving the video…");
	_status = text + ' ' + QString::number(percent) + '%';
}

void ReplayBox::finishExport(const Encoded &result) {
	_export = nullptr;
	_status = summary();
	refreshButtons();
	if (result.done) {
		showToast(Text(_ru, "Видео сохранено.", "Video saved."));
	} else if (!result.cancelled) {
		const auto text = Text(
			_ru,
			"Не удалось сохранить видео: %1",
			"Could not save the video: %1");
		showToast(text.arg(result.error));
	}
}

void ReplayBox::paintPreview() {
	const auto ratio = style::DevicePixelRatio();
	const auto size = _preview->size() * ratio;
	if (_frame.size() != size) {
		_frame = QImage(size, QImage::Format_ARGB32_Premultiplied);
	}
	_painter->paint(_frame, _now);

	auto p = QPainter(_preview);
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = st::boxRadius;
	auto path = QPainterPath();
	path.addRoundedRect(_preview->rect(), radius, radius);
	p.setClipPath(path);
	p.drawImage(_preview->rect(), _frame);
}

void ReplayBox::paintPlay() {
	auto p = QPainter(_play);
	auto hq = PainterHighQualityEnabler(p);
	const auto size = _play->width();
	p.setPen(Qt::NoPen);
	const auto over = _play->isOver();
	p.setBrush(over ? st::activeButtonBgOver : st::activeButtonBg);
	p.drawEllipse(_play->rect());
	p.setBrush(st::activeButtonFg);
	const auto unit = size / 8.;
	p.translate(size / 2., size / 2.);
	if (_playing) {
		const auto radius = unit / 4;
		auto bar = QRectF(-1.6 * unit, -1.8 * unit, unit, 3.6 * unit);
		p.drawRoundedRect(bar, radius, radius);
		bar.translate(2.2 * unit, 0.);
		p.drawRoundedRect(bar, radius, radius);
	} else {
		const auto triangle = std::array{
			QPointF(-1.2 * unit, -2. * unit),
			QPointF(2. * unit, 0.),
			QPointF(-1.2 * unit, 2. * unit),
		};
		p.drawPolygon(triangle.data(), int(triangle.size()));
	}
}

void ReplayBox::paintSpeed() {
	auto p = QPainter(_speed);
	p.setFont(st::semiboldFont);
	const auto over = _speed->isOver();
	p.setPen(over ? st::windowActiveTextFg : st::windowSubTextFg);
	const auto text = u"x"_q + QString::number(kSpeeds[_speedIndex]);
	p.drawText(_speed->rect(), Qt::AlignCenter, text);
}

void ReplayBox::paintChip(
		not_null<Ui::AbstractButton*> chip,
		Preset preset) {
	auto p = QPainter(chip);
	auto hq = PainterHighQualityEnabler(p);
	const auto active = (_period.preset == preset);
	const auto rect = chip->rect();
	const auto radius = rect.height() / 2.;
	p.setPen(Qt::NoPen);
	p.setBrush(active
		? st::activeButtonBg
		: chip->isOver()
		? st::windowBgRipple
		: st::windowBgOver);
	p.drawRoundedRect(rect, radius, radius);
	p.setFont(active ? st::semiboldFont : st::normalFont);
	p.setPen(active ? st::activeButtonFg : st::windowFg);
	p.drawText(rect, Qt::AlignCenter, PresetText(preset, _ru));
}

void ReplayBox::keyPressEvent(QKeyEvent *e) {
	switch (e->key()) {
	case Qt::Key_Space: togglePlay(); return;
	case Qt::Key_Left: seek(_now - kSeekStep); return;
	case Qt::Key_Right: seek(_now + kSeekStep); return;
	}
	BoxContent::keyPressEvent(e);
}

void Show(
		not_null<Window::SessionController*> window,
		Scope scope,
		Source source) {
	if (source.messages.empty()) {
		window->showToast(Text(
			Ru(),
			"Нет загруженных сообщений для реплея.",
			"No loaded messages to replay."));
		return;
	}
	window->show(Box<ReplayBox>(scope, std::move(source)));
}

} // namespace

void ShowFrom(
		not_null<Window::SessionController*> window,
		not_null<HistoryItem*> item) {
	const auto topic = item->topic();
	const auto rootId = topic ? topic->rootId() : MsgId();
	const auto scope = ScopeOf(item->history(), rootId);
	if (topic) {
		const auto done = [=](Source source) {
			Show(window, scope, std::move(source));
		};
		auto &lifetime = window->lifetime();
		CollectTopic(topic, item, kFromLimit, lifetime, done);
		return;
	}
	Show(window, scope, CollectFrom(item, kFromLimit));
}

void ShowLast(
		not_null<Window::SessionController*> window,
		not_null<Data::Thread*> thread) {
	const auto history = thread->owningHistory();
	const auto topic = thread->asTopic();
	const auto rootId = topic ? topic->rootId() : MsgId();
	const auto scope = ScopeOf(history, rootId);
	if (topic) {
		const auto done = [=](Source source) {
			Show(window, scope, std::move(source));
		};
		auto &lifetime = window->lifetime();
		CollectTopic(topic, nullptr, kLastLimit, lifetime, done);
		return;
	}
	Show(window, scope, CollectLast(history, kLastLimit));
}

void ShowItems(
		not_null<Window::SessionController*> window,
		std::vector<not_null<HistoryItem*>> items) {
	if (items.empty()) {
		window->showToast(Text(
			Ru(),
			"Среди выделенных нет сообщений для реплея.",
			"No messages to replay in the selection."));
		return;
	}
	// A selection inside one topic keeps the period to that topic.
	const auto topic = items.front()->topic();
	const auto same = [&](not_null<HistoryItem*> item) {
		return item->topic() == topic;
	};
	const auto rootId = (topic && ranges::all_of(items, same))
		? topic->rootId()
		: MsgId();
	const auto scope = ScopeOf(items.front()->history(), rootId);
	Show(window, scope, CollectItems(std::move(items)));
}

} // namespace WhiteFeatures::ChatReplay
