// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_wrapped/chat_wrapped_box.h"

#include "base/unixtime.h"
#include "core/file_utilities.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "settings.h"
#include "ui/effects/animations.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/emoji_config.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/userpic_view.h"
#include "white/features/chat_wrapped/chat_wrapped_card.h"
#include "white/features/chat_wrapped/chat_wrapped_loader.h"
#include "white/features/chat_wrapped/chat_wrapped_panel.h"
#include "white/features/chat_wrapped/chat_wrapped_style.h"
#include "white/features/privacy_blur/privacy_blur.h"
#include "window/window_session_controller.h"

#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"

#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QImageReader>
#include <QtGui/QMouseEvent>

namespace WhiteFeatures::ChatWrapped {
namespace {

constexpr auto kYear = TimeId(365 * 24 * 3600);
constexpr auto kFaces = 6;
constexpr auto kUserpicSize = 256;
constexpr auto kAppear = crl::time(900);
constexpr auto kScan = crl::time(2400);
constexpr auto kPreviewHeight = 420;
constexpr auto kSquareWidth = 316;
constexpr auto kDotsHeight = 28;
constexpr auto kRadius = 12;
constexpr auto kPictureSide = 2400;
// Before this the speed of reading is too noisy to promise a time.
constexpr auto kEstimateAfter = crl::time(3000);

enum class Period {
	Year,
	All,
};

struct State {
	Period period = Period::Year;
	std::unique_ptr<Loader> loader;
	Progress progress;
	crl::time started = 0;
	Loaded loaded;
	Card card;
	Saved saved;
	Style style;
	int tab = 0;
	QImage picture;
	uint32 avatar = 0;
	std::vector<Ui::PeerUserpicView> views;
	Ui::PeerUserpicView chatView;
	Format format = Format::Story;
	int slide = 0;
	bool waiting = false;
};

[[nodiscard]] QString StylePath() {
	return cWorkingDir() + u"tdata/chat_wrapped.json"_q;
}

// Big pictures are cut down: the card is 1080 px wide anyway.
[[nodiscard]] QImage ReadPicture(const QString &path) {
	if (path.isEmpty()) {
		return QImage();
	}
	auto reader = QImageReader(path);
	reader.setAutoTransform(true);
	const auto size = reader.size();
	if (size.width() > kPictureSide || size.height() > kPictureSide) {
		reader.setScaledSize(size.scaled(
			kPictureSide,
			kPictureSide,
			Qt::KeepAspectRatio));
	}
	return reader.read().convertToFormat(
		QImage::Format_ARGB32_Premultiplied);
}

// Names, labels and the group words choice are made anew for every chat.
void Remember(not_null<State*> state, bool group) {
	auto last = state->style;
	last.names = Names::Real;
	last.myLabel = last.theirLabel = QString();
	if (group) {
		const auto words = BlockOn(state->saved.last, Block::Words);
		SetBlockOn(last, Block::Words, words);
	}
	if (!(last == state->saved.last)) {
		state->saved.last = last;
		[[maybe_unused]] const auto ok = Store(
			StylePath(),
			state->saved);
	}
}

[[nodiscard]] QString Number(qint64 value) {
	return QString::number(value);
}

[[nodiscard]] QString Clock(qint64 date) {
	return QLocale().toString(
		base::unixtime::parse(TimeId(date)).time(),
		QLocale::ShortFormat);
}

[[nodiscard]] QString Duration(qint64 seconds) {
	if (seconds < 60) {
		return tr::white_ChatWrappedSeconds(
			tr::now,
			lt_number,
			Number(seconds));
	} else if (seconds < 3600) {
		return tr::white_ChatWrappedMinutes(
			tr::now,
			lt_number,
			Number(seconds / 60));
	}
	const auto minutes = (seconds % 3600) / 60;
	return minutes
		? tr::white_ChatWrappedHoursMinutes(
			tr::now,
			lt_hours,
			Number(seconds / 3600),
			lt_minutes,
			Number(minutes))
		: tr::white_ChatWrappedHours(
			tr::now,
			lt_number,
			Number(seconds / 3600));
}

[[nodiscard]] Phrases MakePhrases(bool group, Period period, bool truncated) {
	const auto messages = [](int count) {
		return tr::white_ChatWrappedMessages(
			tr::now,
			lt_count_decimal,
			count);
	};
	auto result = Phrases();
	result.brand = u"WHITEGRAM"_q;
	result.tagline = tr::white_ChatWrappedTagline(tr::now);
	result.coverLabel = group
		? tr::white_ChatWrappedGroupAlive(tr::now)
		: tr::white_ChatWrappedTogether(tr::now);
	result.days = [](int count) {
		return tr::white_ChatWrappedDays(
			tr::now,
			lt_count_decimal,
			count);
	};
	result.since = [](QDate date) {
		return tr::white_ChatWrappedSince(
			tr::now,
			lt_date,
			langDayOfMonthFull(date));
	};
	result.messages = messages;
	result.period = truncated
		? tr::white_ChatWrappedPeriodLast(tr::now)
		: (period == Period::Year)
		? tr::white_ChatWrappedPeriodYear(tr::now)
		: tr::white_ChatWrappedPeriodAll(tr::now);
	result.talkTitle = tr::white_ChatWrappedTalkTitle(tr::now);
	result.firstLabel = tr::white_ChatWrappedFirstLabel(tr::now);
	result.firstShare = [](int percent) {
		return tr::white_ChatWrappedFirstShare(
			tr::now,
			lt_percent,
			Number(percent));
	};
	result.others = [](int count) {
		return tr::white_ChatWrappedOthers(
			tr::now,
			lt_count_decimal,
			count);
	};
	result.perDay = tr::white_ChatWrappedPerDay(tr::now);
	result.rhythmTitle = tr::white_ChatWrappedRhythmTitle(tr::now);
	result.peak = tr::white_ChatWrappedPeak(tr::now);
	result.busiestDay = [](QDate date, int count) {
		return tr::white_ChatWrappedBusiestDay(
			tr::now,
			lt_count_decimal,
			count,
			lt_date,
			langDayOfMonthFull(date));
	};
	result.streak = [](int count) {
		return tr::white_ChatWrappedStreak(
			tr::now,
			lt_count_decimal,
			count);
	};
	result.speedTitle = tr::white_ChatWrappedSpeedTitle(tr::now);
	result.repliesIn = tr::white_ChatWrappedRepliesIn(tr::now);
	result.longestTitle = tr::white_ChatWrappedLongest(tr::now);
	result.duration = Duration;
	result.span = [](qint64 start, qint64 end) {
		const auto day = base::unixtime::parse(TimeId(start)).date();
		return tr::white_ChatWrappedSpan(
			tr::now,
			lt_date,
			langDayOfMonthFull(day),
			lt_from,
			Clock(start),
			lt_till,
			Clock(end));
	};
	result.longestMessages = messages;
	result.nightTitle = tr::white_ChatWrappedNight(tr::now);
	result.nightShare = [](int percent) {
		return tr::white_ChatWrappedNightShare(
			tr::now,
			lt_percent,
			Number(percent));
	};
	result.wordsTitle = tr::white_ChatWrappedWordsTitle(tr::now);
	result.emojiTitle = tr::white_ChatWrappedEmojiTitle(tr::now);
	result.laughs = [](int count) {
		return tr::white_ChatWrappedLaughs(
			tr::now,
			lt_count_decimal,
			count);
	};
	result.mediaTitle = tr::white_ChatWrappedMediaTitle(tr::now);
	result.voices = [](int count) {
		return tr::white_ChatWrappedVoices(
			tr::now,
			lt_count_decimal,
			count);
	};
	result.rounds = [](int count) {
		return tr::white_ChatWrappedRounds(
			tr::now,
			lt_count_decimal,
			count);
	};
	result.photos = [](int count) {
		return tr::white_ChatWrappedPhotos(
			tr::now,
			lt_count_decimal,
			count);
	};
	result.videos = [](int count) {
		return tr::white_ChatWrappedVideos(
			tr::now,
			lt_count_decimal,
			count);
	};
	result.stickers = [](int count) {
		return tr::white_ChatWrappedStickers(
			tr::now,
			lt_count_decimal,
			count);
	};
	result.topSticker = tr::white_ChatWrappedTopSticker(tr::now);
	return result;
}

void DrawEmoji(QPainter &p, const QString &text, QRect rect) {
	const auto emoji = Ui::Emoji::Find(text);
	const auto &images = Ui::Emoji::SourceImages();
	if (emoji && images && images->ensureLoaded()) {
		images->draw(p, emoji, rect.width(), rect.x(), rect.y());
	}
}

[[nodiscard]] std::vector<Face> MakeFaces(
		not_null<PeerData*> peer,
		not_null<State*> state) {
	const auto session = &peer->session();
	const auto self = session->userPeerId().value;
	const auto &people = state->loaded.stats.people;
	const auto count = std::min(int(people.size()), kFaces);
	auto result = std::vector<Face>(count);
	state->views.resize(count);
	state->waiting = false;
	const auto &style = state->style;
	const auto hidden = (style.names == Names::Hidden) || !peer->isUser();
	for (auto i = 0; i != count; ++i) {
		const auto author = people[i].author;
		auto &face = result[i];
		if (style.names != Names::Real && hidden) {
			face.name = !peer->isUser()
				? tr::white_ChatWrappedMember(
					tr::now,
					lt_number,
					Number(i + 1))
				: (author == self)
				? tr::white_ChatWrappedYou(tr::now)
				: tr::white_ChatWrappedThem(tr::now);
			continue;
		}
		const auto who = session->data().peerLoaded(
			PeerId(PeerIdHelper(author)));
		if (!who) {
			continue;
		}
		const auto label = (author == self)
			? style.myLabel
			: style.theirLabel;
		face.name = (style.names == Names::Custom && !label.isEmpty())
			? label
			: who->shortName();
		if (const auto image = who->userpicCloudImage(
				state->views[i])) {
			face.userpic = image->scaled(
				QSize(kUserpicSize, kUserpicSize),
				Qt::KeepAspectRatioByExpanding,
				Qt::SmoothTransformation);
		} else if (who->hasUserpic()) {
			state->waiting = true;
		}
	}
	return result;
}

// The chat's own userpic gives the accent of the avatar theme.
void UpdateAvatar(not_null<PeerData*> peer, not_null<State*> state) {
	if (const auto image = peer->userpicCloudImage(state->chatView)) {
		state->avatar = AccentFrom(*image);
	} else if (peer->hasUserpic()) {
		state->waiting = true;
	}
}

[[nodiscard]] Card MakeCard(
		not_null<PeerData*> peer,
		not_null<State*> state) {
	const auto &style = state->style;
	auto result = Card();
	result.stats = state->loaded.stats;
	result.group = !peer->isUser();
	result.title = !result.group
		? QString()
		: (style.names == Names::Hidden)
		? tr::white_ChatWrappedGroup(tr::now)
		: peer->name();
	result.phrases = MakePhrases(
		result.group,
		state->period,
		state->loaded.truncated);
	if (!style.title.isEmpty()) {
		result.phrases.coverLabel = style.title;
	}
	if (!style.caption.isEmpty()) {
		result.phrases.tagline = style.caption;
	}
	result.drawEmoji = DrawEmoji;
	result.faces = MakeFaces(peer, state);
	UpdateAvatar(peer, state);
	result.look = MakeLook(
		style,
		state->avatar,
		state->picture,
		st::normalFont->f.family());
	return result;
}

[[nodiscard]] Slide CurrentSlide(not_null<State*> state) {
	const auto slides = Slides(state->card);
	state->slide = std::clamp(state->slide, 0, int(slides.size()) - 1);
	return slides[state->slide];
}

// Draws an image of device pixels, rounded, into a rect of logical ones.
void DrawRounded(QPainter &p, QRect rect, const QImage &image) {
	const auto ratio = float64(style::DevicePixelRatio());
	auto brush = QBrush(image);
	brush.setTransform(QTransform().translate(
		rect.x(),
		rect.y()).scale(1. / ratio, 1. / ratio));
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = style::ConvertScale(kRadius);
	p.setPen(Qt::NoPen);
	p.setBrush(brush);
	p.drawRoundedRect(rect, radius, radius);
}

[[nodiscard]] QImage Canvas(
		QSize size,
		int height,
		const QImage &base,
		Fn<void(QPainter&)> paint) {
	auto result = base.isNull()
		? QImage(size, QImage::Format_ARGB32_Premultiplied)
		: base.copy();
	if (base.isNull()) {
		result.fill(Qt::transparent);
	}
	{
		auto p = QPainter(&result);
		p.scale(
			size.width() / float64(kCardWidth),
			size.height() / float64(height));
		paint(p);
	}
	return result;
}

class Preview final : public Ui::RpWidget {
public:
	Preview(QWidget *parent, not_null<State*> state);

