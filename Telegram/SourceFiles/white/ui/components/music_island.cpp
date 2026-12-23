// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "white/ui/components/music_island.h"

#include <QtCore/QRegularExpression>

#include "white/ui/components/lyrics_window.h"
#include "white/ui/utils/lyrics_engine.h"

#include "white/white_settings.h"
#include "logs.h"
#include "white/ui/utils/lyrics_align.h"
#include "white/ui/utils/color_utils.h"
#include "white/ui/utils/itunes_search.h"
#include "white/ui/utils/palette.h"
#include "base/algorithm.h"
#include "base/call_delayed.h"
#include "base/event_filter.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_location.h"
#include "white/ui/utils/lyrics_clock.h"
#include "media/streaming/media_streaming_utility.h"
#include "data/data_document.h"
#include "data/data_saved_music.h"
#include "data/data_document_media.h"
#include "white/features/music/music_service.h"
#include "white/features/music/karaoke_style.h"
#include "white/features/music/voice_volume.h"
#include "white/features/glass_effect/glass_effect.h"
#include "data/data_file_origin.h"
#include "data/data_session.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "media/media_common.h"
#include "media/player/media_player_dropdown.h"
#include "media/player/media_player_instance.h"
#include "media/view/media_view_playback_progress.h"
#include "styles/palette.h"
#include "lang/lang_instance.h"
#include "lang/lang_keys.h"
#include "styles/style_menu_icons.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_music_island.h"
#include "styles/style_basic.h"
#include "styles/style_media_player.h"
#include "styles/style_widgets.h"
#include "ui/image/image.h"
#include "ui/image/image_prepare.h"
#include "ui/painter.h"
#include "ui/text/format_song_document_name.h"
#include "ui/text/format_values.h"
#include "ui/text/text_options.h"
#include "ui/toast/toast.h"
#include "ui/ui_utility.h"
#include "ui/widgets/menu/menu_action.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/menu/menu_common.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "mainwindow.h"

#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QPainterPath>
#include <QScreen>
#include <QSvgRenderer>
#include <QWheelEvent>
#include <QtWidgets/QApplication>

