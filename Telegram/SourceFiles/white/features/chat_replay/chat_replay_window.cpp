// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_replay/chat_replay_window.h"

#include "core/file_utilities.h"
#include "data/data_peer.h"
#include "data/data_thread.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_instance.h"
#include "lang_auto.h"
#include "settings/settings_common.h"
#include "ui/effects/animations.h"
#include "ui/layers/box_content.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/painter.h"
#include "ui/vertical_list.h"
#include "white/features/chat_replay/chat_replay_export.h"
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

class ReplayBox final : public Ui::BoxContent {
public:
	ReplayBox(QWidget*, not_null<PeerData*> peer, Source source);
	~ReplayBox();

protected:
	void prepare() override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	struct Export {
		std::atomic<bool> cancelled = false;
		int percent = -1;
	};

	[[nodiscard]] Look look() const;
	[[nodiscard]] QSize videoSize() const;
	[[nodiscard]] QString summary() const;
	void setupPreview(not_null<Ui::VerticalLayout*> content);
	void layoutPreview(int width);
	void setupControls(not_null<Ui::VerticalLayout*> content);
	void setupToggles(not_null<Ui::VerticalLayout*> content);
	void addToggle(
		not_null<Ui::VerticalLayout*> content,
		QString text,
		bool *value);
	void rebuild();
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

	const not_null<PeerData*> _peer;
	const Source _source;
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

};

ReplayBox::ReplayBox(QWidget*, not_null<PeerData*> peer, Source source)
: _peer(peer)
, _source(std::move(source))
, _ru(Ru()) {
	// Someone else's deleted or edited text is shown only after a click.
	_history = _source.anyHistory && !_source.theirHistory;
	_peer->loadUserpic();
	auto view = _peer->createUserpicView();
	_avatar = PeerData::GenerateUserpicImage(_peer, view, 256);
	_painter = std::make_unique<Painter>(_source.messages, look());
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
	setupToggles(content);
	setInnerWidget(std::move(owned));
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
	if (_source.anyHistory) {
		const auto changed = [](const Message &message) {
			const auto edited = (message.texts.size() > 1);
			return !message.out && (message.deleted || edited);
		};
		const auto &messages = _source.messages;
		const auto theirs = ranges::count_if(messages, changed);
		auto text = Text(
			_ru,
			"Показывать удалённые и правки",
			"Show deleted and edited");
		if (theirs) {
			text += Text(_ru, " (чужих: ", " (others': ")
				+ QString::number(theirs)
				+ ')';
		}
		addToggle(content, text, &_history);
	}
	addToggle(content, Text(_ru, "Квадрат 1:1", "Square 1:1"), &_square);
	Ui::AddSkip(content);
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
		not_null<PeerData*> peer,
		Source source) {
	if (source.messages.empty()) {
		window->showToast(Text(
			Ru(),
			"Нет загруженных сообщений для реплея.",
			"No loaded messages to replay."));
		return;
	}
	window->show(Box<ReplayBox>(peer, std::move(source)));
}

} // namespace

void ShowFrom(
		not_null<Window::SessionController*> window,
		not_null<HistoryItem*> item) {
	const auto peer = item->history()->peer;
	if (const auto topic = item->topic()) {
		const auto done = [=](Source source) {
			Show(window, peer, std::move(source));
		};
		auto &lifetime = window->lifetime();
		CollectTopic(topic, item, kFromLimit, lifetime, done);
		return;
	}
	Show(window, peer, CollectFrom(item, kFromLimit));
}

void ShowLast(
		not_null<Window::SessionController*> window,
		not_null<Data::Thread*> thread) {
	const auto history = thread->owningHistory();
	const auto peer = history->peer;
	if (const auto topic = thread->asTopic()) {
		const auto done = [=](Source source) {
			Show(window, peer, std::move(source));
		};
		auto &lifetime = window->lifetime();
		CollectTopic(topic, nullptr, kLastLimit, lifetime, done);
		return;
	}
	Show(window, peer, CollectLast(history, kLastLimit));
}

void ShowItems(
		not_null<Window::SessionController*> window,
		std::vector<not_null<HistoryItem*>> items) {
	if (items.empty()) {
		return;
	}
	const auto peer = items.front()->history()->peer;
	Show(window, peer, CollectItems(std::move(items)));
}

} // namespace WhiteFeatures::ChatReplay