	void refresh(bool animated);

protected:
	int resizeGetHeight(int newWidth) override;
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;

private:
	[[nodiscard]] QSize cardSize(int width) const;
	[[nodiscard]] QImage frame(float progress) const;
	void paintDots(QPainter &p, int top);

	const not_null<State*> _state;
	Ui::Animations::Simple _appear;
	QImage _cache;

};

Preview::Preview(QWidget *parent, not_null<State*> state)
: RpWidget(parent)
, _state(state) {
	setCursor(style::cur_pointer);
	refresh(true);
}

void Preview::refresh(bool animated) {
	_cache = QImage();
	if (animated) {
		_appear.start([=] { update(); }, 0., 1., kAppear);
	} else {
		_appear.stop();
	}
	if (width() > 0) {
		resizeToWidth(width());
	}
	update();
}

QSize Preview::cardSize(int width) const {
	if (_state->format == Format::Story) {
		const auto height = style::ConvertScale(kPreviewHeight);
		return QSize(
			height * kCardWidth / CardHeight(Format::Story),
			height);
	}
	const auto side = std::min(style::ConvertScale(kSquareWidth), width);
	return QSize(side, side);
}

int Preview::resizeGetHeight(int newWidth) {
	return cardSize(newWidth).height() + style::ConvertScale(kDotsHeight);
}

QImage Preview::frame(float progress) const {
	const auto slide = CurrentSlide(_state);
	return Canvas(
		cardSize(width()) * style::DevicePixelRatio(),
		CardHeight(_state->format),
		QImage(),
		[&](QPainter &p) {
			Paint(
				p,
				_state->card,
				slide,
				_state->format,
				progress);
		});
}

void Preview::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto size = cardSize(width());
	const auto rect = QRect(
		QPoint((width() - size.width()) / 2, 0),
		size);
	if (_appear.animating()) {
		DrawRounded(p, rect, frame(float(_appear.value(1.))));
	} else {
		if (_cache.isNull()) {
			_cache = frame(1.f);
		}
		DrawRounded(p, rect, _cache);
	}
	paintDots(p, rect.y() + rect.height() + style::ConvertScale(12));
}

void Preview::paintDots(QPainter &p, int top) {
	const auto count = int(Slides(_state->card).size());
	if (count < 2) {
		return;
	}
	const auto dot = style::ConvertScale(6);
	const auto wide = dot * 3;
	const auto gap = style::ConvertScale(6);
	auto x = (width() - ((count - 1) * (dot + gap) + wide)) / 2;
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	for (auto i = 0; i != count; ++i) {
		const auto active = (i == _state->slide);
		const auto w = active ? wide : dot;
		p.setOpacity(active ? 1. : 0.4);
		const auto accent = _state->card.look.palette.accent;
		p.setBrush(active
			? QColor(QRgb(accent | 0xFF000000U))
			: st::windowSubTextFg->c);
		p.drawRoundedRect(QRect(x, top, w, dot), dot / 2., dot / 2.);
		x += w + gap;
	}
	p.setOpacity(1.);
}

void Preview::mousePressEvent(QMouseEvent *e) {
	const auto count = int(Slides(_state->card).size());
	if (count < 2 || e->button() != Qt::LeftButton) {
		return;
	}
	const auto forward = (e->pos().x() >= width() / 2);
	_state->slide = (_state->slide + (forward ? 1 : count - 1)) % count;
	refresh(true);
}

[[nodiscard]] float Fraction(const Progress &progress, Period period) {
	if (period == Period::Year) {
		const auto days = progress.reached.isValid()
			? progress.reached.daysTo(QDate::currentDate())
			: 0;
		return std::clamp(days / 365.f, 0.f, 1.f);
	}
	const auto total = std::min(progress.total, kMessagesLimit);
	return (total > 0)
		? std::clamp(progress.loaded / float(total), 0.f, 1.f)
		: -1.f;
}

// Where the reading is and, once the pace is known, how long is left.
[[nodiscard]] QString Detail(not_null<State*> state) {
	const auto &progress = state->progress;
	if (progress.wait > 0) {
		return tr::white_ChatWrappedWait(
			tr::now,
			lt_count,
			progress.wait);
	}
	auto result = progress.reached.isValid()
		? tr::white_ChatWrappedReached(
			tr::now,
			lt_date,
			langDayOfMonthFull(progress.reached))
		: QString();
	const auto fraction = Fraction(progress, state->period);
	const auto elapsed = crl::now() - state->started;
	if (fraction > 0.03f && fraction < 1.f && elapsed > kEstimateAfter) {
		const auto left = qint64(
			elapsed * (1.f - fraction) / fraction);
		const auto eta = tr::white_ChatWrappedLeft(
			tr::now,
			lt_time,
			Duration(std::max(left / 1000, qint64(1))));
		result = result.isEmpty()
			? eta
			: (result + u" \u00B7 "_q + eta);
	}
	return result;
}

void Reset(not_null<Ui::GenericBox*> box) {
	box->clearButtons();
	box->verticalLayout()->clear();
}

[[nodiscard]] style::margins RowMargins() {
	return st::boxRowPadding + style::margins(0, st::boxLittleSkip, 0, 0);
}

void ShowText(not_null<Ui::GenericBox*> box, const QString &text) {
	Reset(box);
	box->addRow(object_ptr<Ui::FlatLabel>(box, text, st::boxLabel));
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}

void ShowResult(
		not_null<Ui::GenericBox*> box,
		not_null<PeerData*> peer,
		not_null<State*> state) {
	if (!state->loaded.stats.total) {
		ShowText(box, tr::white_ChatWrappedEmpty(tr::now));
		return;
	}
	Reset(box);
	state->card = MakeCard(peer, state);
	const auto preview = box->addRow(
		object_ptr<Preview>(box, state),
		RowMargins());
	PrivacyBlur::Watch(preview, PrivacyBlur::Part::Messages);
	const auto hint = box->addRow(
		object_ptr<Ui::FlatLabel>(
			box,
			state->loaded.truncated
				? tr::white_ChatWrappedTruncated(
					tr::now,
					lt_count_decimal,
					kMessagesLimit)
				: tr::white_ChatWrappedHint(tr::now),
			st::boxLabel),
		RowMargins(),
		style::al_top);
	hint->setTextColorOverride(st::windowSubTextFg->c);

	const auto format = std::make_shared<Ui::RadioenumGroup<Format>>(
		state->format);
	const auto addFormat = [&](Format value, const QString &text) {
		box->addRow(
			object_ptr<Ui::Radioenum<Format>>(
				box,
				format,
				value,
				text,
				st::defaultBoxCheckbox),
			RowMargins());
	};
	addFormat(Format::Story, tr::white_ChatWrappedStory(tr::now));
	addFormat(Format::Square, tr::white_ChatWrappedSquare(tr::now));
	format->setChangedCallback([=](Format value) {
		state->format = value;
		preview->refresh(true);
	});

	box->addSkip(st::boxLittleSkip);
	const auto panel = box->addRow(
		object_ptr<Ui::VerticalLayout>(box),
		style::margins());
	const auto rebuild = [=] {
		state->card = MakeCard(peer, state);
		preview->refresh(false);
	};
	const auto fill = std::make_shared<Fn<void()>>();
	*fill = [=] {
		panel->clear();
		auto args = PanelArgs{
			.box = box,
			.style = &state->style,
			.presets = &state->saved.presets,
			.tab = &state->tab,
			.group = !peer->isUser(),
			.defaultTitle = MakePhrases(
				!peer->isUser(),
				state->period,
				state->loaded.truncated).coverLabel,
			.defaultCaption = tr::white_ChatWrappedTagline(
				tr::now),
			.avatar = [=] { return state->avatar; },
			.snapshot = [=](int height) {
				const auto cardHeight = CardHeight(
					state->format);
				const auto size = QSize(
					height * kCardWidth / cardHeight,
					height);
				return Canvas(
					size,
					cardHeight,
					QImage(),
					[&](QPainter &p) {
						const auto slide
							= CurrentSlide(state);
						Paint(
							p,
							state->card,
							slide,
							state->format,
							1.f);
					});
			},
			.changed = rebuild,
			.replaced = [=] {
				state->picture = ReadPicture(
					state->style.picture);
				rebuild();
				(*fill)();
			},
			.choosePicture = [=](const QString &path) {
				auto image = ReadPicture(path);
				if (image.isNull()) {
					return false;
				}
				state->picture = std::move(image);
				state->style.picture = path;
				return true;
			},
			.store = [=] {
				[[maybe_unused]] const auto ok = Store(
					StylePath(),
					state->saved);
			},
		};
		AddPanel(panel, std::move(args));
		panel->resizeToWidth(box->width());
	};
	(*fill)();
	panel->lifetime().add([=] { *fill = nullptr; });

	peer->session().downloaderTaskFinished(
	) | rpl::filter([=] { return state->waiting; }) | rpl::on_next([=] {
		state->card.faces = MakeFaces(peer, state);
		preview->refresh(false);
	}, preview->lifetime());

	box->addButton(tr::white_ChatWrappedSave(), [=] {
		const auto image = Render(
			state->card,
			CurrentSlide(state),
			state->format);
		FileDialog::GetWritePath(
			box.get(),
			tr::lng_save_file(tr::now),
			u"PNG (*.png)"_q,
			filedialogDefaultName(u"chat_wrapped"_q, u".png"_q),
			crl::guard(box.get(), [=](QString &&path) {
				if (!path.isEmpty()) {
					image.save(path, "PNG");
				}
			}));
	});
	box->addButton(tr::white_ChatWrappedCopy(), [=] {
		QGuiApplication::clipboard()->setImage(Render(
			state->card,
			CurrentSlide(state),
			state->format));
		box->showToast(tr::white_ChatWrappedCopied(tr::now));
	});
}

void ShowReading(
		not_null<Ui::GenericBox*> box,
		not_null<PeerData*> peer,
		not_null<State*> state) {
	Reset(box);
	const auto view = box->addRow(
		object_ptr<Ui::RpWidget>(box),
		RowMargins());
	const auto back = view->lifetime().make_state<QImage>();
	UpdateAvatar(peer, state);
	const auto look = view->lifetime().make_state<Look>(MakeLook(
		state->style,
		state->avatar,
		state->picture,
		st::normalFont->f.family()));
	const auto scan = view->lifetime().make_state<Ui::Animations::Basic>(
		[=] { view->update(); });
	view->widthValue() | rpl::on_next([=](int width) {
		view->resize(width, width * kWaitingHeight / kCardWidth);
	}, view->lifetime());
	view->paintRequest() | rpl::on_next([=] {
		const auto size = view->size() * style::DevicePixelRatio();
		if (back->size() != size) {
			*back = Canvas(
				size,
				kWaitingHeight,
				QImage(),
				[&](QPainter &p) {
					PaintWaitingBack(p, *look);
				});
		}
		const auto &progress = state->progress;
		const auto phase = (crl::now() % kScan) / float(kScan);
		const auto frame = Canvas(
			size,
			kWaitingHeight,
			*back,
			[&](QPainter &p) {
				PaintWaitingFront(
					p,
					*look,
					phase,
					Fraction(progress, state->period),
					tr::white_ChatWrappedLoaded(
						tr::now,
						lt_count_decimal,
						progress.loaded),
					Detail(state));
			});
		auto p = QPainter(view);
		DrawRounded(p, view->rect(), frame);
	}, view->lifetime());
	scan->start();

	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });

	const auto since = (state->period == Period::Year)
		? (base::unixtime::now() - kYear)
		: TimeId();
	state->progress = Progress();
	state->started = crl::now();
	state->loader = std::make_unique<Loader>(
		peer,
		since,
		[=](Progress progress) {
			state->progress = progress;
			view->update();
		},
		[=](Loaded loaded) {
			state->loaded = std::move(loaded);
			crl::on_main(box.get(), [=] {
				state->loader = nullptr;
				ShowResult(box, peer, state);
			});
		},
		[=](QString error) {
			crl::on_main(box.get(), [=] {
				state->loader = nullptr;
				ShowText(
					box,
					tr::white_ChatWrappedFailed(
						tr::now,
						lt_error,
						error));
			});
		});
}