namespace WhiteUi {
namespace {

constexpr auto kShowDuration = crl::time(320);
constexpr auto kLyricsBoxDuration = crl::time(280);
// A frame that took longer slows the opening down instead of making it jump.
constexpr auto kLongestOpeningStep = crl::time(32);
constexpr auto kOpeningPreview = crl::time(1800);
constexpr auto kOpeningSwing = 1.25;
constexpr auto kTrackDuration = crl::time(420);
constexpr auto kLineDuration = crl::time(420);
constexpr auto kCoverDuration = crl::time(520);
constexpr auto kToneDuration = crl::time(700);
constexpr auto kPlayDuration = crl::time(260);
// A cover that takes longer lets the old one go.
constexpr auto kCoverWait = crl::time(700);
constexpr auto kShadowLayers = 7;
constexpr auto kBlurredCoverSize = 64;
constexpr auto kBlurRadius = 14;
constexpr auto kMarqueeHold = crl::time(1400);
constexpr auto kMarqueeSpeed = 40; // pixels per second
// A drag has to end this far outside of Telegram to take the island out.
constexpr auto kTakeOutDistance = 40;

struct SpringLook {
	float64 response = 0.; // seconds of one swing
	float64 damping = 1.; // 1 stops at the mark, less goes over it and returns
	float64 delay = 0.; // seconds
};

// Width, height, cover with texts, then the rows: controls, volume, seek bar, lyrics.
struct OpeningLook {
	std::array<SpringLook, 7> open;
	std::array<SpringLook, 7> close;
	float64 rise = 0.; // a row starts this far below its place
};

constexpr auto kOpeningLooks = std::array<OpeningLook, Whitegram::Music::kIslandOpenings>{ {
	{ // Spring.
		{ { { .42, .7 }, { .46, .7, .02 }, { .42, .78 }, { .34, 1., .07 }, { .34, 1., .11 }, { .34, 1., .15 }, { .34, 1., .19 } } },
		{ { { .36, .92 }, { .34, .92 }, { .34, 1. }, { .15, 1. }, { .15, 1. }, { .15, 1. }, { .15, 1. } } },
		8.,
	},
	{ // Smooth.
		{ { { .5, 1. }, { .5, 1. }, { .5, 1. }, { .42, 1., .13 }, { .42, 1., .15 }, { .42, 1., .17 }, { .42, 1., .19 } } },
		{ { { .42, 1. }, { .42, 1. }, { .42, 1. }, { .2, 1. }, { .2, 1. }, { .2, 1. }, { .2, 1. } } },
		0.,
	},
	{ // Curtain: the width, then the height.
		{ { { .32, .84 }, { .44, .8, .13 }, { .42, .86, .13 }, { .32, 1., .23 }, { .32, 1., .26 }, { .32, 1., .29 }, { .32, 1., .32 } } },
		{ { { .34, .92, .12 }, { .32, .96 }, { .3, 1. }, { .14, 1. }, { .14, 1. }, { .14, 1. }, { .14, 1. } } },
		0.,
	},
	{ // Cascade.
		{ { { .38, .88 }, { .4, .88 }, { .38, .9 }, { .4, .76, .1 }, { .4, .76, .16 }, { .4, .76, .22 }, { .4, .76, .28 } } },
		{ { { .34, .95, .06 }, { .34, .95, .06 }, { .34, 1., .06 }, { .16, 1., .06 }, { .16, 1., .04 }, { .16, 1., .02 }, { .16, 1. } } },
		26.,
	},
	{ // Jelly: the width swings against the height.
		{ { { .46, .48 }, { .42, .56, .06 }, { .46, .62, .02 }, { .36, 1., .08 }, { .36, 1., .11 }, { .36, 1., .14 }, { .36, 1., .17 } } },
		{ { { .4, .74 }, { .34, .82 }, { .36, .9 }, { .15, 1. }, { .15, 1. }, { .15, 1. }, { .15, 1. } } },
		8.,
	},
} };

// The exact motion of a damped spring, so the result does not depend on the frame rate.
void MoveSpring(
		float64 &value,
		float64 &speed,
		float64 target,
		const SpringLook &look,
		float64 seconds) {
	const auto pace = 2. * M_PI / look.response;
	const auto fall = look.damping * pace;
	const auto decay = std::exp(-fall * seconds);
	const auto shift = value - target;
	if (look.damping < 1.) {
		const auto swing = pace * std::sqrt(1. - look.damping * look.damping);
		const auto cos = std::cos(swing * seconds);
		const auto sin = std::sin(swing * seconds);
		value = target
			+ decay * (shift * cos + (speed + fall * shift) / swing * sin);
		speed = decay
			* (speed * cos - (fall * speed + pace * pace * shift) / swing * sin);
	} else {
		const auto push = speed + pace * shift;
		value = target + decay * (shift + push * seconds);
		speed = decay * (speed - push * pace * seconds);
	}
	if (std::abs(value - target) < 0.0005 && std::abs(speed) < 0.01) {
		value = target;
		speed = 0.;
	}
}

// WHY: every window has its own island, only one of them may float over all applications.
QPointer<MusicIsland> OnTopIsland;

[[nodiscard]] const style::TextStyle &TitleStyle() {
	return st::musicIslandTitleStyle;
}

[[nodiscard]] const style::TextStyle &PerformerStyle() {
	return st::musicIslandPerformerStyle;
}

[[nodiscard]] const style::TextStyle &TimeStyle() {
	return st::musicIslandTimeStyle;
}

[[nodiscard]] QSize CollapsedSize() {
	const auto content = std::max(
		st::musicIslandCollapsedCover,
		TitleStyle().font->height
			+ st::musicIslandPerformerSkip
			+ PerformerStyle().font->height);
	return QSize(
		st::musicIslandCollapsedWidth,
		2 * st::musicIslandCollapsedPadding + content);
}

[[nodiscard]] QSize ExpandedSize() {
	const auto row = std::max(
		st::musicIslandExpandedCover,
		st::musicIslandTitleTop
			+ TitleStyle().font->height
			+ st::musicIslandPerformerSkip
			+ PerformerStyle().font->height
			+ st::musicIslandTextControlsSkip
			+ st::musicIslandPlaySize);
	return QSize(
		st::musicIslandExpandedWidth,
		st::musicIslandExpandedPadding
			+ row
			+ st::musicIslandVolumeTop
			+ st::musicIslandVolumeIconSize
			+ st::musicIslandSeekTop
			+ st::musicIslandSeekHeightOver
			+ st::musicIslandTimeTop
			+ TimeStyle().font->height
			+ st::musicIslandExpandedPaddingBottom);
}

// The island is laid out at its designed size and painted through this scale.
[[nodiscard]] float64 IslandScale() {
	return Whitegram::Music::Style().islandScale / 100.;
}

[[nodiscard]] QSize ScaledSize(QSize size) {
	const auto scale = IslandScale();
	return QSize(
		int(std::ceil(size.width() * scale)),
		int(std::ceil(size.height() * scale)));
}

[[nodiscard]] QColor AdjustLightness(QColor color, float64 factor) {
	auto hsl = White::Ui::ColorUtils::colorToHSL(color.rgb());
	hsl[2] = std::clamp(hsl[2] * float(factor), 0.f, 1.f);
	return QColor::fromRgb(White::Ui::ColorUtils::HSLToRGB(hsl));
}

[[nodiscard]] std::optional<QColor> ExtractAccent(const QImage &image) {
	if (image.isNull()) {
		return std::nullopt;
	}
	const auto palette = White::Ui::Palette::from(image).generate();
	const auto *swatch = palette.darkVibrantSwatch();
	if (!swatch) {
		swatch = palette.mutedSwatch();
	}
	if (!swatch) {
		swatch = palette.darkMutedSwatch();
	}
	if (!swatch) {
		swatch = palette.dominantSwatch();
	}
	if (!swatch) {
		return std::nullopt;
	}

	constexpr auto kWhite = qRgb(255, 255, 255);
	const auto extracted = swatch->rgb();
	const auto contrast = White::Ui::ColorUtils::calculateContrast(
		kWhite,
		extracted);

	auto adjusted = QColor::fromRgb(extracted);
	if (contrast > 15.) {
		adjusted = AdjustLightness(adjusted, 1.8);
	} else if (contrast < 8.) {
		adjusted = AdjustLightness(adjusted, 0.55);
	}
	if (White::Ui::ColorUtils::calculateContrast(kWhite, adjusted.rgb()) < 3.) {
		adjusted = AdjustLightness(adjusted, 0.5);
	}
	return adjusted;
}

// The cover or lyrics colour, light enough for text and glow on the dark lyrics box.
[[nodiscard]] QColor LightTone(const QColor &color) {
	return QColor::fromHsvF(
		std::max(color.hsvHueF(), 0.f),
		std::min(color.hsvSaturationF(), 0.6f),
		std::max(color.valueF(), 0.95f));
}

void DrawToFill(QPainter &p, const QRectF &target, const QPixmap &pixmap) {
	if (pixmap.isNull() || target.isEmpty()) {
		return;
	}
	const auto source = QSizeF(pixmap.size());
	const auto scaled = source.scaled(
		target.size(),
		Qt::KeepAspectRatioByExpanding);
	const auto destination = QRectF(
		target.center() - QPointF(scaled.width() / 2., scaled.height() / 2.),
		scaled);
	p.drawPixmap(destination, pixmap, QRectF(QPointF(), source));
}

void FillRounded(
		QPainter &p,
		const QRectF &rect,
		float64 radius,
		const QBrush &brush) {
	p.setPen(Qt::NoPen);
	p.setBrush(brush);
	p.drawRoundedRect(rect, radius, radius);
}

void FillProgress(
		QPainter &p,
		const QRectF &rect,
		float64 progress,
		const QColor &inactive,
		const QColor &active) {
	const auto radius = rect.height() / 2.;
	FillRounded(p, rect, radius, inactive);
	if (progress <= 0.) {
		return;
	}
	auto path = QPainterPath();
	path.addRoundedRect(rect, radius, radius);
	p.save();
	p.setClipPath(path);
	p.fillRect(
		QRectF(rect.left(), rect.top(), rect.width() * progress, rect.height()),
		active);
	p.restore();
}

[[nodiscard]] float64 MarqueeOffset(int distance, crl::time elapsed) {
	if (distance <= 0 || elapsed < 0) {
		return 0.;
	}
	const auto scroll = std::max(
		crl::time(distance * 1000 / kMarqueeSpeed),
		crl::time(600));
	const auto period = 2 * (kMarqueeHold + scroll);
	const auto passed = elapsed % period;
	const auto smooth = [](float64 value) {
		return value * value * (3. - 2. * value);
	};
	if (passed < kMarqueeHold) {
		return 0.;
	} else if (passed < kMarqueeHold + scroll) {
		return distance * smooth(float64(passed - kMarqueeHold) / scroll);
	} else if (passed < 2 * kMarqueeHold + scroll) {
		return float64(distance);
	}
	const auto back = float64(passed - 2 * kMarqueeHold - scroll) / scroll;
	return distance * (1. - smooth(back));
}

void PaintNoCover(QPainter &p, const QRectF &rect, const QColor &color) {
	const auto side = int(base::SafeRound(rect.width() / 2.));
	if (side <= 0) {
		return;
	}
	struct Cache {
		QPixmap pixmap;
		int side = 0;
		QColor color;
	};
	static auto cache = Cache();
	if (cache.pixmap.isNull() || cache.side != side || cache.color != color) {
		const auto ratio = style::DevicePixelRatio();
		auto image = QImage(
			QSize(side, side) * ratio,
			QImage::Format_ARGB32_Premultiplied);
		image.setDevicePixelRatio(ratio);
		image.fill(Qt::transparent);
		{
			auto q = QPainter(&image);
			auto renderer = QSvgRenderer(u":/gui/icons/white/nocover.svg"_q);
			if (!renderer.isValid()) {
				return;
			}
			q.setPen(QPen(color));
			q.setBrush(color);
			renderer.render(&q, QRectF(0, 0, side, side));
		}
		cache.pixmap = Ui::PixmapFromImage(std::move(image));
		cache.side = side;
		cache.color = color;
	}
	p.drawPixmap(
		QRectF(
			rect.center() - QPointF(side / 2., side / 2.),
			QSizeF(side, side)),
		cache.pixmap,
		QRectF(QPointF(), QSizeF(cache.pixmap.size())));
}

// WHY: a windowed karaoke hides the island only while Telegram is behind.
[[nodiscard]] bool KaraokeCovers(
		const LyricsWindow *lyrics,
		not_null<const QWidget*> island) {
	return lyrics
		&& lyrics->shown()
		&& (!lyrics->isWindow() || !island->window()->isActiveWindow());
}

[[nodiscard]] QScreen *ScreenAt(QPoint global) {
	const auto screen = QGuiApplication::screenAt(global);
	return screen ? screen : QGuiApplication::primaryScreen();
}

} // namespace

MusicIsland::MusicIsland(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _home(parent)
, _playback(std::make_unique<Media::View::PlaybackProgress>()) {
	setCursor(style::cur_default);
	hide();

	_liveAnimation.init([=](crl::time now) {
		if (KaraokeCovers(_lyricsWindow.data(), this)) {
			return _shown;
		}
		// WHY: the island is translucent, so each repaint also repaints the chat under it.
		const auto interactive = _expanded || _expandAnimation.animating();
		if (!interactive && now - _liveUpdatedAt < 40) {
			return _shown && _playing;
		}
		_liveUpdatedAt = now;
		updateLyricsPosition();
		update();
		return _shown
			&& (_playing || _expanded || _expandAnimation.animating());
	});
	_expandAnimation.init([=](crl::time now) {
		_openingMoves = stepOpening(now);
		if (_drag) {
			dragTo(_dragPoint);
		} else {
			updatePosition();
		}
		return _openingMoves;
	});
	_openingStyle = Whitegram::Music::Style().islandOpening;
	_openingPreview.setCallback([=] { updateExpanded(); });
	_playback->setValueChangedCallback([=](float64, float64) {
		update();
	});

	if (parent) {
		base::install_event_filter(this, parent, [=](not_null<QEvent*> event) {
			if (event->type() == QEvent::Resize) {
				if (!_drag) {
					updatePosition();
				}
				checkVisibility();
			}
			return base::EventFilterResult::Continue;
		});
	}

	setupPlayer();
	setupSettings();
	loadCustomBackground();

	_hoverPoll.setInterval(45);
	_hoverPoll.setSingleShot(false);
	connect(&_hoverPoll, &QTimer::timeout, this, [=] {
		if (_shown) {
			if (isWindow() && !_drag && _placedIn != area()) {
				// A screen was unplugged or changed its size.
				updatePosition();
			}
			pollHover();
		}
	});

	_trackState = Media::Player::instance()->getState(AudioMsgId::Type::Song);
	handleTrackChanged();
	checkVisibility();
}

MusicIsland::~MusicIsland() {
	if (_lyricsWindow) {
		delete _lyricsWindow.data();
	}
}

bool MusicIsland::replacesTopBar(AudioMsgId::Type type) const {
	if (type != AudioMsgId::Type::Song) {
		return false;
	}
	const auto &settings = WhiteSettings::getInstance();
	return settings.musicIslandEnabled()
		&& settings.musicIslandHideTopBar()
		&& fitsInParent();
}

rpl::producer<bool> MusicIsland::shownChanges() const {
	return _shownChanges.events();
}

bool MusicIsland::fitsInParent() const {
	const auto expanded = ScaledSize(ExpandedSize());
	const auto margin = 2 * st::musicIslandScreenMargin;
	const auto place = area();
	return (place.width() >= expanded.width() + margin)
		&& (place.height() >= expanded.height() + margin);
}

void MusicIsland::refresh() {
	if (!_drag) {
		updatePosition();
	}
	checkVisibility();
}

void MusicIsland::setupPlayer() {
	const auto player = Media::Player::instance();

	player->updatedNotifier(
	) | rpl::on_next([=](const Media::Player::TrackState &state) {
		handleStateUpdate(state);
	}, lifetime());

	player->trackChanged(
	) | rpl::filter([](AudioMsgId::Type type) {
		return (type == AudioMsgId::Type::Song);
	}) | rpl::on_next([=](AudioMsgId::Type) {
		handleTrackChanged();
	}, lifetime());

	player->startsPlay(
		AudioMsgId::Type::Song
	) | rpl::on_next([=] {
		handleTrackChanged();
		checkVisibility();
	}, lifetime());

	player->stops(
		AudioMsgId::Type::Song
	) | rpl::on_next([=] {
		_trackState = Media::Player::TrackState();
		checkVisibility();
	}, lifetime());

	// Only the close button sends this, so the karaoke stays open between tracks.
	player->closePlayerRequests(
	) | rpl::on_next([=] {
		if (_lyricsWindow && _lyricsWindow->shown()) {
			_lyricsWindow->toggle(false);
		}
	}, lifetime());
}

void MusicIsland::setupSettings() {
	const auto settings = &WhiteSettings::getInstance();

	settings->musicIslandEnabledChanges(
	) | rpl::on_next([=](bool) {
		checkVisibility();
	}, lifetime());

	settings->musicIslandPositionChanges(
	) | rpl::on_next([=](int) {
		updatePosition();
	}, lifetime());

	settings->musicIslandFreeXChanges(
	) | rpl::on_next([=](int) {
		if (!_drag) {
			updatePosition();
		}
	}, lifetime());

	settings->musicIslandFreeYChanges(
	) | rpl::on_next([=](int) {
		if (!_drag) {
			updatePosition();
		}
	}, lifetime());

	Whitegram::Music::StyleChanges(
	) | rpl::on_next([=] {
		if (!Whitegram::Music::Style().islandGlass) {
			WhiteFeatures::GlassEffect::DropSpotBackdrop(this);
		}
		if (!_drag) {
			updatePosition();
		}
		checkVisibility();
		const auto opening = Whitegram::Music::Style().islandOpening;
		if (std::exchange(_openingStyle, opening) != opening) {
			previewOpening();
		}
		update();
	}, lifetime());

	settings->musicIslandExpandModeChanges(
	) | rpl::on_next([=](int) {
		_forceExpanded = false;
		_hovered = false;
		updateExpanded();
	}, lifetime());

	Core::App().passcodeLockChanges(
	) | rpl::on_next([=](bool) {
		checkVisibility();
	}, lifetime());

	Core::App().settings().songVolumeChanges(
	) | rpl::on_next([=](float64) {
		update();
	}, lifetime());

	rpl::merge(
		Core::App().settings().playerRepeatModeChanges() | rpl::to_empty,
		Core::App().settings().playerOrderModeChanges() | rpl::to_empty,
		Core::App().settings().audioPlaybackSpeedChanges() | rpl::to_empty
	) | rpl::on_next([=] {
		update();
	}, lifetime());

	rpl::merge(
		settings->adaptiveCoverColorChanges(),
		settings->musicIslandCoverColorsChanges(),
		settings->musicIslandBlurCoverChanges(),
		settings->musicIslandEqualizerChanges(),
		settings->musicIslandCustomBackgroundEnabledChanges(),
		settings->musicIslandCustomBackgroundBlurChanges()
	) | rpl::on_next([=](bool) {
		loadCustomBackground();
		update();
	}, lifetime());

	rpl::merge(
		settings->musicLyricsEnabledChanges() | rpl::to_empty,
		settings->musicLyricsShowInIslandChanges() | rpl::to_empty,
		settings->musicLyricsFloatingLineChanges() | rpl::to_empty,
		settings->musicLyricsKeywordChanges() | rpl::to_empty,
		settings->musicLyricsFontScaleChanges() | rpl::to_empty,
		settings->musicLyricsKaraokeButtonChanges() | rpl::to_empty
	) | rpl::on_next([=] {
		if (WhiteSettings::getInstance().musicLyricsEnabled()
			&& !hasLyrics()
			&& !_lyricsLoading
			&& !_titleRaw.isEmpty()) {
			requestLyrics();
		}
		updateLyricsPosition();
		updatePosition();
		update();
		maybeStartAnalysis();
	}, lifetime());

	rpl::merge(
		settings->musicLyricsChorusChanges(),
		settings->musicLyricsBassPulseChanges()
	) | rpl::on_next([=](bool) {
		resetAnalysis();
		maybeStartAnalysis();
		update();
	}, lifetime());

	rpl::merge(
		settings->musicIslandCustomBackgroundPathChanges() | rpl::to_empty,
		settings->musicIslandCustomBackgroundOpacityChanges() | rpl::to_empty,
		settings->musicIslandCustomBackgroundDimChanges() | rpl::to_empty,
		settings->musicIslandCustomBackgroundModeChanges() | rpl::to_empty
	) | rpl::on_next([=] {
		loadCustomBackground();
		update();
	}, lifetime());
}

void MusicIsland::handleTrackChanged() {
	const auto player = Media::Player::instance();
	const auto id = player->current(AudioMsgId::Type::Song);
	const auto document = id.audio();
	if (!document) {
		checkVisibility();
		return;
	} else if (_songId.audio() == document && _songId.contextId() == id.contextId()) {
		_songId = id;
		checkVisibility();
		return;
	}
	_songId = id;
	_positionBaseMs = 0;
	_contextId = id.contextId();
	_controller->session().data().savedMusic().loadIds();

	const auto name = Ui::Text::FormatSongNameFor(document).composedName();
	_titleRaw = name.title;
	// Untagged files show their file name; the extension is noise in the island and karaoke.
	static const auto extension = QRegularExpression(
		uR"(\.(mp3|m4a|flac|ogg|opus|wav|aac)$)"_q,
		QRegularExpression::CaseInsensitiveOption);
	_titleRaw.remove(extension);
	_performerRaw = name.performer;
	_titleBefore = std::exchange(_title, Ui::Text::String());
	_performerBefore = std::exchange(_performer, Ui::Text::String());
	_title.setText(TitleStyle(), _titleRaw, Ui::NameTextOptions());
	_performer.setText(PerformerStyle(), _performerRaw, Ui::NameTextOptions());
	_marqueeStart = crl::now() + kTrackDuration;
	_trackFade.start(
		[=] { update(); },
		0.,
		1.,
		kTrackDuration,
		anim::easeOutCubic);

	loadCover();
	resetAnalysis();
	// Fetch against this track's duration, never the previous track's state.
	const auto state = player->getState(AudioMsgId::Type::Song);
	const auto frequency = state.frequency ? state.frequency : Media::Player::kDefaultFrequency;
	_durationSeconds = (state.id == id && state.length > 0)
		? state.length / frequency
		: document->duration() / 1000;
	requestLyrics();
	refreshCaption(true);
	checkVisibility();
	update();
}

void MusicIsland::handleStateUpdate(const Media::Player::TrackState &state) {
	if (state.id.type() != AudioMsgId::Type::Song) {
		return;
	}
	_trackState = state;
	_playback->updateState(state);

	// WHY: streamed songs keep waitingForData set while downloading, so follow the player button.
	const auto playing = Media::Player::ShowPauseIcon(state.state);
	if (_playing != playing) {
		_playFade.start(
			[=] { update(); },
			_playFade.value(_playing ? 1. : 0.),
			playing ? 1. : 0.,
			kPlayDuration,
			anim::easeOutCubic);
		_playing = playing;
		checkLiveAnimation();
	}

	const auto frequency = state.frequency
		? state.frequency
		: Media::Player::kDefaultFrequency;
	_durationSeconds = state.length / frequency;
	if (!_seeking) {
		_playedText = Ui::FormatDurationText(state.position / frequency);
	}
	_durationText = Ui::FormatDurationText(_durationSeconds);

	const auto reported = int64(state.position * 1000 / frequency);
	// The audio clock is authoritative; smoothing it adds variable lyric lag.
	_positionBaseMs = reported;
	updateLyricsPosition();
	pushPlaybackToWindow();
	checkVisibility();
	update();
}

QRect MusicIsland::area() const {
	if (!isWindow()) {
		return _home ? _home->rect() : QRect();
	}
	const auto name = Whitegram::Music::Style().islandScreen;
	for (const auto screen : QGuiApplication::screens()) {
		if (!name.isEmpty() && screen->name() == name) {
			return screen->availableGeometry();
		}
	}
	const auto screen = _home
		? _home->screen()
		: QGuiApplication::primaryScreen();
	return screen ? screen->availableGeometry() : QRect();
}

void MusicIsland::applyOnTop() {
	const auto wanted = Whitegram::Music::Style().islandOnTop
		&& _controller->isPrimary();
	if (wanted && !OnTopIsland) {
		OnTopIsland = this;
	} else if (!wanted && OnTopIsland == this) {
		OnTopIsland = nullptr;
	}
	const auto onTop = (OnTopIsland == this);
	if (onTop == isWindow()) {
		return;
	}
	toggleShown(false);
	_shownAnimation.stop();
	WhiteFeatures::GlassEffect::DropSpotBackdrop(this);
	setAttribute(Qt::WA_TranslucentBackground, onTop);
	setAttribute(Qt::WA_NoSystemBackground, onTop);
	setAttribute(Qt::WA_ShowWithoutActivating, onTop);
	// WHY: with Telegram as the owner Windows would hide the island together with a minimized Telegram.
	setParent(
		onTop ? nullptr : _home.data(),
		onTop
			? (Qt::Tool
				| Qt::WindowStaysOnTopHint
				| Qt::FramelessWindowHint
				| Qt::NoDropShadowWindowHint
				| Qt::WindowDoesNotAcceptFocus)
			: Qt::WindowFlags());
}

void MusicIsland::checkVisibility() {
	applyOnTop();
	const auto &settings = WhiteSettings::getInstance();
	const auto type = AudioMsgId::Type::Song;
	const auto player = Media::Player::instance();
	const auto current = player->current(type);
	const auto &state = _trackState.id
		? _trackState
		: player->getState(type);
	const auto active = current
		&& current.audio()
		&& state.id
		&& (current == state.id)
		&& !Media::Player::IsStoppedOrStopping(state.state);

	const auto allowed = isWindow()
		? (!Core::App().passcodeLocked()
			&& !(_lyricsWindow && _lyricsWindow->shown()))
		: !Whitegram::Music::Style().islandOnTop;
	toggleShown(settings.musicIslandEnabled()
		&& active
		&& allowed
		&& fitsInParent());
}

void MusicIsland::toggleShown(bool shown) {
	if (_shown == shown) {
		return;
	}
	const auto from = shownProgress();
	_shown = shown;
	if (shown) {
		_forceExpanded = false;
		_hovered = false;
		_openingPreview.cancel();
		resetOpening();
		_marqueeStart = crl::now();
		updatePosition();
		show();
		raise();
		_hoverPoll.start();
	} else {
		_down = false;
		_pressedPart = Part::None;
		_hoveredPart = Part::None;
		_drag = false;
		_seeking = false;
		_volumeDragging = false;
		// The track can end (or be closed) in the middle of a drag or a
		// seek: the pointer grab would then outlive the island and swallow
		// all mouse input in the whole window.
		if (_mouseGrabbed) {
			_mouseGrabbed = false;
			releaseMouse();
		}
		_hoverPoll.stop();
		_menu = nullptr;
	}
	_shownAnimation.start([=] {
		update();
		if (!_shown && shownProgress() < 0.01) {
			hide();
		}
	}, from, shown ? 1. : 0., kShowDuration, anim::easeOutCubic);
	checkLiveAnimation();
	_shownChanges.fire_copy(shown);
}

bool MusicIsland::desiredExpanded() const {
	if (_seeking
		|| _volumeDragging
		|| _keepExpandedAfterSeek
		|| _menu
		|| _openingPreview.isActive()) {
		return true;
	}
	const auto mode = WhiteSettings::getInstance().musicIslandExpandMode();
	switch (mode) {
	case 0: // On hover only.
		return _hovered;
	case 1: // On click only (a click pins/unpins the island).
		return _forceExpanded;
	default: // Hover and click.
		return _hovered || _forceExpanded;
	}
}

void MusicIsland::updateExpanded() {
	const auto expand = desiredExpanded();
	if (_expanded == expand) {
		return;
	}
	_expanded = expand;
	_marqueeStart = crl::now();
	if (anim::Disabled()) {
		const auto value = expand ? 1. : 0.;
		_springs.fill({ .value = value, .target = value });
	}
	_openingTime = 0.;
	_openingStepped = crl::now();
	_openingMoves = true;
	_expandAnimation.start();
	updatePosition();
	checkLiveAnimation();
}

void MusicIsland::updatePosition() {
	refreshLyricsBox();
	if (!_drag) {
		_placedIn = area();
		_anchor = savedAnchor(_placedIn.size());
	}
	const auto box = _lyricsBox ? 1. : 0.;
	const auto moves = _openingMoves || (lyricsBoxProgress() != box);
	auto outer = islandRect(opening(), lyricsBoxProgress());
	if (!_drag && (isWindow() || moves)) {
		// WHY: a widget that moves and resizes on every frame trembles, so the island moves inside of a still one.
		outer = outer.united(
			islandRect(Opening(0.), 0.)
		).united(
			islandRect(Opening(kOpeningSwing), moves ? 1. : box)
		).united(
			islandRect(Opening(kOpeningSwing), 0.));
	}
	const auto shadow = st::musicIslandShadow * IslandScale();
	const auto geometry = outer.marginsAdded(
		{ shadow, shadow, shadow, shadow }
	).toAlignedRect().translated(_placedIn.topLeft());
	if (this->geometry() != geometry) {
		setGeometry(geometry);
		if (isWindow() && isVisible()) {
			// WHY: a window moves at once, its old picture must not be seen at the new place.
			repaint();
			return;
		}
	}
	update();
}

void MusicIsland::updateCursor() {
	const auto pointer = (_hoveredPart != Part::None)
		&& (_hoveredPart != Part::Body);
	setCursor(pointer ? style::cur_pointer : style::cur_default);
}

void MusicIsland::checkLiveAnimation() {
	const auto needed = _shown
		&& (_playing || _expanded || _expandAnimation.animating());
	if (needed && !_liveAnimation.animating()) {
		_liveAnimation.start();
	} else if (!needed && _liveAnimation.animating()) {
		_liveAnimation.stop();
	}
}

float64 MusicIsland::expandProgress() const {
	return std::clamp(opening().content, 0., 1.);
}

MusicIsland::Opening MusicIsland::opening() const {
	const auto value = [&](int index) {
		return std::clamp(_springs[index].value, -0.05, kOpeningSwing);
	};
	auto result = Opening(0.);
	result.width = value(0);
	result.height = value(1);
	result.content = value(2);
	for (auto i = 0; i != kOpeningRows; ++i) {
		result.rows[i] = value(3 + i);
	}
	return result;
}

bool MusicIsland::stepOpening(crl::time now) {
	const auto seconds = std::clamp(
		now - std::exchange(_openingStepped, now),
		crl::time(0),
		kLongestOpeningStep) / 1000.;
	_openingTime += seconds;
	const auto &look = kOpeningLooks[_openingStyle];
	const auto &springs = _expanded ? look.open : look.close;
	const auto target = _expanded ? 1. : 0.;
	auto moves = false;
	for (auto i = 0; i != int(_springs.size()); ++i) {
		auto &spring = _springs[i];
		if (_openingTime >= springs[i].delay) {
			spring.target = target;
		}
		MoveSpring(
			spring.value,
			spring.speed,
			spring.target,
			springs[i],
			seconds);
		moves = moves || (spring.value != target) || (spring.speed != 0.);
	}
	return moves;
}

void MusicIsland::resetOpening() {
	_expanded = false;
	_expandAnimation.stop();
	_openingMoves = false;
	_springs = {};
}

// Plays the chosen animation from the start for the one who has just picked it.
void MusicIsland::previewOpening() {
	if (!_shown || _drag) {
		return;
	}
	resetOpening();
	_openingPreview.callOnce(kOpeningPreview);
	updateExpanded();
}

float64 MusicIsland::shownProgress() const {
	return _shownAnimation.value(_shown ? 1. : 0.);
}

bool MusicIsland::lyricsPanelVisible(float64 expand) const {
	return (expand > 0.) && (lyricsBoxProgress() > 0.);
}

float64 MusicIsland::lyricsBoxProgress() const {
	return _lyricsBoxFade.value(_lyricsBox ? 1. : 0.);
}

void MusicIsland::refreshLyricsBox() {
	const auto &s = WhiteSettings::getInstance();
	// Between two tracks the box waits for the next text instead of closing and opening.
	const auto shown = s.musicLyricsEnabled()
		&& s.musicLyricsShowInIsland()
		&& (hasLyrics() || (_lyricsBox && _lyricsLoading));
	if (_lyricsBox == shown) {
		return;
	}
	const auto from = lyricsBoxProgress();
	_lyricsBox = shown;
	_lyricsBoxFade.start([=] {
		updatePosition();
	}, from, shown ? 1. : 0., kLyricsBoxDuration, anim::easeOutCubic);
}

bool MusicIsland::hasLyrics() const {
	return _lyrics.hasData && !_lyrics.lines.empty();
}

QSizeF MusicIsland::islandSize(
		const Opening &opening,
		float64 lyricsBox) const {
	const auto pill = QSizeF(CollapsedSize());
	const auto card = QSizeF(ExpandedSize());
	const auto lyrics = lyricsBox
		* (st::musicIslandLyricsTop + st::musicIslandLyricsHeight);
	return QSizeF(
		pill.width() + (card.width() - pill.width()) * opening.width,
		pill.height()
			+ (card.height() + lyrics - pill.height()) * opening.height);
}

QRectF MusicIsland::islandRect(
		const Opening &opening,
		float64 lyricsBox) const {
	const auto scale = IslandScale();
	const auto at = [&](float64 open, float64 lyrics) {
		// The island grows from its own spot: down at the top edge, both ways in the middle.
		const auto size = islandSize(Opening(open), lyrics) * scale;
		const auto along = [](float64 share, float64 free) {
			return std::min(std::round(share * free), free);
		};
		return QPointF(
			along(_anchor.x(), std::max(_placedIn.width() - size.width(), 0.)),
			along(
				_anchor.y(),
				std::max(_placedIn.height() - size.height(), 0.)));
	};
	const auto pill = at(0., 0.);
	const auto card = at(1., 0.) * (1. - lyricsBox) + at(1., 1.) * lyricsBox;
	return QRectF(
		QPointF(
			pill.x() + (card.x() - pill.x()) * opening.width,
			pill.y() + (card.y() - pill.y()) * opening.height),
		islandSize(opening, lyricsBox) * scale);
}

QPointF MusicIsland::savedAnchor(QSize place) const {
	const auto scale = IslandScale();
	const auto pill = islandSize(Opening(0.), 0.) * scale;
	const auto margin = std::max(0, int(st::musicIslandShadow / 2));
	const auto share = [&](int stored, int full, float64 size) {
		const auto free = full - size;
		if (free <= 0.) {
			return 0.;
		}
		// The corners from the settings keep a gap, a dropped island may stand at the very edge.
		const auto gap = margin + st::musicIslandShadow * scale;
		const auto start = (stored <= 0)
			? gap
			: (stored >= 1000)
			? (free - gap)
			: (margin + stored / 1000. * (full - 2 * margin) - size / 2.);
		return std::clamp(start / free, 0., 1.);
	};
	const auto &settings = WhiteSettings::getInstance();
	return QPointF(
		share(settings.musicIslandFreeX(), place.width(), pill.width()),
		share(settings.musicIslandFreeY(), place.height(), pill.height()));
}

void MusicIsland::saveAnchor(QPointF anchor, QSize place) {
	const auto pill = islandSize(Opening(0.), 0.) * IslandScale();
	const auto margin = std::max(0, int(st::musicIslandShadow / 2));
	const auto stored = [&](float64 share, int full, float64 size) {
		const auto center = share * std::max(full - size, 0.) + size / 2.;
		const auto value = 1000. * (center - margin)
			/ std::max(full - 2 * margin, 1);
		// Rounded towards the edge, or the island would leave it by a pixel.
		return std::clamp(int((share <= 0.)
			? std::floor(value)
			: (share >= 1.)
			? std::ceil(value)
			: std::round(value)), 1, 999);
	};
	auto &settings = WhiteSettings::getInstance();
	settings.setMusicIslandPosition(4);
	settings.setMusicIslandFreeX(
		stored(anchor.x(), place.width(), pill.width()));
	settings.setMusicIslandFreeY(
		stored(anchor.y(), place.height(), pill.height()));
}

QPointF MusicIsland::draggedAnchor(QPoint point, QSize place) const {
	const auto size = islandSize(opening(), lyricsBoxProgress())
		* IslandScale();
	const auto share = [](float64 start, float64 free) {
		return (free > 0.) ? std::clamp(start / free, 0., 1.) : 0.;
	};
	return QPointF(
		share(
			point.x() - _grab.x() * size.width(),
			place.width() - size.width()),
		share(
			point.y() - _grab.y() * size.height(),
			place.height() - size.height()));
}

void MusicIsland::dragTo(QPoint global) {
	_dragPoint = global;
	const auto screen = isWindow() ? ScreenAt(global) : nullptr;
	_placedIn = screen ? screen->availableGeometry() : area();
	const auto point = (isWindow() || !_home)
		? global
		: _home->mapFromGlobal(global);
	_anchor = draggedAnchor(point - _placedIn.topLeft(), _placedIn.size());
	updatePosition();
}

MusicIsland::Layout MusicIsland::computeLayout(const Opening &opening) const {
	auto result = Layout();
	const auto place = islandRect(opening, lyricsBoxProgress());
	const auto expand = opening.content;
	result.island = QRectF(
		(place.topLeft() + _placedIn.topLeft() - pos()) / IslandScale(),
		islandSize(opening, lyricsBoxProgress()));
	result.radius = st::musicIslandCollapsedRadius
		+ (st::musicIslandExpandedRadius - st::musicIslandCollapsedRadius)
			* std::clamp(expand, 0., 1.);

	const auto origin = result.island.topLeft();
	const auto islandWidth = result.island.width();
	const auto islandHeight = result.island.height();
	const auto collapsed = CollapsedSize();
	const auto lerp = [&](float64 from, float64 to) {
		return from + (to - from) * expand;
	};
	const auto lerpRect = [&](const QRectF &from, const QRectF &to) {
		return QRectF(
			lerp(from.x(), to.x()),
			lerp(from.y(), to.y()),
			lerp(from.width(), to.width()),
			lerp(from.height(), to.height()));
	};

	const auto titleHeight = float64(TitleStyle().font->height);
	const auto performerHeight = float64(PerformerStyle().font->height);
	const auto performerSkip = float64(st::musicIslandPerformerSkip);

	const auto collapsedPadding = float64(st::musicIslandCollapsedPadding);
	const auto collapsedContent = collapsed.height() - 2 * collapsedPadding;
	const auto collapsedCoverSize = float64(st::musicIslandCollapsedCover);
	const auto collapsedCover = QRectF(
		collapsedPadding,
		collapsedPadding + (collapsedContent - collapsedCoverSize) / 2.,
		collapsedCoverSize,
		collapsedCoverSize);

	const auto bars = st::musicIslandEqualizerCount;
	const auto equalizerWidth = bars * st::musicIslandEqualizerWidth
		+ (bars - 1) * st::musicIslandEqualizerSkip;
	const auto equalizerSkip = collapsedPadding
		+ st::musicIslandEqualizerSkipRight
		+ equalizerWidth;
	const auto equalizer = QRectF(
		islandWidth - equalizerSkip,
		collapsedPadding
			+ (collapsedContent - st::musicIslandEqualizerHeight) / 2.,
		equalizerWidth,
		st::musicIslandEqualizerHeight);

	const auto collapsedTextX = collapsedCover.right()
		+ st::musicIslandTextSkip;
	const auto collapsedTextWidth = collapsed.width()
		- equalizerSkip
		- st::musicIslandTextSkip
		- collapsedTextX;
	const auto collapsedBlock = titleHeight + performerSkip + performerHeight;
	const auto collapsedTitleY = collapsedPadding
		+ (collapsedContent - collapsedBlock) / 2.;
	const auto collapsedPerformerY = collapsedTitleY
		+ titleHeight
		+ performerSkip;

	const auto padding = float64(st::musicIslandExpandedPadding);
	const auto coverSize = float64(st::musicIslandExpandedCover);
	const auto cover = QRectF(padding, padding, coverSize, coverSize);
	const auto textX = cover.right() + st::musicIslandTextSkip;
	const auto titleY = padding + st::musicIslandTitleTop;
	const auto performerY = titleY + titleHeight + performerSkip;

	const auto coverLocal = lerpRect(collapsedCover, cover);
	const auto textLocalX = lerp(collapsedTextX, textX);

	const auto playSize = float64(st::musicIslandPlaySize);
	const auto controlSize = float64(st::musicIslandControlSize);
	const auto controlSkip = float64(st::musicIslandControlSkip);
	const auto playY = coverLocal.bottom() - playSize;
	const auto sideY = playY + (playSize - controlSize) / 2.;
	result.previous = QRectF(textLocalX, sideY, controlSize, controlSize)
		.translated(origin);
	result.playPause = QRectF(
		textLocalX + controlSize + controlSkip,
		playY,
		playSize,
		playSize).translated(origin);
	result.next = QRectF(
		textLocalX + controlSize + controlSkip + playSize + controlSkip,
		sideY,
		controlSize,
		controlSize).translated(origin);
	{
		// Playback modes, flush right: [order] [repeat] [speed?].
		const auto modeSize = float64(st::musicIslandModeSize);
		const auto modeSkip = float64(st::musicIslandModeSkip);
		const auto modeY = playY + (playSize - modeSize) / 2.;
		auto right = islandWidth - padding;
		if (hasSpeedControl()) {
			const auto speedWidth = float64(st::musicIslandSpeedWidth);
			const auto speedHeight = float64(st::musicIslandSpeedHeight);
			result.speed = QRectF(
				right - speedWidth,
				playY + (playSize - speedHeight) / 2.,
				speedWidth,
				speedHeight).translated(origin);
			right -= speedWidth + modeSkip;
		}
		result.repeat = QRectF(right - modeSize, modeY, modeSize, modeSize)
			.translated(origin);
		right -= modeSize + modeSkip;
		result.order = QRectF(right - modeSize, modeY, modeSize, modeSize)
			.translated(origin);
	}
	const auto headerButtonY = st::musicIslandCloseSkip;
	const auto closeSize = float64(st::musicIslandCloseSize);
	const auto saveSize = float64(st::musicIslandSaveSize);
	const auto controlGap = float64(st::musicIslandControlSkip);
	const auto canSave = (profileMusicState() >= 0);

	// Right-aligned top rail packed flush-right: [lyrics?] [save?] [close].
	const auto lyricsSize = float64(st::musicIslandLyricsButtonSize);
	const auto showLyricsBtn = WhiteSettings::getInstance().musicLyricsEnabled()
		&& WhiteSettings::getInstance().musicLyricsKaraokeButton();
	auto railRight = islandWidth - float64(st::musicIslandCloseSkip);
	result.close = QRectF(
		railRight - closeSize,
		headerButtonY,
		closeSize,
		closeSize).translated(origin);
	auto railCursor = result.close.left() - origin.x() - controlGap - saveSize;
	if (canSave) {
		result.saveProfile = QRectF(
			railCursor,
			headerButtonY,
			saveSize,
			saveSize).translated(origin);
		railCursor -= controlGap + lyricsSize;
	} else {
		railCursor -= 0.; // keep cursor at save slot start
		railCursor = result.close.left() - origin.x() - controlGap - lyricsSize;
	}
	if (showLyricsBtn) {
		result.lyricsButton = QRectF(
			railCursor,
			headerButtonY,
			lyricsSize,
			lyricsSize).translated(origin);
	}

	// The leftmost occupied x of the entire top rail, in island coords, is the
	// cut-point used to bound how wide the track title may stretch.
	auto railCutX = result.close.left() - origin.x();
	if (canSave) {
		railCutX = std::min(railCutX, result.saveProfile.left() - origin.x());
	}
	if (showLyricsBtn) {
		railCutX = std::min(railCutX, result.lyricsButton.left() - origin.x());
	}

	const auto volumeRowTop = coverLocal.bottom()
		+ st::musicIslandVolumeTop;
	const auto volumeIconSize = float64(st::musicIslandVolumeIconSize);
	result.volumeToggle = QRectF(
		padding,
		volumeRowTop,
		volumeIconSize,
		volumeIconSize).translated(origin);
	result.volume = QRectF(
		padding + volumeIconSize + st::musicIslandVolumeSkip,
		volumeRowTop + (volumeIconSize - st::musicIslandVolumeHeight) / 2.,
		islandWidth
			- 2 * padding
			- volumeIconSize
			- st::musicIslandVolumeSkip,
		st::musicIslandVolumeHeight).translated(origin);

	const auto seekBand = float64(st::musicIslandSeekHeightOver);
	const auto seekHeight = float64(
		(_hoveredPart == Part::Seek || _seeking)
			? st::musicIslandSeekHeightOver
			: st::musicIslandSeekHeight);
	const auto timeHeight = float64(TimeStyle().font->height);
	const auto timesTop = ExpandedSize().height()
		- st::musicIslandExpandedPaddingBottom
		- timeHeight
		+ coverLocal.bottom()
		- cover.bottom();
	const auto seekCenter = volumeRowTop
		+ volumeIconSize
		+ st::musicIslandSeekTop
		+ seekBand / 2.;
	result.seek = QRectF(
		padding,
		seekCenter - seekHeight / 2.,
		islandWidth - 2 * padding,
		seekHeight).translated(origin);
	result.timesTop = timesTop + origin.y();
	{
		const auto lyricsTop = timesTop + timeHeight + st::musicIslandLyricsTop;
		result.lyricsBox = QRectF(
			padding,
			lyricsTop,
			islandWidth - 2 * padding,
			st::musicIslandLyricsHeight * lyricsBoxProgress()).translated(origin);
	}

	const auto progressInset = float64(st::musicIslandCollapsedRadius) / 2.;
	result.collapsedProgress = QRectF(
		progressInset,
		islandHeight - collapsedPadding + 1,
		islandWidth - 2 * progressInset,
		2.).translated(origin);

	result.cover = coverLocal.translated(origin);
	result.equalizer = equalizer.translated(origin);
	result.title = QPointF(
		textLocalX,
		lerp(collapsedTitleY, titleY)) + origin;
	result.performer = QPointF(
		textLocalX,
		lerp(collapsedPerformerY, performerY)) + origin;
	const auto expandedTextWidth = std::max(0, int(base::SafeRound(
		railCutX - textLocalX - 2.)));
	result.textWidth = std::max(0, int(base::SafeRound(
		lerp(collapsedTextWidth, float64(expandedTextWidth)))));

	// A dedicated click region covering the title + performer strip, used to
	// open the source message when the island is expanded ("click the name").
	const auto blockTop = lerp(collapsedTitleY, titleY);
	const auto blockBottom = blockTop + titleHeight + performerSkip + performerHeight;
	result.titleZone = QRectF(
		textLocalX,
		blockTop,
		result.textWidth,
		blockBottom - blockTop).translated(origin);

	return result;
}

float64 MusicIsland::displayedProgress() const {
	return _seeking
		? _seekProgress
		: std::clamp(_playback->value(), 0., 1.);
}

bool MusicIsland::artMode() const {
	return artProgress() > 0.5;
}

float64 MusicIsland::coverProgress() const {
	return _coverPending ? 0. : _coverFade.value(1.);
}

float64 MusicIsland::artProgress() const {
	if (!WhiteSettings::getInstance().musicIslandCoverColors()) {
		return 0.;
	}
	const auto colored = [](const CoverData &cover) {
		return (cover.hasArt && cover.accent.isValid()) ? 1. : 0.;
	};
	const auto from = colored(_coverBefore);
	return from + (colored(_cover) - from) * coverProgress();
}

QColor MusicIsland::titleFg() const {
	return anim::color(
		st::windowBoldFg->c,
		QColor(255, 255, 255),
		artProgress());
}

QColor MusicIsland::subFg() const {
	return anim::color(
		st::windowSubTextFg->c,
		QColor(255, 255, 255, 168),
		artProgress());
}

QColor MusicIsland::iconFg() const {
	return anim::color(
		st::windowBoldFg->c,
		QColor(255, 255, 255, 236),
		artProgress());
}

QColor MusicIsland::tone() const {
	return _tone.isValid()
		? anim::color(_toneBefore, _tone, _toneFade.value(1.))
		: st::windowBgActive->c;
}

void MusicIsland::changeTone() {
	if (_coverPending) {
		return;
	}
	const auto line = (hasLyrics() && _lyricsActive >= 0)
		? LyricsLineTone(_lyrics.lines[_lyricsActive].text)
		: QColor();
	const auto target = LightTone(line.isValid()
		? line
		: _cover.tone.isValid()
		? _cover.tone
		: st::windowBgActive->c);
	if (_tone == target) {
		return;
	}
	_toneBefore = _tone.isValid() ? tone() : target;
	_tone = target;
	_toneFade.start(
		[=] { update(); },
		0.,
		1.,
		kToneDuration,
		anim::easeOutCubic);
}

void MusicIsland::loadCover() {
	_coverLifetime.destroy();
	auto before = std::exchange(_cover, CoverData());
	if (!_coverPending) {
		_coverBefore = std::move(before);
		_coverPending = true;
	}
	base::call_delayed(kCoverWait, this, [=, id = _songId] {
		if (_coverPending && _songId == id) {
			startCoverFade();
		}
	});

	const auto document = _songId.audio();
	if (!document) {
		_mediaView = nullptr;
		update();
		return;
	}
	_mediaView = document->createMediaView();

	if (const auto external = Whitegram::Music::ExternalTrack(document)) {
		const auto url = external->artworkUrl;
		Whitegram::Music::CoverLoaded(
		) | rpl::filter(rpl::mappers::_1 == url) | rpl::take(
			1
		) | rpl::on_next([=](const QString &) {
			buildCover(Whitegram::Music::Cover(url));
		}, _coverLifetime);
		buildCover(Whitegram::Music::Cover(url));
		return;
	}
	const auto ready = [=] {
		return _mediaView && _mediaView->thumbnail();
	};
	if (document->isSongWithCover() && !ready()) {
		_mediaView->thumbnailWanted(Data::FileOrigin(_contextId));
		document->session().downloaderTaskFinished(
		) | rpl::take_while([=] {
			if (!ready()) {
				return true;
			}
			buildCover(_mediaView->thumbnail()->original());
			return false;
		}) | rpl::start(_coverLifetime);
	}
	buildCover(ready() ? _mediaView->thumbnail()->original() : QImage());
}

void MusicIsland::buildCover(QImage source) {
	const auto generation = ++_coverGeneration;
	const auto weak = base::make_weak(this);
	const auto performer = _performerRaw;
	const auto title = _titleRaw;
	const auto artSize = st::musicIslandExpandedCover
		* style::DevicePixelRatio()
		* 2;
	crl::async([=, source = std::move(source)]() mutable {
		if (source.isNull() && !(performer.isEmpty() && title.isEmpty())) {
			const auto fetched = White::Ui::Itunes::FetchCover(
				performer,
				title,
				600);
			if (!fetched.isNull()) {
				source = fetched.toImage();
			}
		}
		auto art = QImage();
		auto blurred = QImage();
		auto accent = std::optional<QColor>();
		auto tone = QColor();
		if (!source.isNull()) {
			art = source.scaled(
				artSize,
				artSize,
				Qt::KeepAspectRatioByExpanding,
				Qt::SmoothTransformation);
			blurred = Images::BlurLargeImage(
				source.scaled(
					kBlurredCoverSize,
					kBlurredCoverSize,
					Qt::KeepAspectRatioByExpanding,
					Qt::SmoothTransformation)
				.convertToFormat(QImage::Format_ARGB32_Premultiplied),
				kBlurRadius);
			accent = ExtractAccent(source);
			tone = CoverTones(source).first;
		}
		crl::on_main([=, art = std::move(art), blurred = std::move(blurred)]()
		mutable {
			const auto strong = weak.get();
			if (!strong) {
				return;
			}
			auto cover = CoverData();
			cover.hasArt = !art.isNull();
			if (cover.hasArt) {
				cover.art = Ui::PixmapFromImage(std::move(art));
				cover.blurred = Ui::PixmapFromImage(std::move(blurred));
				cover.tone = tone;
				if (accent) {
					cover.accent = *accent;
				}
			}
			strong->applyCover(std::move(cover), generation);
		});
	});
}

void MusicIsland::applyCover(CoverData cover, int generation) {
	if (generation != _coverGeneration) {
		return;
	}
	auto before = std::exchange(_cover, std::move(cover));
	if (!_coverPending && coverProgress() > 0.5) {
		_coverBefore = std::move(before);
	}
	startCoverFade();
	if (_lyricsWindow) {
		_lyricsWindow->setCover(_cover.art, _cover.blurred, _cover.accent);
	}
	update();
}

void MusicIsland::startCoverFade() {
	_coverPending = false;
	_coverFade.start(
		[=] { update(); },
		0.,
		1.,
		kCoverDuration,
		anim::easeOutCubic);
	changeTone();
}

void MusicIsland::loadCustomBackground() {
	const auto &settings = WhiteSettings::getInstance();
	if (!settings.musicIslandCustomBackgroundEnabled()) {
		_customBackground = QPixmap();
		return;
	}
	const auto path = settings.musicIslandCustomBackgroundPath();
	auto image = QImage(path);
	if (image.isNull()) {
		_customBackground = QPixmap();
		return;
	}
	constexpr auto kMaxSide = 1920;
	if (std::max(image.width(), image.height()) > kMaxSide) {
		image = image.scaled(
			kMaxSide,
			kMaxSide,
			Qt::KeepAspectRatio,
			Qt::SmoothTransformation);
	}
	if (settings.musicIslandCustomBackgroundBlur()) {
		image = Images::BlurLargeImage(std::move(image), kBlurRadius);
	}
	_customBackground = Ui::PixmapFromImage(std::move(image));
}

void MusicIsland::activate(Part part, QPoint onPoint) {
	onPoint = (QPointF(onPoint) / IslandScale()).toPoint();
	const auto player = Media::Player::instance();
	const auto type = AudioMsgId::Type::Song;
	switch (part) {
	case Part::PlayPause:
		player->playPause(type);
		break;
	case Part::Previous:
		player->previous(type);
		break;
	case Part::Next:
		player->next(type);
		break;
	case Part::Close:
		player->stopAndClose();
		break;
	case Part::SaveProfile:
		toggleProfileMusic();
		break;
	case Part::LyricsButton:
	case Part::LyricsZone:
		openLyricsWindow();
		break;
	case Part::Repeat:
		toggleRepeat();
		break;
	case Part::Order:
		showOrderMenu();
		break;
	case Part::Speed:
		showSpeedMenu();
		break;
	case Part::VolumeToggle: {
		const auto current = songVolume();
		applySongVolume(current > 0.
			? 0.
			: Core::App().settings().rememberedSongVolume());
	} break;
	case Part::Cover:
	case Part::Body: {
		const auto &settings = WhiteSettings::getInstance();
		const auto mode = settings.musicIslandExpandMode();
		const auto expanded = expandProgress() > 0.85;
		const auto inTitleZone = computeLayout(opening()).titleZone.contains(
			QPointF(onPoint) / IslandScale());
		const auto opensTrack = settings.musicIslandClickOpensTrack();

		if (mode == 0) {
			// Pure-hover mode: there is no pin concept, a tap on the title
			// strip simply jumps to the message.
			if (expanded && inTitleZone && opensTrack) {
				showTrackMessage();
			}
		} else if (!expanded) {
			// First tap: expand and remember it (keeps the pill open after a
			// quick hover flicker or when the pointer slides a hair away).
			_forceExpanded = true;
			updateExpanded();
		} else if (inTitleZone && opensTrack) {
			// Tapping the actual song/artist text opens the source message.
			showTrackMessage();
		} else {
			// Any other tap on the body when already expanded toggles the
			// "stick open" behaviour.
			_forceExpanded = !_forceExpanded;
			updateExpanded();
		}
	} break;
	default:
		break;
	}
}

void MusicIsland::hintLockedPosition() {
	const auto now = crl::now();
	if (now - _lockedHintAt < crl::time(3000)) {
		return;
	}
	_lockedHintAt = now;
	const auto id = Lang::GetInstance().id();
	const auto baseId = Lang::GetInstance().baseId();
	const auto ru = id.startsWith(u"ru"_q) || baseId.startsWith(u"ru"_q);
	_controller->uiShow()->showToast(ru
		? QString::fromUtf8("Островок закреплён. Чтобы открепить, нажмите на него правой кнопкой мыши.")
		: QString("The island is locked in place. Right-click it to unlock."));
}

void MusicIsland::showTrackMessage() {
	if (!_contextId) {
		return;
	}
	const auto item = _controller->session().data().message(_contextId);
	if (item) {
		if (isWindow()) {
			_controller->window().activate();
		}
		_controller->showMessage(item);
	}
}

bool MusicIsland::canSaveToProfile() const {
	const auto document = _songId.audio();
	if (!document
		|| !document->isMusicForProfile()
		|| Whitegram::Music::IsExternal(document)) {
		return false;
	}
	return !_controller->session().data().savedMusic().has(document);
}

int MusicIsland::profileMusicState() const {
	const auto document = _songId.audio();
	if (!document
		|| !document->isMusicForProfile()
		|| Whitegram::Music::IsExternal(document)) {
		return -1;
	}
	return _controller->session().data().savedMusic().has(document) ? 1 : 0;
}

void MusicIsland::toggleProfileMusic() {
	const auto document = _songId.audio();
	if (!document || !document->isMusicForProfile()) {
		return;
	}
	auto &saved = _controller->session().data().savedMusic();
	const auto silent = _lyricsWindow && _lyricsWindow->shown();
	if (!saved.has(document)) {
		if (silent) {
			saved.save(document, _contextId);
			update();
		} else {
			saveToProfile();
		}
		return;
	}
	saved.remove(document);
	if (silent) {
		update();
		return;
	}
	const auto ru = Lang::GetInstance().id().startsWith(u"ru"_q)
		|| Lang::GetInstance().baseId().startsWith(u"ru"_q);
	_controller->uiShow()->showToast(ru
		? QString::fromUtf8("Трек убран из профиля")
		: QString("Removed from your profile music"));
	update();
}

void MusicIsland::saveToProfile() {
	const auto document = _songId.audio();
	if (!document || !canSaveToProfile()) {
		return;
	}
	_controller->session().data().savedMusic().save(document, _contextId);
	_controller->uiShow()->showToast({
		.text = { tr::lng_saved_music_added(tr::now) },
		.iconLottie = u"toast/save_to_music"_q,
		.iconLottieSize = st::toastLottieIconSize,
	});
	update();
}

float64 MusicIsland::songVolume() const {
	return Core::App().settings().songVolume();
}

void MusicIsland::applySongVolume(float64 volume) {
	volume = std::clamp(volume, 0., 1.);
	if (volume > 0.) {
		Core::App().settings().setRememberedSongVolume(volume);
	}
	if (volume != songVolume()) {
		if (const auto audio = Media::Player::mixer()) {
			audio->setSongVolume(volume);
		}
		Core::App().settings().setSongVolume(volume);
	}
	update();
}

const style::icon &MusicIsland::volumeIcon() const {
	const auto volume = _volumeDragging
		? _volumeDragProgress
		: songVolume();
	if (volume <= 0.) {
		return st::musicIslandIconVolume0;
	} else if (volume < 0.66) {
		return st::musicIslandIconVolume1;
	}
	return st::musicIslandIconVolume2;
}

float64 MusicIsland::volumeProgressFor(QPoint point) const {
	point = (QPointF(point) / IslandScale()).toPoint();
	const auto layout = computeLayout(opening());
	if (layout.volume.width() <= 0.) {
		return 0.;
	}
	return std::clamp(
		(point.x() - layout.volume.left()) / layout.volume.width(),
		0.,
		1.);
}

MusicIsland::Part MusicIsland::partAt(QPoint point) const {
	point = (QPointF(point) / IslandScale()).toPoint();
	const auto expand = expandProgress();
	const auto layout = computeLayout(opening());
	if (!layout.island.contains(QPointF(point))) {
		return Part::None;
	}
	if (expand > 0.5) {
		if (layout.close.contains(QPointF(point))) {
			return Part::Close;
		} else if (profileMusicState() >= 0
			&& layout.saveProfile.contains(QPointF(point))) {
			return Part::SaveProfile;
		} else if (!layout.lyricsButton.isNull()
			&& layout.lyricsButton.contains(QPointF(point))) {
			return Part::LyricsButton;
		} else if (lyricsPanelVisible(expand)
			&& layout.lyricsBox.contains(QPointF(point))) {
			return Part::LyricsZone;
		} else if (layout.titleZone.contains(QPointF(point))) {
			// Title/artist strip is intentionally NOT a control: it reuses the
			// Body semantics so a tap can either expand the pill (collapsed)
			// or jump to the message when already expanded.
			return Part::Body;
		} else if (layout.volumeToggle.contains(QPointF(point))) {
			return Part::VolumeToggle;
		} else if (layout.playPause.contains(QPointF(point))) {
			return Part::PlayPause;
		} else if (layout.previous.contains(QPointF(point))) {
			return Part::Previous;
		} else if (layout.next.contains(QPointF(point))) {
			return Part::Next;
		} else if (!layout.speed.isEmpty()
			&& layout.speed.contains(QPointF(point))) {
			return Part::Speed;
		} else if (layout.repeat.contains(QPointF(point))) {
			return Part::Repeat;
		} else if (layout.order.contains(QPointF(point))) {
			return Part::Order;
		}
		const auto extend = float64(st::musicIslandSeekKnob);
		const auto seekArea = layout.seek.marginsAdded(
			QMarginsF(0., extend, 0., extend));
		if (seekArea.contains(QPointF(point))) {
			return Part::Seek;
		}
		const auto volumeExtend = float64(st::musicIslandVolumeKnob);
		const auto volumeArea = layout.volume.marginsAdded(
			QMarginsF(0., volumeExtend, 0., volumeExtend));
		if (volumeArea.contains(QPointF(point))) {
			return Part::Volume;
		}
	}
	if (layout.cover.contains(QPointF(point))) {
		return Part::Cover;
	}
	return Part::Body;
}

float64 MusicIsland::seekProgressFor(QPoint point) const {
	point = (QPointF(point) / IslandScale()).toPoint();
	const auto layout = computeLayout(opening());
	if (layout.seek.width() <= 0.) {
		return 0.;
	}
	return std::clamp(
		(point.x() - layout.seek.left()) / layout.seek.width(),
		0.,
		1.);
}

void MusicIsland::paintEvent(QPaintEvent *e) {
	const auto shown = shownProgress();
	if (shown <= 0.) {
		return;
	}
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	const auto open = opening();
	const auto expand = expandProgress();
	const auto layout = computeLayout(open);

	p.scale(IslandScale(), IslandScale());
	p.setOpacity(shown);
	if (shown < 1.) {
		const auto scale = 0.88 + 0.12 * shown;
		const auto center = layout.island.center();
		p.translate(center);
		p.scale(scale, scale);
		p.translate(-center);
	}

	paintShadow(p, layout);
	paintBackground(p, layout);
	paintCoverArt(p, layout);
	paintTexts(p, layout, expand);
	p.save();
	if (_openingMoves) {
		// The rows are already at their places while the island is still too small for them.
		auto path = QPainterPath();
		path.addRoundedRect(layout.island, layout.radius, layout.radius);
		p.setClipPath(path, Qt::IntersectClip);
	}
	const auto rise = kOpeningLooks[_openingStyle].rise;
	const auto paintRow = [&](int index, auto &&paint) {
		const auto share = open.rows[index];
		if (share > 0.) {
			p.translate(0., (1. - share) * rise);
			paint(std::min(share, 1.));
			p.translate(0., (share - 1.) * rise);
		}
	};
	paintRow(0, [&](float64 opacity) {
		paintControls(p, layout, opacity);
		paintModes(p, layout, opacity);
	});
	paintRow(1, [&](float64 opacity) {
		paintVolume(p, layout, opacity);
	});
	paintRow(2, [&](float64 opacity) {
		paintSeek(p, layout, opacity);
		paintTimes(p, layout, opacity);
	});
	paintRow(3, [&](float64 opacity) {
		if (lyricsPanelVisible(opacity)) {
			paintLyrics(p, layout, opacity);
		}
	});
	// The pill's own marks are gone before the card's buttons come to their place.
	const auto pill = 1. - 2. * expand;
	if (pill > 0.) {
		if (WhiteSettings::getInstance().musicIslandEqualizer()) {
			paintEqualizer(p, layout, pill);
		}
		paintCollapsedProgress(p, layout, pill);
	}
	p.restore();
}

void MusicIsland::paintShadow(QPainter &p, const Layout &layout) const {
	const auto opacity = p.opacity();
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0));
	for (auto i = kShadowLayers; i >= 1; --i) {
		const auto grow = float64(i) * st::musicIslandShadow / kShadowLayers;
		const auto rect = layout.island.marginsAdded(
			QMarginsF(grow, grow * 0.6, grow, grow));
		p.setOpacity(opacity * 0.05);
		p.drawRoundedRect(rect, layout.radius + grow, layout.radius + grow);
	}
	p.setOpacity(opacity);
}

void MusicIsland::paintBackground(QPainter &p, const Layout &layout) {
	const auto &look = Whitegram::Music::Style();
	// There is no chat to blur behind an island over other applications.
	const auto glass = look.islandGlass && !isWindow();
	if (glass) {
		// The snapshot is in widget pixels, so it is painted without the island scale.
		const auto scale = IslandScale();
		p.save();
		p.resetTransform();
		WhiteFeatures::GlassEffect::PaintSpotBackdrop(
			p,
			this,
			QRectF(
				layout.island.topLeft() * scale,
				layout.island.size() * scale),
			layout.radius * scale);
		p.restore();
	}
	// On glass the island's own colour is only a tint over the blurred chat.
	const auto full = p.opacity();
	const auto opacity = full * (glass ? look.islandGlassTint / 100. : 1.);

	auto path = QPainterPath();
	path.addRoundedRect(layout.island, layout.radius, layout.radius);

	p.save();
	p.setClipPath(path);
	const auto share = coverProgress();
	if (share < 1.) {
		p.setOpacity(opacity * (glass ? (1. - share) : 1.));
		paintWash(p, layout.island, _coverBefore);
	}
	if (share > 0.) {
		p.setOpacity(opacity * share);
		paintWash(p, layout.island, _cover);
	}
	if (glass) {
		p.setOpacity(full);
		auto specular = QRadialGradient(
			QPointF(
				layout.island.left() + layout.island.width() * 0.18,
				layout.island.top() - layout.island.height() * 0.1),
			std::max(layout.island.width(), layout.island.height()) * 0.8);
		specular.setColorAt(0., QColor(255, 255, 255, 46));
		specular.setColorAt(0.55, QColor(255, 255, 255, 10));
		specular.setColorAt(1., QColor(255, 255, 255, 0));
		p.fillRect(layout.island, specular);
	}
	const auto &settings = WhiteSettings::getInstance();
	if (!_customBackground.isNull()
		&& settings.musicIslandCustomBackgroundEnabled()) {
		p.setOpacity(opacity
			* settings.musicIslandCustomBackgroundOpacity() / 100.);
		const auto source = QRectF(QPointF(), QSizeF(_customBackground.size()));
		switch (settings.musicIslandCustomBackgroundMode()) {
		case 1: {
			const auto target = source.size().scaled(
				layout.island.size(),
				Qt::KeepAspectRatio);
			p.drawPixmap(QRectF(
				layout.island.center()
					- QPointF(target.width() / 2., target.height() / 2.),
				target), _customBackground, source);
		} break;
		case 2:
			p.drawPixmap(layout.island, _customBackground, source);
			break;
		default:
			DrawToFill(p, layout.island, _customBackground);
			break;
		}
		p.setOpacity(opacity);
		const auto dim = settings.musicIslandCustomBackgroundDim();
		if (dim > 0) {
			p.fillRect(layout.island, QColor(0, 0, 0, 255 * dim / 100));
		}
	}
	p.restore();

	const auto line = float64(st::lineWidth);
	const auto border = anim::color(
		st::shadowFg->c,
		QColor(255, 255, 255, 40),
		artProgress());
	p.setBrush(Qt::NoBrush);
	if (glass) {
		// A lit rim from the top-left, like the karaoke glass cards.
		auto rim = QLinearGradient(
			layout.island.topLeft(),
			layout.island.bottomRight());
		rim.setColorAt(0., QColor(255, 255, 255, 120));
		rim.setColorAt(0.35, QColor(255, 255, 255, 34));
		rim.setColorAt(0.7, QColor(255, 255, 255, 14));
		rim.setColorAt(1., QColor(255, 255, 255, 60));
		p.setPen(QPen(QBrush(rim), 1.5));
	} else {
		p.setPen(QPen(border, line));
	}
	p.drawRoundedRect(
		layout.island.marginsRemoved(
			QMarginsF(line / 2., line / 2., line / 2., line / 2.)),
		layout.radius,
		layout.radius);
}