void ShowIntro(
		not_null<Ui::GenericBox*> box,
		not_null<PeerData*> peer,
		not_null<State*> state) {
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		tr::white_ChatWrappedAbout(),
		st::boxLabel));
	const auto period = std::make_shared<Ui::RadioenumGroup<Period>>(
		state->period);
	const auto addPeriod = [&](Period value, const QString &text) {
		box->addRow(
			object_ptr<Ui::Radioenum<Period>>(
				box,
				period,
				value,
				text,
				st::defaultBoxCheckbox),
			RowMargins());
	};
	box->addSkip(st::boxLittleSkip);
	addPeriod(Period::Year, tr::white_ChatWrappedYear(tr::now));
	addPeriod(Period::All, tr::white_ChatWrappedAllTime(tr::now));
	const auto estimate = box->addRow(
		object_ptr<Ui::FlatLabel>(
			box,
			tr::white_ChatWrappedEstimate(tr::now),
			st::boxDividerLabel),
		RowMargins());
	estimate->setTextColorOverride(st::windowSubTextFg->c);
	period->setChangedCallback([=](Period value) {
		state->period = value;
	});
	// The button goes away with the page, so switch after its click.
	box->addButton(tr::white_ChatWrappedStart(), [=] {
		crl::on_main(box.get(), [=] {
			ShowReading(box, peer, state);
		});
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

} // namespace

void AddAction(
		PeerData *peer,
		not_null<Window::SessionController*> controller,
		const Window::PeerMenuCallback &addAction) {
	if (!peer || !Available(peer)) {
		return;
	}
	const auto weak = base::make_weak(controller);
	addAction(
		tr::white_ChatWrapped(tr::now),
		[=] {
			if (const auto strong = weak.get()) {
				Show(strong, peer);
			}
		},
		&st::menuIconStats);
}

void Show(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		const auto state = box->lifetime().make_state<State>();
		const auto group = !peer->isUser();
		state->saved = Load(StylePath());
		state->style = state->saved.last;
		// Group members never agreed to a picture: hide names.
		if (group) {
			state->style.names = Names::Hidden;
			SetBlockOn(state->style, Block::Words, false);
		}
		state->picture = ReadPicture(state->style.picture);
		box->boxClosing() | rpl::on_next([=] {
			Remember(state, group);
		}, box->lifetime());
		// shortcut: closes on account switch; the guard stays, no-op.
		controller->lifetime().add(crl::guard(box.get(), [=] {
			box->closeBox();
		}));
		box->setWidth(st::boxWideWidth);
		box->setTitle(tr::white_ChatWrapped());
		box->addTopButton(st::boxTitleClose, [=] {
			box->closeBox();
		});
		ShowIntro(box, peer, state);
	}));
}

} // namespace WhiteFeatures::ChatWrapped