void MusicIsland::paintWash(
		QPainter &p,
		const QRectF &rect,
		const CoverData &cover) const {
	const auto &settings = WhiteSettings::getInstance();
	if (!cover.hasArt
		|| !cover.accent.isValid()
		|| !settings.musicIslandCoverColors()) {
		p.fillRect(rect, st::windowBg);
		auto card = QLinearGradient(rect.topLeft(), rect.bottomLeft());
		card.setColorAt(0., QColor(255, 255, 255, 26));
		card.setColorAt(0.45, QColor(255, 255, 255, 0));
		card.setColorAt(1., QColor(0, 0, 0, 26));
		p.fillRect(rect, card);
		return;
	}
	// The wash deepens toward the bottom, so white text and controls stay readable.
	auto gradient = QLinearGradient(rect.topLeft(), rect.bottomLeft());
	gradient.setColorAt(0., AdjustLightness(cover.accent, 1.28));
	gradient.setColorAt(0.55, AdjustLightness(cover.accent, 1.0));
	gradient.setColorAt(1., AdjustLightness(cover.accent, 0.62));
	p.fillRect(rect, gradient);

	if (!cover.blurred.isNull() && settings.musicIslandBlurCover()) {
		const auto opacity = p.opacity();
		p.setOpacity(opacity * 0.38);
		DrawToFill(p, rect, cover.blurred);
		p.setOpacity(opacity);
	}

	// Gentle bottom vignette for depth, no harsh gloss.
	auto shade = QLinearGradient(rect.topLeft(), rect.bottomLeft());
	shade.setColorAt(0., QColor(0, 0, 0, 0));
	shade.setColorAt(0.6, QColor(0, 0, 0, 0));
	shade.setColorAt(1., QColor(0, 0, 0, 46));
	p.fillRect(rect, shade);
}

void MusicIsland::paintCoverArt(QPainter &p, const Layout &layout) const {
	const auto expand = expandProgress();
	const auto radius = st::musicIslandCollapsedCoverRadius
		+ (st::musicIslandExpandedCoverRadius
			- st::musicIslandCollapsedCoverRadius) * expand;
	const auto back = anim::color(
		st::windowBgOver->c,
		QColor(255, 255, 255, 28),
		artProgress());

	auto path = QPainterPath();
	path.addRoundedRect(layout.cover, radius, radius);

	const auto full = p.opacity();
	const auto paint = [&](const CoverData &cover, float64 opacity, float64 zoom) {
		if (opacity <= 0.) {
			return;
		}
		p.setOpacity(full * opacity);
		if (cover.art.isNull()) {
			p.fillRect(layout.cover, back);
			PaintNoCover(p, layout.cover, subFg());
		} else {
			const auto grow = layout.cover.width() * (zoom - 1.) / 2.;
			DrawToFill(
				p,
				layout.cover.marginsAdded({ grow, grow, grow, grow }),
				cover.art);
		}
	};
	const auto share = coverProgress();
	p.save();
	p.setClipPath(path, Qt::IntersectClip);
	// Only a picture can hide the old one, the empty cover lets it through.
	const auto hidden = _cover.art.isNull() ? share : (share < 1.) ? 0. : 1.;
	paint(_coverBefore, 1. - hidden, 1. + 0.1 * share);
	paint(_cover, share, 1.2 - 0.2 * share);
	p.restore();

	const auto line = float64(st::lineWidth);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(
		anim::color(
			st::shadowFg->c,
			QColor(255, 255, 255, 44),
			artProgress()),
		line));
	p.drawRoundedRect(layout.cover, radius, radius);
}

void MusicIsland::paintTexts(
		QPainter &p,
		const Layout &layout,
		float64 expand) const {
	const auto width = layout.textWidth;
	if (width <= 0) {
		return;
	}
	const auto now = crl::now();
	const auto snapped = [&](float64 value) {
		return _openingMoves ? value : base::SafeRound(value);
	};
	const auto left = snapped(layout.title.x());
	const auto titleTop = snapped(layout.title.y());
	const auto lineTop = snapped(layout.performer.y());
	const auto opacity = p.opacity();

	const auto draw = [&](
			const Ui::Text::String &text,
			QPointF position,
			const QColor &color,
			float64 share) {
		if (text.isEmpty() || share <= 0.) {
			return;
		}
		p.setOpacity(opacity * share);
		p.save();
		p.translate(position);
		p.setPen(color);
		text.draw(p, {
			.availableWidth = width,
			.now = now,
			.elisionLines = 1,
		});
		p.restore();
	};
	// The old text leaves and the new one follows it, sideways for a track and upwards for a line.
	const auto change = [&](
			const Ui::Text::String &before,
			const QColor &beforeColor,
			const Ui::Text::String &after,
			const QColor &afterColor,
			QRectF rect,
			float64 progress,
			QPointF travel,
			float64 share) {
		if (progress >= 1.) {
			draw(after, rect.topLeft(), afterColor, share);
			return;
		}
		p.save();
		p.setClipRect(rect, Qt::IntersectClip);
		draw(
			before,
			rect.topLeft() - travel * progress,
			beforeColor,
			share * (1. - progress));
		draw(
			after,
			rect.topLeft() + travel * (1. - progress),
			afterColor,
			share * progress);
		p.restore();
	};
	const auto across = QPointF(width * 0.25, 0.);
	const auto track = _trackFade.value(1.);

	const auto titleHeight = TitleStyle().font->height;
	const auto titleRect = QRectF(left, titleTop, width, titleHeight + 2);
	const auto full = _title.maxWidth();
	if (full > width && _expanded && !_openingMoves && track >= 1.) {
		const auto offset = MarqueeOffset(full - width, now - _marqueeStart);
		p.save();
		p.setClipRect(titleRect, Qt::IntersectClip);
		p.setPen(titleFg());
		_title.draw(p, {
			.position = QPoint(int(left - base::SafeRound(offset)), int(titleTop)),
			.availableWidth = full,
			.now = now,
		});
		p.restore();
	} else {
		change(
			_titleBefore,
			titleFg(),
			_title,
			titleFg(),
			titleRect,
			track,
			across,
			1.);
	}

	// Collapsed the island shows the sung line, expanded the performer.
	const auto lineHeight = PerformerStyle().font->height + 2;
	const auto lineRect = QRectF(left, lineTop, width, lineHeight);
	const auto captionFade = _captionFade.value(1.);
	const auto lyric = _caption.lyric || (captionFade < 1.);
	const auto captionShare = lyric ? std::clamp(1. - 2. * expand, 0., 1.) : 0.;
	const auto color = [&](const Caption &caption) {
		return caption.lyric ? titleFg() : subFg();
	};
	if (captionShare > 0.) {
		change(
			_captionBefore.text,
			color(_captionBefore),
			_caption.text,
			color(_caption),
			lineRect,
			captionFade,
			(_captionAcross
				? across
				: QPointF(0., (_lyricsDirection < 0) ? -lineHeight : lineHeight)),
			captionShare);
	}
	const auto performerShare = lyric
		? std::clamp(2. * expand - 1., 0., 1.)
		: 1.;
	if (performerShare > 0.) {
		change(
			_performerBefore,
			subFg(),
			_performer,
			subFg(),
			lineRect,
			track,
			across,
			performerShare);
	}
	p.setOpacity(opacity);
}

void MusicIsland::paintControls(
		QPainter &p,
		const Layout &layout,
		float64 opacity) const {
	const auto base = p.opacity();
	p.setOpacity(base * opacity);

	const auto art = artMode();
	const auto player = Media::Player::instance();
	const auto type = AudioMsgId::Type::Song;
	const auto paintButton = [&](
			const QRectF &rect,
			const style::icon &icon,
			Part part,
			bool enabled,
			bool filled) {
		const auto over = enabled && (_hoveredPart == part);
		const auto pressed = enabled && (_pressedPart == part);
		auto alpha = 0;
		if (filled) {
			alpha = pressed ? 56 : (over ? 44 : 28);
		} else if (pressed) {
			alpha = 40;
		} else if (over) {
			alpha = 26;
		}
		if (alpha > 0) {
			auto background = art ? QColor(255, 255, 255) : st::windowBoldFg->c;
			background.setAlpha(alpha);
			p.setPen(Qt::NoPen);
			p.setBrush(background);
			p.drawEllipse(rect);
		}
		auto color = iconFg();
		if (!enabled) {
			color.setAlpha(color.alpha() / 3);
		}
		icon.paintInCenter(p, rect.toRect(), color);
	};

	paintButton(
		layout.previous,
		st::musicIslandIconPrevious,
		Part::Previous,
		player->previousAvailable(type),
		false);
	paintButton(
		layout.playPause,
		_playing ? st::musicIslandIconPause : st::musicIslandIconPlay,
		Part::PlayPause,
		true,
		true);
	paintButton(
		layout.next,
		st::musicIslandIconNext,
		Part::Next,
		player->nextAvailable(type),
		false);
	paintButton(
		layout.close,
		st::musicIslandIconClose,
		Part::Close,
		true,
		false);
	const auto hoverDisc = [&](const QRectF &rect, Part part) {
		const auto alpha = (_pressedPart == part) ? 40 : (_hoveredPart == part) ? 26 : 0;
		if (alpha > 0) {
			auto background = art ? QColor(255, 255, 255) : st::windowBoldFg->c;
			background.setAlpha(alpha);
			p.setPen(Qt::NoPen);
			p.setBrush(background);
			p.drawEllipse(rect);
		}
	};
	const auto stroke = std::max(1.4, float64(st::lineWidth) * 1.6);
	const auto profile = profileMusicState();
	if (profile >= 0) {
		const auto &rect = layout.saveProfile;
		hoverDisc(rect, Part::SaveProfile);
		auto star = QPainterPath();
		const auto center = rect.center();
		const auto outer = rect.width() * 0.34;
		const auto inner = outer * 0.46;
		for (auto i = 0; i != 10; ++i) {
			const auto angle = -1.5707963267948966 + i * 0.6283185307179586;
			const auto r = (i % 2) ? inner : outer;
			const auto point = center + QPointF(std::cos(angle) * r, std::sin(angle) * r);
			if (i) {
				star.lineTo(point);
			} else {
				star.moveTo(point);
			}
		}
		star.closeSubpath();
		if (profile > 0) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 200, 70));
		} else {
			p.setPen(QPen(iconFg(), stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			p.setBrush(Qt::NoBrush);
		}
		p.drawPath(star);
	}
	if (!layout.lyricsButton.isNull()) {
		const auto &rect = layout.lyricsButton;
		hoverDisc(rect, Part::LyricsButton);
		const auto c = rect.center();
		const auto w = rect.width();
		const auto body = QRectF(c.x() - w * 0.28, c.y() - w * 0.25, w * 0.56, w * 0.4);
		const auto radius = w * 0.12;
		auto bubble = QPainterPath();
		bubble.moveTo(body.left() + radius, body.top());
		bubble.lineTo(body.right() - radius, body.top());
		bubble.quadTo(body.topRight(), QPointF(body.right(), body.top() + radius));
		bubble.lineTo(body.right(), body.bottom() - radius);
		bubble.quadTo(body.bottomRight(), QPointF(body.right() - radius, body.bottom()));
		bubble.lineTo(c.x() - w * 0.04, body.bottom());
		bubble.lineTo(c.x() - w * 0.17, body.bottom() + w * 0.13);
		bubble.lineTo(c.x() - w * 0.14, body.bottom());
		bubble.lineTo(body.left() + radius, body.bottom());
		bubble.quadTo(body.bottomLeft(), QPointF(body.left(), body.bottom() - radius));
		bubble.lineTo(body.left(), body.top() + radius);
		bubble.quadTo(body.topLeft(), QPointF(body.left() + radius, body.top()));
		bubble.closeSubpath();
		p.setPen(QPen(iconFg(), stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.setBrush(Qt::NoBrush);
		p.drawPath(bubble);
		p.setPen(Qt::NoPen);
		p.setBrush(iconFg());
		for (const auto dx : { -0.075, 0.075 }) {
			const auto dot = QPointF(body.center().x() + w * dx, body.center().y() - w * 0.02);
			p.drawEllipse(dot, w * 0.045, w * 0.045);
			auto tail = QPainterPath();
			tail.moveTo(dot + QPointF(w * 0.045, 0.));
			tail.quadTo(dot + QPointF(w * 0.05, w * 0.09), dot + QPointF(-w * 0.03, w * 0.12));
			tail.lineTo(dot + QPointF(-w * 0.01, w * 0.03));
			tail.closeSubpath();
			p.drawPath(tail);
		}
	}

	p.setOpacity(base);
}

void MusicIsland::paintModes(
		QPainter &p,
		const Layout &layout,
		float64 opacity) const {
	if (opacity <= 0.) {
		return;
	}
	const auto base = p.opacity();
	p.setOpacity(base * opacity);

	const auto art = artMode();
	const auto &settings = Core::App().settings();
	const auto activeColor = art
		? QColor(255, 255, 255)
		: st::windowBgActive->c;
	const auto hoverBackground = [&](Part part) {
		const auto over = (_hoveredPart == part);
		const auto pressed = (_pressedPart == part);
		auto background = art ? QColor(255, 255, 255) : st::windowBoldFg->c;
		background.setAlpha(pressed ? 40 : over ? 26 : 0);
		return background;
	};
	const auto paintMode = [&](
			const QRectF &rect,
			const style::icon &icon,
			Part part,
			bool active) {
		const auto background = hoverBackground(part);
		if (background.alpha() > 0) {
			p.setPen(Qt::NoPen);
			p.setBrush(background);
			p.drawEllipse(rect);
		}
		auto color = active ? activeColor : iconFg();
		if (!active) {
			color.setAlpha((_hoveredPart == part) ? 190 : 110);
		}
		icon.paintInCenter(p, rect.toRect(), color);
		if (active) {
			const auto dot = 3.;
			p.setPen(Qt::NoPen);
			p.setBrush(color);
			p.drawEllipse(QRectF(
				rect.center().x() - dot / 2.,
				rect.bottom() - dot - 1.,
				dot,
				dot));
		}
	};

	const auto repeat = settings.playerRepeatMode();
	paintMode(
		layout.repeat,
		(repeat == Media::RepeatMode::One)
			? st::musicIslandIconRepeatOne
			: st::musicIslandIconRepeat,
		Part::Repeat,
		repeat != Media::RepeatMode::None);

	const auto order = settings.playerOrderMode();
	paintMode(
		layout.order,
		(order == Media::OrderMode::Shuffle)
			? st::musicIslandIconShuffle
			: st::musicIslandIconOrder,
		Part::Order,
		order != Media::OrderMode::Default);

	if (!layout.speed.isEmpty()) {
		const auto speed = currentSpeed();
		const auto changed = !Media::EqualSpeeds(speed, 1.);
		const auto rect = layout.speed;
		const auto radius = rect.height() / 2.;
		auto fill = hoverBackground(Part::Speed);
		if (changed) {
			auto tint = activeColor;
			tint.setAlpha((art ? 56 : 40) + fill.alpha() / 2);
			fill = tint;
		}
		auto border = changed ? activeColor : iconFg();
		border.setAlpha(changed ? 150 : 70);
		p.setPen(QPen(border, float64(st::lineWidth)));
		if (fill.alpha() > 0) {
			p.setBrush(fill);
		} else {
			p.setBrush(Qt::NoBrush);
		}
		p.drawRoundedRect(
			rect.marginsRemoved(QMarginsF(0.5, 0.5, 0.5, 0.5)),
			radius,
			radius);
		auto color = changed ? activeColor : iconFg();
		if (!changed) {
			color.setAlpha((_hoveredPart == Part::Speed) ? 220 : 170);
		}
		p.setPen(color);
		p.setFont(st::musicIslandSpeedFont);
		p.drawText(
			rect,
			Qt::AlignCenter,
			QString::number(speed, 'g', 3) + QChar('x'));
	}

	p.setOpacity(base);
}

bool MusicIsland::hasSpeedControl() const {
	return _songId.changeablePlaybackSpeed()
		&& Media::Audio::SupportsSpeedControl();
}

float64 MusicIsland::currentSpeed() const {
	return Core::App().settings().audioPlaybackSpeed();
}

void MusicIsland::applySpeed(float64 speed) {
	Core::App().settings().setAudioPlaybackSpeed(speed);
	Core::App().saveSettingsDelayed();
	Media::Player::instance()->updatePlaybackSpeed();
	update();
}

void MusicIsland::toggleRepeat() {
	auto &settings = Core::App().settings();
	settings.setPlayerRepeatMode([&] {
		switch (settings.playerRepeatMode()) {
		case Media::RepeatMode::None: return Media::RepeatMode::One;
		case Media::RepeatMode::One: return Media::RepeatMode::All;
		case Media::RepeatMode::All: return Media::RepeatMode::None;
		}
		return Media::RepeatMode::None;
	}());
	Core::App().saveSettingsDelayed();
	update();
}

void MusicIsland::watchMenu() {
	_menu->setDestroyedCallback(crl::guard(this, [=] {
		crl::on_main(this, [=] {
			updateExpanded();
			update();
		});
	}));
}

void MusicIsland::contextMenuEvent(QContextMenuEvent *e) {
	if (!_shown || _drag || partAt(e->pos()) == Part::None) {
		return;
	}
	const auto id = Lang::GetInstance().id();
	const auto baseId = Lang::GetInstance().baseId();
	const auto ru = id.startsWith(u"ru"_q) || baseId.startsWith(u"ru"_q);
	const auto onTop = isWindow();
	const auto locked = WhiteSettings::getInstance().musicIslandLocked();
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	_menu->addAction(
		(locked
			? (ru ? QString::fromUtf8("Открепить") : QString("Unlock"))
			: (ru
				? QString::fromUtf8("Закрепить на месте")
				: QString("Lock in place"))),
		[=] { WhiteSettings::getInstance().setMusicIslandLocked(!locked); },
		&st::menuIconLock);
	if (_controller->isPrimary()) {
		_menu->addAction(
			(onTop
				? (ru
					? QString::fromUtf8("Вернуть в Telegram")
					: QString("Return to Telegram"))
				: (ru
					? QString::fromUtf8("Поверх всех окон")
					: QString("On top of all windows"))),
			[=] {
				// WHY: the switch replaces the native window that owns this menu.
				crl::on_main(this, [=] {
					Whitegram::Music::UpdateStyle([&](auto &style) {
						style.islandOnTop = !onTop;
					});
				});
			},
			onTop ? &st::menuIconUnpin : &st::menuIconPin);
	}
	const auto add = Ui::Menu::CreateAddActionCallback(_menu.get());
	add({
		.text = (ru
			? QString::fromUtf8("Анимация раскрытия")
			: QString("Opening animation")),
		.handler = nullptr,
		.icon = &st::menuIconExpand,
		.fillSubmenu = [&](not_null<Ui::PopupMenu*> menu) {
			auto index = 0;
			for (const auto &name : Whitegram::Music::IslandOpeningNames(ru)) {
				menu->addAction(name, [=] {
					Whitegram::Music::UpdateStyle([&](auto &style) {
						style.islandOpening = index;
					});
				}, (index == _openingStyle) ? &st::mediaPlayerMenuCheck : nullptr);
				++index;
			}
		},
	});
	watchMenu();
	_menu->popup(e->globalPos());
	updateExpanded();
	update();
}

void MusicIsland::showMenuBelow(const QRectF &anchor) {
	watchMenu();
	_menu->setForcedOrigin(Ui::PanelAnimation::Origin::TopRight);
	const auto scale = IslandScale();
	_menu->popup(mapToGlobal(QPoint(
		int(base::SafeRound(anchor.right() * scale)),
		int(base::SafeRound(anchor.bottom() * scale)) + st::musicIslandModeSkip)));
	updateExpanded();
	update();
}

void MusicIsland::showOrderMenu() {
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	const auto current = Core::App().settings().playerOrderMode();
	const auto menu = _menu->menu();
	const auto add = [&](Media::OrderMode mode) {
		const auto active = (current == mode);
		const auto reverse = (mode == Media::OrderMode::Reverse);
		const auto label = reverse
			? tr::lng_audio_player_reverse(tr::now)
			: tr::lng_audio_player_shuffle(tr::now);
		const auto icon = reverse
			? (active
				? &st::mediaPlayerOrderIconReverseActive
				: &st::mediaPlayerOrderIconReverse)
			: (active
				? &st::mediaPlayerOrderIconShuffleActive
				: &st::mediaPlayerOrderIconShuffle);
		const auto callback = [=] {
			Core::App().settings().setPlayerOrderMode(active
				? Media::OrderMode::Default
				: mode);
			Core::App().saveSettingsDelayed();
		};
		_menu->addAction(base::make_unique_q<Ui::Menu::Action>(
			menu.get(),
			active ? st::mediaPlayerOrderMenuActive : st::mediaPlayerOrderMenu,
			Ui::Menu::CreateAction(menu.get(), label, callback),
			icon,
			icon));
	};
	add(Media::OrderMode::Reverse);
	add(Media::OrderMode::Shuffle);
	showMenuBelow(computeLayout(opening()).order);
}

void MusicIsland::showSpeedMenu() {
	if (!hasSpeedControl()) {
		return;
	}
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	Media::Player::FillSpeedMenu(
		_menu->menu(),
		st::mediaPlayerSpeedMenu,
		rpl::single(
			currentSpeed()
		) | rpl::then(
			Core::App().settings().audioPlaybackSpeedChanges(
			) | rpl::map([] {
				return Core::App().settings().audioPlaybackSpeed();
			})
		),
		crl::guard(this, [=](float64 speed) { applySpeed(speed); }));
	showMenuBelow(computeLayout(opening()).speed);
}

void MusicIsland::paintVolume(
		QPainter &p,
		const Layout &layout,
		float64 opacity) const {
	const auto base = p.opacity();
	p.setOpacity(base * opacity);

	const auto art = artMode();
	const auto progress = _volumeDragging
		? _volumeDragProgress
		: songVolume();
	auto inactive = art ? QColor(255, 255, 255, 56) : st::windowBgOver->c;
	auto active = art ? QColor(255, 255, 255, 235) : st::windowBgActive->c;
	FillProgress(p, layout.volume, progress, inactive, active);

	if (_hoveredPart == Part::Volume
		|| _hoveredPart == Part::VolumeToggle
		|| _volumeDragging) {
		const auto knob = float64(st::musicIslandVolumeKnob);
		const auto x = layout.volume.left() + layout.volume.width() * progress;
		const auto y = layout.volume.center().y();
		p.setPen(Qt::NoPen);
		p.setBrush(art ? QColor(255, 255, 255) : st::windowBgActive->c);
		p.drawEllipse(QRectF(x - knob / 2., y - knob / 2., knob, knob));
	}

	const auto over = (_hoveredPart == Part::VolumeToggle)
		|| (_pressedPart == Part::VolumeToggle);
	if (over) {
		auto background = art ? QColor(255, 255, 255) : st::windowBoldFg->c;
		background.setAlpha(26);
		p.setPen(Qt::NoPen);
		p.setBrush(background);
		p.drawEllipse(layout.volumeToggle);
	}
	volumeIcon().paintInCenter(
		p,
		layout.volumeToggle.toRect(),
		iconFg());

	p.setOpacity(base);
}

void MusicIsland::paintSeek(
		QPainter &p,
		const Layout &layout,
		float64 opacity) const {
	const auto base = p.opacity();
	p.setOpacity(base * opacity);

	const auto art = artMode();
	const auto progress = displayedProgress();
	auto inactive = art ? QColor(255, 255, 255, 56) : st::windowBgOver->c;
	auto active = art ? QColor(255, 255, 255, 235) : st::windowBgActive->c;
	FillProgress(p, layout.seek, progress, inactive, active);

	if (_hoveredPart == Part::Seek || _seeking) {
		const auto knob = float64(st::musicIslandSeekKnob);
		const auto x = layout.seek.left() + layout.seek.width() * progress;
		const auto y = layout.seek.center().y();
		p.setPen(Qt::NoPen);
		p.setBrush(art ? QColor(255, 255, 255) : st::windowBgActive->c);
		p.drawEllipse(QRectF(x - knob / 2., y - knob / 2., knob, knob));
	}

	p.setOpacity(base);
}

void MusicIsland::paintTimes(
		QPainter &p,
		const Layout &layout,
		float64 opacity) const {
	const auto base = p.opacity();
	p.setOpacity(base * opacity);

	const auto font = TimeStyle().font;
	const auto baseline = layout.timesTop + font->ascent;
	p.setFont(font);
	p.setPen(subFg());
	p.drawText(QPointF(layout.seek.left(), baseline), _playedText);
	p.drawText(
		QPointF(
			layout.seek.right() - font->width(_durationText),
			baseline),
		_durationText);

	p.setOpacity(base);
}

void MusicIsland::paintEqualizer(
		QPainter &p,
		const Layout &layout,
		float64 opacity) const {
	const auto base = p.opacity();
	p.setOpacity(base * opacity);

	const auto art = artMode();
	const auto width = float64(st::musicIslandEqualizerWidth);
	const auto skip = float64(st::musicIslandEqualizerSkip);
	const auto full = layout.equalizer.height();
	const auto now = float64(crl::now());
	const auto playing = _playFade.value(_playing ? 1. : 0.);

	p.setPen(Qt::NoPen);
	p.setBrush(art ? QColor(255, 255, 255, 224) : st::windowBgActive->c);
	for (auto i = 0; i != st::musicIslandEqualizerCount; ++i) {
		auto ratio = 0.3;
		if (playing > 0.) {
			const auto speed = 0.0024 + 0.0008 * i;
			const auto phase = 1.7 * i;
			const auto wave = 0.28 + 0.72 * std::abs(std::sin(now * speed + phase));
			ratio += (wave - ratio) * playing;
		}
		const auto height = full * ratio;
		const auto rect = QRectF(
			layout.equalizer.left() + i * (width + skip),
			layout.equalizer.bottom() - height,
			width,
			height);
		p.drawRoundedRect(rect, width / 2., width / 2.);
	}

	p.setOpacity(base);
}

void MusicIsland::paintCollapsedProgress(
		QPainter &p,
		const Layout &layout,
		float64 opacity) const {
	const auto base = p.opacity();
	p.setOpacity(base * opacity);

	const auto art = artMode();
	auto inactive = art ? QColor(255, 255, 255, 48) : st::windowBgOver->c;
	auto active = art ? QColor(255, 255, 255, 216) : st::windowBgActive->c;
	FillProgress(
		p,
		layout.collapsedProgress,
		displayedProgress(),
		inactive,
		active);

	p.setOpacity(base);
}

void MusicIsland::mousePressEvent(QMouseEvent *e) {
	if (!_shown || e->button() != Qt::LeftButton) {
		return;
	}
	_pressedPart = partAt(e->pos());
	if (_pressedPart == Part::None) {
		return;
	}
	_down = true;
	_downGlobalPoint = e->globalPos();
	const auto island = islandRect(opening(), lyricsBoxProgress());
	const auto point = e->pos() + pos() - _placedIn.topLeft() - island.topLeft();
	_grab = QPointF(point.x() / island.width(), point.y() / island.height());
	if (_pressedPart == Part::Seek) {
		_seeking = true;
		_keepExpandedAfterSeek = true;
		_seekProgress = seekProgressFor(e->pos());
		_playedText = Ui::FormatDurationText(
			int64(base::SafeRound(_seekProgress * _durationSeconds)));
		Media::Player::instance()->startSeeking(AudioMsgId::Type::Song);
		grabMouse();
		updateExpanded();
	} else if (_pressedPart == Part::Volume) {
		_volumeDragging = true;
		_volumeDragProgress = volumeProgressFor(e->pos());
		applySongVolume(_volumeDragProgress);
		grabMouse();
	}
	update();
}

void MusicIsland::mouseMoveEvent(QMouseEvent *e) {
	if (_volumeDragging) {
		_volumeDragProgress = volumeProgressFor(e->pos());
		applySongVolume(_volumeDragProgress);
		return;
	} else if (_seeking) {
		_seekProgress = seekProgressFor(e->pos());
		_playedText = Ui::FormatDurationText(
			int64(base::SafeRound(_seekProgress * _durationSeconds)));
		update();
		return;
	}

	if (!_drag
		&& _down
		&& ((_pressedPart == Part::Body) || (_pressedPart == Part::Cover))
		&& ((e->globalPos() - _downGlobalPoint).manhattanLength()
			> QApplication::startDragDistance())) {
		if (WhiteSettings::getInstance().musicIslandLocked()) {
			hintLockedPosition();
			updateHovered(e->pos());
			return;
		}
		// Grab the pointer for the whole drag: without it the island loses
		// the mouse as soon as the cursor outruns it (the widget itself
		// moves), the drag then dead-ends until a fresh click.
		grabMouse();
		_mouseGrabbed = true;
		_drag = true;
	}

	if (_drag) {
		dragTo(e->globalPos());
		return;
	}

	updateHovered(e->pos());
}

void MusicIsland::updateHovered(QPoint point) {
	const auto part = partAt(point);
	if (_hoveredPart != part) {
		_hoveredPart = part;
		updateCursor();
		update();
	}
	const auto hovered = (part != Part::None) || _keepExpandedAfterSeek;
	if (_hovered != hovered) {
		_hovered = hovered;
		updateExpanded();
	}
}

void MusicIsland::mouseReleaseEvent(QMouseEvent *e) {
	const auto part = _pressedPart;
	const auto was = _down;
	_down = false;
	_pressedPart = Part::None;

	if (_volumeDragging) {
		_volumeDragging = false;
		releaseMouse();
		applySongVolume(_volumeDragProgress);
		updateExpanded();
		updateHovered(e->pos());
		update();
		return;
	} else if (_seeking) {
		Media::Player::instance()->finishSeeking(
			AudioMsgId::Type::Song,
			_seekProgress);
		const auto releasePoint = mapFromGlobal(e->globalPos());
		_seeking = false;
		_hovered = true;
		_hoveredPart = partAt(releasePoint);
		updateCursor();
		updateExpanded();
		update();
		releaseMouse();
		updateHovered(releasePoint);
		return;
	} else if (_drag) {
		if (_mouseGrabbed) {
			_mouseGrabbed = false;
			releaseMouse();
		}
		const auto cursor = e->globalPos();
		if (isWindow()) {
			dropOverWindows(cursor);
		} else if (_home
			&& _controller->isPrimary()
			&& !_home->window()->frameGeometry().marginsAdded(
				QMargins(1, 1, 1, 1) * style::ConvertScale(kTakeOutDistance)
			).contains(cursor)) {
			// WHY: the switch replaces the native window that is handling this event.
			crl::on_main(this, [=] {
				dropOverWindows(cursor);
			});
		} else {
			saveAnchor(_anchor, _placedIn.size());
		}
		// WHY: the two coordinates are saved one by one, the island must not follow the first alone.
		_drag = false;
		updatePosition();
		updateHovered(mapFromGlobal(QCursor::pos()));
		return;
	}
	if (was && (part != Part::None) && (partAt(e->pos()) == part)) {
		activate(part, e->pos());
	}
	update();
}

void MusicIsland::dropOverWindows(QPoint cursor) {
	const auto screen = ScreenAt(cursor);
	if (!screen) {
		return;
	}
	const auto place = screen->availableGeometry();
	// WHY: the switch collapses the island, so its place is saved at the dropped size.
	saveAnchor(draggedAnchor(cursor - place.topLeft(), place.size()), place.size());
	Whitegram::Music::UpdateStyle([&](auto &style) {
		style.islandOnTop = true;
		style.islandScreen = screen->name();
	});
}

void MusicIsland::wheelEvent(QWheelEvent *e) {
	const auto part = partAt(e->position().toPoint());
	if (!_shown || (part != Part::Volume && part != Part::VolumeToggle)) {
		e->ignore();
		return;
	}
	if (!_volumeDragging) {
		applySongVolume(Whitegram::Music::VolumeAfterWheel(
			songVolume(),
			e->angleDelta().y()));
		Core::App().saveSettingsDelayed();
	}
	e->accept();
}

void MusicIsland::enterEventHook(QEnterEvent *e) {
	_keepExpandedAfterSeek = false;
	if (partAt(e->pos()) != Part::None) {
		updateHovered(e->pos());
	} else {
		// WHY: the shadow is no part, the poll's wider zone decides there.
		pollHover();
	}
	return RpWidget::enterEventHook(e);
}

void MusicIsland::leaveEventHook(QEvent *e) {
	if (_seeking || _volumeDragging || _drag) {
		return RpWidget::leaveEventHook(e);
	}
	const auto global = QCursor::pos();
	const auto local = mapFromGlobal(global);
	if (rect().contains(local)) {
		return RpWidget::leaveEventHook(e);
	}
	if (_hoveredPart != Part::None) {
		_hoveredPart = Part::None;
		updateCursor();
		update();
	}
	if (_keepExpandedAfterSeek) {
		_keepExpandedAfterSeek = false;
	}
	if (_hovered) {
		_hovered = false;
		updateExpanded();
	}
	return RpWidget::leaveEventHook(e);
}

void MusicIsland::requestLyrics() {
	const auto generation = ++_lyricsGeneration;
	const auto &s = WhiteSettings::getInstance();
	if (hasLyrics()) {
		_lyricsBefore = std::move(_lyrics);
		_lyricsBeforeActive = _lyricsActive;
		_lyricsBeforeProgress = _lyricsProgress;
		_lyricsBeforePosition = _lyricsPositionMs;
		_lyricsLeave.start([=] { update(); }, 1., 0., kLineDuration);
	}
	if (!s.musicLyricsEnabled() || _titleRaw.isEmpty()) {
		_lyrics = White::Ui::Lyrics::Data();
		_lyricsActive = -1;
		_lyricsLoading = false;
		pushLyricsToWindow();
		updatePosition();
		return;
	}
	_lyrics = White::Ui::Lyrics::Data();
	_lyricsLoading = true;
	_lyricsActive = -1;
	const auto performer = _performerRaw;
	const auto title = _titleRaw;
	const auto duration = int(_durationSeconds);
	const auto document = _songId.audio();
	const auto audioPath = document ? document->location(true).name() : QString();
	const auto weak = base::make_weak(this);
	crl::async([=] {
		auto data = White::Ui::Lyrics::LoadSidecar(audioPath);
		if (!data.hasData) data = White::Ui::Lyrics::FetchCachedSync(performer, title, duration);
		data.artist = performer;
		data.title = title;
		crl::on_main([=, data = std::move(data)]() mutable {
			if (const auto strong = weak.get()) {
				strong->applyLyrics(std::move(data), generation);
			}
		});
	});
	pushLyricsToWindow();
	updatePosition();
}

void MusicIsland::applyLyrics(White::Ui::Lyrics::Data data, int generation) {
	if (generation != _lyricsGeneration) {
		return;
	}
	_lyricsLoading = false;
	_lyrics = std::move(data);
	_lyricsAligned = false;
	_lyricsActive = -1;
	_lyricsProgress = -1.;
	updateLyricsPosition();
	_lyricsDirection = 0;
	_lyricsFade.start(
		[=] { update(); },
		0.,
		1.,
		kLineDuration,
		anim::easeOutCubic);
	updatePosition();
	if (_lyrics.hasData
		&& WhiteSettings::getInstance().musicLyricsKaraokeButton()) {
		ensureLyricsWindow();
	}
	pushLyricsToWindow();
	maybeStartAnalysis();
	alignLyrics();
	update();
}

void MusicIsland::alignLyrics() {
	if (_lyricsAligned || !_lyrics.hasData || !_analysis || !_analysis->ok) {
		return;
	}
	_lyricsAligned = true;
	const auto analysis = _analysis;
	const auto document = _songId.audio();
	const auto audioPath = document ? document->location(true).name() : QString();
	const auto audioBytes = _mediaView ? _mediaView->bytes() : QByteArray();
	const auto generation = _lyricsGeneration;
	const auto weak = base::make_weak(this);
	crl::async([=, data = _lyrics]() mutable {
		auto report = White::Ui::Lyrics::AlignReport();
		if (data.synced) {
			report = White::Ui::Lyrics::AlignOffset(data, *analysis);
		} else if (White::Ui::Lyrics::AlignWithModel(data, audioPath, audioBytes)) {
			report.changed = true;
		} else {
			report = White::Ui::Lyrics::Align(data, *analysis);
		}
		crl::on_main([=, data = std::move(data)]() mutable {
			const auto strong = weak.get();
			if (!strong || generation != strong->_lyricsGeneration || !report.changed) {
				return;
			}
			LOG(("Karaoke sync: %1, %2 lines").arg(
				(report.scale > 0.)
					? u"stretched catalogue timing"_q
					: report.offsetMs
					? (u"voice-matched shift "_q + QString::number(report.offsetMs) + u" ms"_q)
					: report.autoSynced
					? u"approximate spectral timing"_q
					: data.synced
					? u"local model alignment"_q
					: u"words only"_q,
				QString::number(data.lines.size())));
			strong->_lyrics = std::move(data);
			strong->updateLyricsPosition();
			strong->pushLyricsToWindow();
			strong->update();
		});
	});
}

int64 MusicIsland::playbackPositionMs() const {
	const auto state = Media::Player::instance()->getState(AudioMsgId::Type::Song);
	if (state.id == _songId && state.frequency > 0) {
		const auto reported = state.position * 1000 / state.frequency;
		if (state.id.externalPlayId()) {
			if (const auto mixer = Media::Player::mixer()) {
				const auto sample = mixer->getExternalSyncTimePoint(state.id);
				if (sample.valid()) {
					return White::Ui::Lyrics::PlaybackPosition(reported, sample.trackTime,
						sample.worldTime, crl::now(), currentSpeed(),
						!Media::Player::IsStoppedOrStopping(state.state)
							&& !Media::Player::IsPausedOrPausing(state.state)
							&& !state.waitingForData);
				}
			}
		}
		return std::max<int64>(0, reported);
	}
	return _positionBaseMs;
}

float64 MusicIsland::lyricsPulse(int64 position) const {
	if (!_analysis
		|| !_analysis->ok
		|| !WhiteSettings::getInstance().musicLyricsBassPulse()) {
		return 0.;
	}
	return _analysis->pulseAt(position) * (_analysis->inChorus(position) ? 1. : 0.5);
}

void MusicIsland::updateLyricsPosition() {
	if (!hasLyrics()) {
		_lyricsActive = -1;
		_lyricsProgress = -1.;
		refreshCaption();
		return;
	}
	_lyricsPositionMs = playbackPositionMs() + (_lyricsWindow ? _lyricsWindow->lyricsOffset() : 0);
	auto active = -1;
	if (_lyrics.synced) {
		active = White::Ui::Lyrics::ActiveLineIndex(_lyrics, _lyricsPositionMs);
	} else {
		const auto n = int(_lyrics.lines.size());
		active = std::clamp(int(std::clamp(displayedProgress(), 0., 1.) * n), 0, n - 1);
	}
	if (active != _lyricsActive) {
		// The first line waits in the middle, so only its light changes.
		const auto from = std::max(_lyricsActive, 0);
		const auto to = std::max(active, 0);
		_lyricsActive = active;
		if (from != to) {
			_lyricsDirection = (to < from) ? -1 : 1;
			_lyricsFade.start(
				[=] { update(); },
				0.,
				1.,
				kLineDuration,
				anim::easeOutCubic);
		}
		changeTone();
	}
	_lyricsProgress = (_lyrics.synced && active >= 0)
		? White::Ui::Lyrics::LineProgress(_lyrics, active, _lyricsPositionMs)
		: -1.;
	refreshCaption();
}

void MusicIsland::refreshCaption(bool across) {
	const auto &s = WhiteSettings::getInstance();
	const auto line = (s.musicLyricsEnabled() && s.musicLyricsFloatingLine())
		? floatingLineText()
		: QString();
	const auto lyric = !line.isEmpty();
	const auto &raw = lyric ? line : _performerRaw;
	if (_caption.lyric == lyric && _caption.raw == raw) {
		return;
	}
	_captionBefore = std::exchange(_caption, Caption{ raw, {}, lyric });
	_caption.text.setText(PerformerStyle(), raw, Ui::NameTextOptions());
	_captionAcross = across;
	_captionFade.start(
		[=] { update(); },
		0.,
		1.,
		kLineDuration,
		anim::easeOutCubic);
}

void MusicIsland::pushPlaybackToWindow() {
	if (!_lyricsWindow) {
		return;
	}
	_lyricsWindow->setPlayback(
		playbackPositionMs(),
		_durationSeconds * 1000,
		_playing,
		currentSpeed());
}

void MusicIsland::pushLyricsToWindow() {
	if (!_lyricsWindow) {
		return;
	}
	_lyricsWindow->setTrack(_performerRaw, _titleRaw);
	_lyricsWindow->setCover(_cover.art, _cover.blurred, _cover.accent);
	_lyricsWindow->setLyrics(_lyrics, _lyricsLoading);
	_lyricsWindow->setAnalysis(_analysis);
	pushPlaybackToWindow();
}

void MusicIsland::resetAnalysis() {
	++_analysisGeneration;
	_analysis = nullptr;
	_analysisStarted = false;
	_analysisWaiting = false;
	_analysisLifetime.destroy();
	if (_lyricsWindow) {
		_lyricsWindow->setAnalysis(nullptr);
	}
}

void MusicIsland::maybeStartAnalysis() {
	const auto &s = WhiteSettings::getInstance();
	const auto wanted = s.musicLyricsEnabled();
	const auto document = _songId.audio();
	if (_analysisStarted || !wanted || _lyricsLoading || !document || !_mediaView) {
		return;
	}
	if (!_mediaView->loaded()) {
		if (!_analysisWaiting) {
			_analysisWaiting = true;
			document->save(Data::FileOrigin(_contextId), QString());
			document->session().downloaderTaskFinished(
			) | rpl::filter([=] {
				return _mediaView && _mediaView->loaded();
			}) | rpl::take(1) | rpl::on_next([=] {
				_analysisWaiting = false;
				maybeStartAnalysis();
			}, _analysisLifetime);
		}
		return;
	}
	_analysisStarted = true;
	const auto location = document->location(true);
	const auto bytes = _mediaView->bytes();
	auto repeats = std::vector<White::Ui::Analysis::Section>();
	if (s.musicLyricsChorus()) {
		for (const auto &[start, end] : White::Ui::Lyrics::RepeatedBlocks(_lyrics)) {
			repeats.push_back({ start, end });
		}
	}
	const auto generation = _analysisGeneration;
	const auto weak = base::make_weak(this);
	crl::async([=] {
		auto result = std::make_shared<White::Ui::Analysis::Result>(
			White::Ui::Analysis::Analyze(location, bytes, repeats));
		if (!WhiteSettings::getInstance().musicLyricsChorus()) {
			result->chorus.clear();
		}
		crl::on_main([=, result = std::move(result)]() mutable {
			const auto strong = weak.get();
			if (!strong || strong->_analysisGeneration != generation) {
				return;
			}
			strong->_analysis = std::move(result);
			if (strong->_lyricsWindow) {
				strong->_lyricsWindow->setAnalysis(strong->_analysis);
			}
			strong->alignLyrics();
			strong->update();
		});
	});
}

void MusicIsland::seekToMs(int64 ms) {
	const auto frequency = _trackState.frequency
		? _trackState.frequency
		: Media::Player::kDefaultFrequency;
	const auto lengthMs = (_trackState.length > 0)
		? (_trackState.length * 1000 / frequency)
		: (_durationSeconds * 1000);
	if (lengthMs <= 0) {
		return;
	}
	const auto type = AudioMsgId::Type::Song;
	Media::Player::instance()->startSeeking(type);
	Media::Player::instance()->finishSeeking(
		type,
		std::clamp(float64(ms) / lengthMs, 0., 1.));
	_positionBaseMs = ms;
	updateLyricsPosition();
	pushPlaybackToWindow();
}

QString MusicIsland::floatingLineText() const {
	if (!hasLyrics()) {
		return QString();
	}
	if (_lyricsActive >= 0 && _lyricsActive < int(_lyrics.lines.size())) {
		return _lyrics.lines[_lyricsActive].text;
	}
	if (_lyrics.synced
		&& !_lyrics.lines.empty()
		&& _lyricsPositionMs < _lyrics.lines.front().ms) {
		return _lyrics.lines.front().text;
	}
	return QString();
}

void MusicIsland::openLyricsWindow() {
	ensureLyricsWindow();
	if (!_lyricsWindow) {
		return;
	}
	pushLyricsToWindow();
	if (isWindow()) {
		// A maximized Telegram shows the karaoke inside of itself.
		const auto main = _controller->widget();
		if (main->isMaximized() || main->isFullScreen()) {
			_controller->window().activate();
		}
	}
	_lyricsWindow->toggle(true);
	checkVisibility();
}

void MusicIsland::ensureLyricsWindow() {
	if (!_lyricsWindow) {
		const auto body = _controller->widget()->bodyWidget();
		if (!body) {
			return;
		}
		_lyricsWindow = Ui::CreateChild<LyricsWindow>(body);
		_lyricsWindow->shownValue() | rpl::on_next([=](bool) {
			checkVisibility();
		}, lifetime());
		const auto weak = base::make_weak(this);
		_lyricsWindow->setPositionCallback([weak] {
			const auto strong = weak.get();
			return strong ? strong->playbackPositionMs() : int64(0);
		});
		_lyricsWindow->setSeekCallback([=](std::int64_t ms) {
			if (const auto strong = weak.get()) {
				strong->seekToMs(ms);
			}
		});
		_lyricsWindow->setSaveCallbacks([=] {
			const auto strong = weak.get();
			return strong ? strong->profileMusicState() : -1;
		}, [=] {
			if (const auto strong = weak.get()) {
				strong->toggleProfileMusic();
			}
		});
	}
}

void MusicIsland::paintFloatingLine(QPainter &p, const Layout &layout) const {
	Q_UNUSED(p);
	Q_UNUSED(layout);
}

void MusicIsland::paintLyrics(
		QPainter &p,
		const Layout &layout,
		float64 opacity) const {
	const auto box = layout.lyricsBox;
	if (box.isEmpty()) {
		return;
	}
	const auto base = p.opacity();
	const auto shown = base * opacity * lyricsBoxProgress();
	p.setOpacity(shown);
	const auto &s = WhiteSettings::getInstance();
	const auto keywordOn = s.musicLyricsKeyword();
	const auto glass = Whitegram::Music::Style().islandGlass && !isWindow();
	const auto playback = playbackPositionMs();
	const auto position = playback + (_lyricsWindow ? _lyricsWindow->lyricsOffset() : 0);
	const auto beat = lyricsPulse(playback);
	const auto theme = tone();
	const auto themed = [&](float64 alpha) {
		return QColor(theme.red(), theme.green(), theme.blue(), int(alpha));
	};

	const auto radius = std::min(
		float64(st::musicIslandLyricsRadius),
		box.height() / 2.);
	auto path = QPainterPath();
	path.addRoundedRect(box, radius, radius);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(8, 8, 12, glass ? 104 : 150));
	p.drawPath(path);
	auto glow = QRadialGradient(
		QPointF(box.center().x(), box.bottom() + box.height() * 0.3),
		box.width() * 0.7);
	glow.setColorAt(0., themed(56. + 84. * std::clamp(beat, 0., 1.)));
	glow.setColorAt(1., themed(0.));
	p.setBrush(glow);
	p.drawPath(path);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(
		QColor(255, 255, 255, glass ? 52 : 28),
		float64(st::lineWidth)));
	p.drawPath(path);

	const auto leave = _lyricsLeave.value(0.);
	if (!hasLyrics() && leave <= 0.) {
		p.setOpacity(base);
		return;
	}

	auto font = st::normalFont->f;
	font.setPixelSize(int(15 * s.musicLyricsFontScale() / 100.));
	font.setWeight(QFont::Bold);
	const auto metrics = QFontMetricsF(font);
	const auto available = box.width() - 24.;
	const auto step = std::max(box.height() / 2. - 15., 0.);
	// A box still opening has room for the middle line only.
	const auto room = std::clamp(
		2. * box.height() / st::musicIslandLyricsHeight - 1.,
		0.,
		1.);

	// One line at its place on the roll: 0 is the middle, -1 and 1 the dim neighbours.
	const auto paintLine = [&](
			const White::Ui::Lyrics::Data &lyrics,
			int active,
			float64 lineProgress,
			int64 position,
			int index,
			float64 slot,
			float64 share) {
		const auto distance = std::abs(slot);
		const auto focus = std::clamp(1. - distance, 0., 1.);
		const auto &line = lyrics.lines[index];
		auto words = line.words;
		if (words.empty()) {
			const auto parts = line.text.split(QChar(u' '), Qt::SkipEmptyParts);
			for (auto i = 0; i != parts.size(); ++i) {
				auto word = White::Ui::Lyrics::Word();
				word.text = parts[i] + ((i + 1 < parts.size()) ? u" "_q : QString());
				words.push_back(std::move(word));
			}
		}
		auto total = 0.;
		for (const auto &word : words) {
			total += metrics.horizontalAdvance(word.text);
		}
		if (total <= 0.) {
			return;
		}
		const auto fit = std::clamp(available / total, 11. / 15., 1.);
		const auto scale = fit * (0.8 + 0.2 * focus);
		const auto visible = available / scale;
		// A line wider than the box slides along while it is sung.
		const auto sung = (index < active)
			? 1.
			: (index == active)
			? std::clamp(lineProgress, 0., 1.)
			: 0.;
		auto x = (total > visible)
			? (-visible / 2. - (total - visible) * sung)
			: (-total / 2.);

		p.save();
		p.setOpacity(shown
			* share
			* std::clamp(2. - distance, 0., 1.)
			* (focus + (1. - focus) * room));
		p.translate(box.center().x(), box.center().y() + slot * step);
		p.scale(scale, scale);
		p.setFont(font);
		for (const auto &word : words) {
			const auto text = word.text.trimmed();
			const auto width = metrics.horizontalAdvance(text);
			const auto keyword = word.keyword && keywordOn;
			const auto progress = (lyrics.synced && active >= 0)
				? White::Ui::Lyrics::WordProgress(word, position)
				: (index == active)
				? 1.
				: 0.;
			const auto baseline = QPointF(
				x,
				metrics.ascent() / 2. - 1. - 1.5 * progress * focus);
			const auto color = [&](float64 lit) {
				auto result = keyword
					? anim::color(QColor(255, 255, 255), theme, focus)
					: QColor(255, 255, 255);
				const auto dim = keyword ? 0.65 : 0.38;
				result.setAlphaF(std::clamp(
					0.5 + (dim + (1. - dim) * lit - 0.5) * focus,
					0.,
					1.));
				return result;
			};
			p.setPen(QColor(0, 0, 0, 90));
			p.drawText(baseline + QPointF(0., 1.), text);
			if (keyword && progress > 0. && beat > 0.) {
				const auto spread = QPointF(1. + 1.5 * beat, 0.);
				p.setPen(themed(110. * std::min(beat, 1.) * focus));
				p.drawText(baseline - spread, text);
				p.drawText(baseline + spread, text);
			}
			if (progress > 0. && progress < 1.) {
				auto gradient = QLinearGradient(
					QPointF(x, 0.),
					QPointF(x + width, 0.));
				gradient.setColorAt(0., color(1.));
				gradient.setColorAt(std::max(0., progress - 0.2), color(1.));
				gradient.setColorAt(std::min(1., progress + 0.2), color(0.));
				gradient.setColorAt(1., color(0.));
				p.setPen(QPen(QBrush(gradient), 1.));
			} else {
				p.setPen(color(progress));
			}
			p.drawText(baseline, text);
			x += metrics.horizontalAdvance(word.text);
		}
		p.restore();
	};
	const auto paintRoll = [&](
			const White::Ui::Lyrics::Data &lyrics,
			int active,
			float64 lineProgress,
			int64 position,
			float64 shift,
			float64 share) {
		const auto count = int(lyrics.lines.size());
		const auto center = std::clamp(active, 0, count - 1);
		const auto from = std::max(center - 2, 0);
		const auto till = std::min(center + 2, count - 1);
		for (auto i = from; i <= till; ++i) {
			const auto slot = (i - center) + shift;
			if (std::abs(slot) < 2.) {
				paintLine(lyrics, active, lineProgress, position, i, slot, share);
			}
		}
	};
	p.save();
	p.setClipRect(box.adjusted(8, 0, -8, 0), Qt::IntersectClip);
	if (leave > 0.) {
		paintRoll(
			_lyricsBefore,
			_lyricsBeforeActive,
			_lyricsBeforeProgress,
			_lyricsBeforePosition,
			0.,
			leave);
	}
	if (hasLyrics()) {
		const auto fade = _lyricsFade.value(1.);
		paintRoll(
			_lyrics,
			_lyricsActive,
			_lyricsProgress,
			position,
			(1. - fade) * _lyricsDirection,
			_lyricsDirection ? 1. : fade);
	}
	p.restore();
	p.setOpacity(base);
}

void MusicIsland::pollHover() {
	if (!_shown || _seeking || _volumeDragging || _drag || _menu
		|| KaraokeCovers(_lyricsWindow.data(), this)) {
		return;
	}
	// A periodic pointer check with hysteresis. Native enter events can be
	// missed when the island appears or grows underneath a stationary cursor,
	// which used to make "expand on hover" look broken (only a click would
	// expand it). The generous trail margin while hovered keeps the expanded
	// state from flapping at the edges.
	// WHY: layout rects are unscaled, the widget follows the size setting.
	const auto point = QPointF(mapFromGlobal(QCursor::pos())) / IslandScale();
	const auto collapsed = computeLayout(Opening(0.)).island.marginsAdded(
		QMarginsF(10., 8., 10., 8.));
	const auto island = computeLayout(opening()).island;
	auto current = island;
	if (_hovered) {
		current = current.marginsAdded(QMarginsF(28., 20., 28., 20.));
	}
	const auto hovered = _keepExpandedAfterSeek
		|| collapsed.contains(QPointF(point))
		|| current.contains(QPointF(point));
	if (_hovered == hovered) {
		return;
	}
	_hovered = hovered;
	if (!hovered
		&& _hoveredPart != Part::None
		&& !island.contains(QPointF(point))) {
		_hoveredPart = Part::None;
		updateCursor();
	}
	if (!hovered) {
		_keepExpandedAfterSeek = false;
	}
	updateExpanded();
	update();
}

} // namespace AyuUi
