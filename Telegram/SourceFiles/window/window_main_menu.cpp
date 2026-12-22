/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "window/window_main_menu.h"

#include "white/white_settings.h"

#include "apiwrap.h"

#include <algorithm>
#include "base/event_filter.h"
#include "base/qt_signal_producer.h"
#include "boxes/about_box.h"
#include "boxes/contacts_box.h"
#include "boxes/premium_preview_box.h"
#include "calls/group/calls_group_common.h"
#include "calls/calls_box_controller.h"
#include "calls/calls_instance.h"
#include "core/application.h"
#include "core/click_handler_types.h"
#include "core/update_channel.h"
#include "data/data_changes.h"
#include "data/data_document_media.h"
#include "data/data_folder.h"
#include "data/data_group_call.h"
#include "data/data_session.h"
#include "data/data_stories.h"
#include "data/data_user.h"
#include "info/profile/info_profile_badge.h"
#include "info/profile/info_profile_emoji_status_panel.h"
#include "info/profile/info_profile_icon.h"
#include "info/stories/info_stories_widget.h"
#include "info/info_memento.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_app_config.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "mtproto/mtproto_config.h"
#include "settings/sections/settings_advanced.h"
#include "settings/sections/settings_calls.h"
#include "settings/sections/settings_information.h"
#include "settings/settings_common.h"
#include "storage/localstorage.h"
#include "storage/storage_account.h"
#include "support/support_templates.h"
#include "tde2e/tde2e_api.h"
#include "tde2e/tde2e_integration.h"
#include "ui/boxes/confirm_box.h"
#include "ui/chat/chat_theme.h"
#include "ui/controls/swipe_handler.h"
#include "ui/controls/userpic_button.h"
#include "ui/effects/snowflakes.h"
#include "ui/effects/toggle_arrow.h"
#include "ui/text/text_options.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/widgets/shadow.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/new_badges.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/unread_badge_paint.h"
#include "ui/vertical_list.h"
#include "wallet/wallet_panel.h"
#include "window/themes/window_theme.h"
#include "window/window_controller.h"
#include "window/window_main_menu_helpers.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"
#include "window/window_session_controller_link_info.h"

#include "styles/style_chat.h" // popupMenuExpandedSeparator
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_wallet.h"
#include "styles/style_window.h"
#include "styles/style_window_main_menu.h"

#include <QtGui/QWindow>
#include <QtGui/QScreen>

#include <QtGui/QGuiApplication>
#include <QtGui/QClipboard>

// AyuGram includes
#include "white/white_settings.h"
#include "white/utils/telegram_helpers.h"
#include "boxes/abstract_box.h"
#include "styles/style_white_icons.h"
#include "lang_auto.h"
#include "white/features/glass_effect/glass_effect.h"
#include "white/features/privacy_blur/privacy_blur.h"
#include "white/ui/settings/settings_main.h"
#include "white/features/whitegram_crypto.h"
#include "white/features/whitegram_crypto_charts.h"
#include "white/features/whitegram_backend/whitegram_backend.h"
#include "white/ui/components/music_page.h"
#include "white/features/mini_games/mini_games_panel.h"
#include "ui/layers/generic_box.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "styles/style_layers.h"
#include "styles/style_info.h"

namespace Window {
namespace {

constexpr auto kPlayStatusLimit = 12;

// Opens a small box with a full interactive price chart of the asset:
// 7 days of hourly history, crosshair, price+date tooltip on hover.
void ShowCryptoChartBox(
		not_null<Window::SessionController*> controller,
		const QString &symbol,
		const QString &coinId,
		bool fiatRow,
		const QString &fiatCode) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		// Title: "GRAM · Gram" style, symbol first.
		const auto &prices = Whitegram::CryptoProvider::instance()
			.currentPrices();
		auto title = symbol;
		for (const auto &coin : prices) {
			if (coin.symbol == symbol) {
				title = symbol + u"  \u00b7  "_q + coin.name;
				break;
			}
		}
		box->setTitle(rpl::single(title));

		const auto chartHolder = box->addRow(
			object_ptr<Ui::FixedHeightWidget>(box, 260));
		const auto chart = Ui::CreateChild<Whitegram::FullChart>(
			chartHolder,
			260);
		chart->setColor(QColor(0x53, 0x8a, 0xf0));
		chart->setPrecision(2);
		chart->setPricePrefix(u"$"_q);

		chartHolder->widthValue(
		) | rpl::on_next([=](int width) {
			chart->setGeometryToLeft(0, 0, width, 260, width);
		}, chartHolder->lifetime());

		// Range switch: 24 hours / 7 days / 30 days / 90 days, starting
		// from the period chosen in the crypto settings.
		struct RangeOption {
			int days = 7;
			QString label;
			Ui::RoundButton *button = nullptr;
		};
		const auto options = box->lifetime().make_state<
			std::vector<RangeOption>>(std::vector<RangeOption>{
			{ 1, u"24H"_q },
			{ 7, u"7D"_q },
			{ 30, u"1M"_q },
			{ 90, u"3M"_q },
		});
		auto initialDays = WhiteSettings::getInstance().cryptoChartDays();
		if (initialDays != 1 && initialDays != 7
			&& initialDays != 30 && initialDays != 90) {
			initialDays = 7;
		}

		const auto load = [=](int days) {
			chart->setError(QString());
			const auto done = crl::guard(chart, [=](
					std::vector<Whitegram::ChartEntry> entries,
					bool ok) {
				if (ok && entries.size() >= 2) {
					chart->setEntries(std::move(entries));
				} else {
					// A clear error state instead of a forever-loading
					// chart; clicking the chart retries.
					chart->setError(
						QString::fromUtf8("Не удалось загрузить график\n"
							"Нажмите, чтобы повторить"));
				}
			});
			if (fiatRow) {
				Whitegram::CryptoProvider::instance().requestFiatHistory(
					fiatCode,
					days,
					done);
			} else {
				Whitegram::CryptoProvider::instance().requestCoinHistory(
					coinId,
					days,
					done);
			}
		};

		chart->retryRequests(
		) | rpl::on_next([=] {
			load(initialDays);
		}, chart->lifetime());

		// Rate-limit countdown: shows "temporarily blocked, N s" instead
		// of a forever-loading chart while the provider waits out the
		// API's anti-spam ban.
		Whitegram::CryptoProvider::instance().rateLimitSecondsLeftValue(
		) | rpl::on_next([=](int seconds) {
			chart->setRateLimitSeconds(seconds);
		}, chart->lifetime());

		const auto rangeRow = box->addRow(
			object_ptr<Ui::FixedHeightWidget>(box, 40));

		for (auto &option : *options) {
			option.button = Ui::CreateChild<Ui::RoundButton>(
				rangeRow,
				rpl::single(option.label),
				st::defaultBoxButton);
			option.button->resizeToWidth(52);
			const auto days = option.days;
			option.button->setClickedCallback([=] {
				load(days);
			});
		}

		// Lay the range buttons out in a row centered on the width.
		const auto layout = [=] {
			auto x = 0;
			for (auto &option : *options) {
				if (option.button) {
					option.button->moveToLeft(x, 0);
				}
				x += 56;
			}
		};
		layout();
		rangeRow->widthValue(
		) | rpl::on_next([=](int) {
			layout();
		}, rangeRow->lifetime());

		load(initialDays);

		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

[[nodiscard]] bool CanCheckSpecialEvent() {
	static const auto result = [] {
		const auto now = QDate::currentDate();
		return (now.month() == 12) || (now.month() == 1 && now.day() == 1);
	}();
	return result;
}

[[nodiscard]] bool CheckSpecialEvent() {
	const auto now = QDate::currentDate();
	return (now.month() == 12 && now.day() >= 24)
		|| (now.month() == 1 && now.day() == 1);
}

[[nodiscard]] rpl::producer<TextWithEntities> SetStatusLabel(
		not_null<Main::Session*> session) {
	return tr::white_AyuPreferences() | rpl::map([](const QString& text) {
		return tr::link(text);
	});
}

} // namespace

class MainMenu::ToggleAccountsButton final : public Ui::AbstractButton {
public:
	ToggleAccountsButton(QWidget *parent, not_null<Main::Account*> current);

	[[nodiscard]] int rightSkip() const {
		return _rightSkip.current();
	}
	[[nodiscard]] rpl::producer<int> rightSkipValue() const {
		return _rightSkip.value();
	}

private:
	void paintEvent(QPaintEvent *e) override;
	void paintUnreadBadge(Painter &p);

	void validateUnreadBadge();
	[[nodiscard]] QString computeUnreadBadge() const;

	const not_null<Main::Account*> _current;
	rpl::variable<int> _rightSkip = 0;
	Ui::Animations::Simple _toggledAnimation;
	bool _toggled = false;

	QString _unreadBadge;
	bool _unreadBadgeStale = false;

};

class MainMenu::ResetScaleButton final : public Ui::AbstractButton {
public:
	ResetScaleButton(QWidget *parent);

protected:
	void paintEvent(QPaintEvent *e) override;

	static constexpr auto kText = "100%";

};

MainMenu::ToggleAccountsButton::ToggleAccountsButton(
	QWidget *parent,
	not_null<Main::Account*> current)
: AbstractButton(parent)
, _current(current) {
	rpl::single(rpl::empty) | rpl::then(
		Core::App().unreadBadgeChanges()
	) | rpl::on_next([=] {
		_unreadBadgeStale = true;
		if (!_toggled) {
			validateUnreadBadge();
			update();
		}
	}, lifetime());

	auto &settings = Core::App().settings();
	if (Core::App().domain().accounts().size() < 2
		&& settings.mainMenuAccountsShown()) {
		settings.setMainMenuAccountsShown(false);
	}
	settings.mainMenuAccountsShownValue(
	) | rpl::filter([=](bool value) {
		return (_toggled != value);
	}) | rpl::on_next([=](bool value) {
		_toggled = value;
		_toggledAnimation.start(
			[=] { update(); },
			_toggled ? 0. : 1.,
			_toggled ? 1. : 0.,
			st::slideWrapDuration);
		validateUnreadBadge();
	}, lifetime());
	_toggledAnimation.stop();
}

void MainMenu::ToggleAccountsButton::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);

	const auto path = Ui::ToggleUpDownArrowPath(
		0. + width() - st::mainMenuTogglePosition.x(),
		0. + height() - st::mainMenuTogglePosition.y(),
		st::mainMenuToggleSize,
		st::mainMenuToggleFourStrokes,
		_toggledAnimation.value(_toggled ? 1. : 0.));

	auto hq = PainterHighQualityEnabler(p);
	p.fillPath(path, st::windowSubTextFg);

	paintUnreadBadge(p);
}

void MainMenu::ToggleAccountsButton::paintUnreadBadge(Painter &p) {
	const auto progress = 1. - _toggledAnimation.value(_toggled ? 1. : 0.);
	if (!progress) {
		return;
	}
	validateUnreadBadge();
	if (_unreadBadge.isEmpty()) {
		return;
	}

	auto st = Settings::Badge::Style();
	const auto right = width()
		- st::mainMenuTogglePosition.x()
		- st::mainMenuToggleSize * 3;
	const auto top = height()
		- st::mainMenuTogglePosition.y()
		- st::mainMenuBadgeSize / 2;
	p.setOpacity(progress);
	Ui::PaintUnreadBadge(p, _unreadBadge, right, top, st);
}

void MainMenu::ToggleAccountsButton::validateUnreadBadge() {
	const auto base = st::mainMenuTogglePosition.x()
		+ 2 * st::mainMenuToggleSize;
	if (_toggled) {
		_rightSkip = base;
		return;
	} else if (!_unreadBadgeStale) {
		return;
	}
	_unreadBadge = computeUnreadBadge();

	auto skip = base;
	if (!_unreadBadge.isEmpty()) {
		const auto st = Settings::Badge::Style();
		skip += 2 * st::mainMenuToggleSize
			+ Ui::CountUnreadBadgeSize(_unreadBadge, st).width();
	}
	_rightSkip = skip;
}

QString MainMenu::ToggleAccountsButton::computeUnreadBadge() const {
	const auto state = OtherAccountsUnreadStateCurrent(_current);
	return state.allMuted
		? QString()
		: (state.count > 0)
		? Lang::FormatCountToShort(state.count).string
		: QString();
}

MainMenu::ResetScaleButton::ResetScaleButton(QWidget *parent)
: AbstractButton(parent) {
	const auto margin = st::mainMenuCloudButton.height
		- st::mainMenuCloudSize;
	const auto textWidth = st::mainMenuResetScaleFont->width(kText);
	const auto innerWidth = st::mainMenuResetScaleLeft
		+ textWidth
		+ st::mainMenuResetScaleRight;
	const auto width = margin + innerWidth;
	resize(width, st::mainMenuCloudButton.height);
}

void MainMenu::ResetScaleButton::paintEvent(QPaintEvent *e) {
	Painter p(this);

	const auto innerHeight = st::mainMenuCloudSize;
	const auto radius = innerHeight / 2;
	const auto margin = st::mainMenuCloudButton.height
		- st::mainMenuCloudSize;
	const auto textWidth = st::mainMenuResetScaleFont->width(kText);
	const auto innerWidth = st::mainMenuResetScaleLeft
		+ textWidth
		+ st::mainMenuResetScaleRight;
	const auto left = margin / 2;
	const auto top = margin / 2;
	p.setPen(Qt::NoPen);
	p.setBrush(st::mainMenuCloudBg);
	p.drawRoundedRect(left, top, innerWidth, innerHeight, radius, radius);

	st::settingsIconInterfaceScale.paint(
		p,
		left + st::mainMenuResetScaleIconLeft,
		top + ((innerHeight - st::settingsIconInterfaceScale.height()) / 2),
		width(),
		st::mainMenuCloudFg->c);

	p.setFont(st::mainMenuResetScaleFont);
	p.setPen(st::mainMenuCloudFg);
	p.drawText(
		left + st::mainMenuResetScaleLeft,
		top + st::mainMenuResetScaleTop + st::mainMenuResetScaleFont->ascent,
		kText);
}

MainMenu::MainMenu(
	QWidget *parent,
	not_null<SessionController*> controller)
: LayerWidget(parent)
, _controller(controller)
, _userpicButton(
	this,
	_controller->session().user(),
	st::mainMenuUserpic)
, _toggleAccounts(this, &controller->session().account())
, _setEmojiStatus(this, SetStatusLabel(&controller->session()))
, _emojiStatusPanel(std::make_unique<Info::Profile::EmojiStatusPanel>())
, _badge(std::make_unique<Info::Profile::Badge>(
	this,
	st::settingsInfoPeerBadge,
	&controller->session(),
	Info::Profile::BadgeContentForPeer(controller->session().user()),
	_emojiStatusPanel.get(),
	[=] { return controller->isGifPausedAtLeastFor(GifPauseReason::Layer); },
	kPlayStatusLimit,
	Info::Profile::BadgeType::Premium))
, _exteraBadge(std::make_unique<Info::Profile::Badge>(
	this,
	st::infoPeerBadge,
	&controller->session(),
	ExteraBadgeTypeFromPeer(controller->session().user()),
	nullptr,
	[=] { return controller->isGifPausedAtLeastFor(GifPauseReason::Layer); },
	0,
	Info::Profile::BadgeType::Extera | Info::Profile::BadgeType::ExteraSupporter | Info::Profile::BadgeType::ExteraCustom | Info::Profile::BadgeType::WhitegramSponsor | Info::Profile::BadgeType::WhitegramUser | Info::Profile::BadgeType::WhitegramDeveloper | Info::Profile::BadgeType::WhitegramCustom))
, _scroll(this, st::defaultSolidScroll)
, _inner(_scroll->setOwnedWidget(
	object_ptr<Ui::VerticalLayout>(_scroll.data())))
, _topShadowSkip(_inner->add(
	object_ptr<Ui::FixedHeightWidget>(_inner.get(), st::lineWidth)))
, _accounts(_inner->add(object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
	_inner.get(),
	object_ptr<Ui::VerticalLayout>(_inner.get()))))
, _shadow(_inner->add(object_ptr<Ui::SlideWrap<Ui::PlainShadow>>(
	_inner.get(),
	object_ptr<Ui::PlainShadow>(_inner.get()))))
, _menu(_inner->add(
	object_ptr<Ui::VerticalLayout>(_inner.get()),
	{ 0, st::mainMenuSkip, 0, 0 }))
, _footer(_inner->add(object_ptr<Ui::RpWidget>(_inner.get())))
, _telegram(
	Ui::CreateChild<Ui::FlatLabel>(_footer.get(), st::mainMenuTelegramLabel))
, _betaBadge(
	Ui::CreateChild<Ui::FlatLabel>(_footer.get(), st::mainMenuBetaLabel))
, _version(AddVersionLabel(_footer)) {
	setAttribute(Qt::WA_OpaquePaintEvent);
	// The name is painted here; the menu rows below are children and stay sharp.
	WhiteFeatures::PrivacyBlur::Watch(
		this,
		WhiteFeatures::PrivacyBlur::Part::Profile,
		true);
	WhiteFeatures::PrivacyBlur::Watch(
		_userpicButton.data(),
		WhiteFeatures::PrivacyBlur::Part::Profile);

	setupUserpicButton();
	setupAccountsToggle();
	setupSetEmojiStatus();
	setupAccounts();
	setupArchive();
	setupMenu();

	const auto shadow = Ui::CreateChild<Ui::PlainShadow>(this);
	widthValue(
	) | rpl::on_next([=](int width) {
		const auto line = st::lineWidth;
		shadow->setGeometry(0, st::mainMenuCoverHeight - line, width, line);
	}, shadow->lifetime());

	_nightThemeSwitch.setCallback([this] {
		Expects(_nightThemeToggle != nullptr);

		const auto nightMode = Window::Theme::IsNightMode();
		if (_nightThemeToggle->toggled() != nightMode) {
			Window::Theme::ToggleNightMode();
			Window::Theme::KeepApplied();
		}
	});

	_footer->heightValue(
	) | rpl::on_next([=] {
		updateFooterLayout();
	}, _footer->lifetime());

	_telegram->widthValue(
	) | rpl::on_next([=] {
		updateFooterLayout();
	}, _telegram->lifetime());

	_betaBadge->widthValue(
	) | rpl::on_next([=] {
		updateFooterLayout();
	}, _betaBadge->lifetime());

	rpl::combine(
		heightValue(),
		_inner->heightValue()
	) | rpl::on_next([=] {
		updateInnerControlsGeometry();
	}, _inner->lifetime());

	parentResized();

	_telegram->setMarkedText(tr::link(
		u"Whitegram"_q,
		u"https://github.com/ImCloviie/whitegram"_q));
	_telegram->setLinksTrusted();
	setupFooterBetaBadge();
	// The canary version is too long for the "Version {version}" form.
	_version->setMarkedText(
		tr::link(
			Core::BuildIsCanary
				? currentVersionShortText()
				: tr::lng_settings_current_version(
					tr::now,
					lt_version,
					currentVersionShortText()),
			1) // Link 1.
		.append(QChar(' '))
		.append(QChar(8211))
		.append(QChar(' '))
		.append(tr::link(tr::lng_menu_about(tr::now), 2))); // Link 2.
	_version->setLink(
		1,
		std::make_shared<UrlClickHandler>(Core::App().changelogLink()));
	_version->setLink(
		2,
		std::make_shared<LambdaClickHandler>([=] {
			controller->show(Box(AboutBox, controller));
		}));

	rpl::combine(
		_toggleAccounts->rightSkipValue(),
		rpl::single(rpl::empty) | rpl::then(_badge->updated()),
		rpl::single(rpl::empty) | rpl::then(_exteraBadge->updated())
	) | rpl::on_next([=] {
		moveBadge();
	}, lifetime());
	_badge->setPremiumClickCallback([=] {
		chooseEmojiStatus();
	});
	{
		const auto user = controller->session().user();
		// The handler returns early for a peer without a badge, and the
		// Whitegram user badge can appear asynchronously.
		_exteraBadge->setPremiumClickCallback(badgeClickHandler(user));
	}

	_controller->session().downloaderTaskFinished(
	) | rpl::on_next([=] {
		update();
	}, lifetime());

	initResetScaleButton();

	if (CanCheckSpecialEvent() && CheckSpecialEvent()) {
		const auto snowLifetime = lifetime().make_state<rpl::lifetime>();
		const auto rebuild = [=] {
			const auto snowRaw = Ui::CreateChild<Ui::RpWidget>(this);
			const auto snow = snowLifetime->make_state<Ui::Snowflakes>(
				[=](const QRect &r) { snowRaw->update(r); });
			snow->setBrush(QColor(230, 230, 230));
			_showFinished.value(
			) | rpl::on_next([=](bool shown) {
				snow->setPaused(!shown);
			}, snowRaw->lifetime());
			snowRaw->paintRequest(
			) | rpl::on_next([=](const QRect &r) {
				auto p = Painter(snowRaw);
				p.fillRect(r, st::mainMenuBg);
				drawName(p);
				snow->paint(p, snowRaw->rect());
			}, snowRaw->lifetime());
			widthValue(
			) | rpl::on_next([=](int width) {
				snowRaw->setGeometry(0, 0, width, st::mainMenuCoverHeight);
			}, snowRaw->lifetime());
			snowRaw->show();
			snowRaw->lower();
			snowRaw->setAttribute(Qt::WA_TransparentForMouseEvents);
			snowLifetime->add([=] { base::unique_qptr{ snowRaw }; });
		};
		Window::Theme::IsNightModeValue(
		) | rpl::on_next([=](bool isNightMode) {
			snowLifetime->destroy();
			if (isNightMode) {
				rebuild();
			}
		}, lifetime());
	}

	setupSwipe();
}

MainMenu::~MainMenu() = default;

void MainMenu::moveBadge() {
	const auto badgeWidth = _badge->widget()
		? _badge->widget()->width()
		: 0;
	const auto exteraBadgeWidth = _exteraBadge->widget()
		? _exteraBadge->widget()->width()
		: 0;
	if (!badgeWidth && !exteraBadgeWidth) {
		return;
	}
	const auto nameGap = badgeWidth ? st::semiboldFont->spacew : 0;
	const auto exteraGap = exteraBadgeWidth
		? st::infoVerifiedCheckPosition.x()
		: 0;
	const auto reserved = nameGap
		+ badgeWidth
		+ exteraGap
		+ exteraBadgeWidth;
	const auto available = width()
		- st::mainMenuCoverNameLeft
		- _toggleAccounts->rightSkip()
		- reserved;
	const auto nameLeft = st::mainMenuCoverNameLeft;
	const auto nameEnd = nameLeft
		+ std::min(_name.maxWidth(), available);
	if (_badge->widget()) {
		_badge->move(
			nameEnd + nameGap,
			st::mainMenuCoverNameTop,
			st::mainMenuCoverNameTop + st::semiboldFont->height);
	}
	if (_exteraBadge->widget()) {
		_exteraBadge->move(
			nameEnd + nameGap + badgeWidth,
			st::mainMenuCoverNameTop,
			st::mainMenuCoverNameTop + st::semiboldFont->height);
	}
}

void MainMenu::setupArchive() {
	using namespace Settings;

	const auto controller = _controller;
	const auto folder = [=] {
		return controller->session().data().folderLoaded(Data::Folder::kId);
	};
	const auto showArchive = [=](Qt::KeyboardModifiers modifiers) {
		if (const auto f = folder()) {
			if (modifiers & Qt::ControlModifier) {
				controller->showInNewWindow(Window::SeparateId(
					Window::SeparateType::Archive,
					&controller->session()));
			} else {
				controller->openFolder(f);
			}
			controller->window().hideSettingsAndLayer();
			controller->removeLayerBlackout();
		}
	};
	const auto checkArchive = [=] {
		const auto f = folder();
		return f
			&& (!f->chatsList()->empty() || f->storiesCount() > 0)
			&& controller->session().settings().archiveInMainMenu();
	};

	const auto wrap = _menu->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			_menu,
			object_ptr<Ui::VerticalLayout>(_menu)));
	const auto inner = wrap->entity();
	wrap->toggle(checkArchive(), anim::type::instant);

	const auto button = AddButtonWithIcon(
		inner,
		tr::lng_archived_name(),
		st::mainMenuButton,
		{ &st::menuIconArchiveOpen });
	inner->add(
		object_ptr<Ui::PlainShadow>(inner),
		{ 0, st::mainMenuSkip, 0, st::mainMenuSkip });
	button->setAcceptBoth(true);
	button->clicks(
	) | rpl::on_next([=](Qt::MouseButton which) {
		if (which == Qt::LeftButton) {
			showArchive(button->clickModifiers());
			return;
		} else if (which != Qt::RightButton) {
			return;
		}
		_contextMenu = base::make_unique_q<Ui::PopupMenu>(
			this,
			st::popupMenuExpandedSeparator);
		Window::FillDialogsEntryMenu(
			_controller,
			Dialogs::EntryState{
				.key = folder(),
				.section = Dialogs::EntryState::Section::ContextMenu,
			},
			Ui::Menu::CreateAddActionCallback(_contextMenu));
		_contextMenu->popup(QCursor::pos());
	}, button->lifetime());

	const auto now = folder();
	auto folderValue = now
		? (rpl::single(now) | rpl::type_erased)
		: controller->session().data().chatsListChanges(
		) | rpl::filter([](Data::Folder *folder) {
			return folder && (folder->id() == Data::Folder::kId);
		}) | rpl::take(1);

	using namespace Settings;
	Badge::AddUnread(button, rpl::single(rpl::empty) | rpl::then(std::move(
		folderValue
	) | rpl::map([=](not_null<Data::Folder*> folder) {
		return folder->owner().chatsList(folder)->unreadStateChanges();
	}) | rpl::flatten_latest() | rpl::to_empty) | rpl::map([=] {
		const auto loaded = folder();
		const auto state = loaded
			? loaded->chatListBadgesState()
			: Dialogs::BadgesState();
		return Badge::UnreadBadge{ state.unreadCounter, true };
	}));

	rpl::merge(
		controller->session().data().chatsListChanges(
		) | rpl::filter([](Data::Folder *folder) {
			return folder && (folder->id() == Data::Folder::kId);
		}) | rpl::to_empty,
		controller->session().data().stories().sourcesChanged(
			Data::StorySourcesList::Hidden
		)
	) | rpl::on_next([=] {
		const auto isArchiveVisible = checkArchive();
		wrap->toggle(isArchiveVisible, anim::type::normal);
		if (!isArchiveVisible) {
			_contextMenu = nullptr;
		}
		update();
	}, lifetime());
}

void MainMenu::setupUserpicButton() {
	_userpicButton->setClickedCallback([=] { toggleAccounts(); });
	_userpicButton->show();
}

void MainMenu::toggleAccounts() {
	auto &settings = Core::App().settings();
	const auto shown = !settings.mainMenuAccountsShown();
	settings.setMainMenuAccountsShown(shown);
	Core::App().saveSettingsDelayed();
}

void MainMenu::setupAccounts() {
	const auto inner = _accounts->entity();

	inner->add(object_ptr<Ui::FixedHeightWidget>(inner, st::mainMenuSkip));
	auto events = Settings::SetupAccounts(inner, _controller);
	inner->add(object_ptr<Ui::FixedHeightWidget>(inner, st::mainMenuSkip));

	std::move(
		events.closeRequests
	) | rpl::on_next([=] {
		closeLayer();
	}, inner->lifetime());

	_accounts->toggleOn(Core::App().settings().mainMenuAccountsShownValue());
	_accounts->finishAnimating();

	_shadow->setDuration(0)->toggleOn(_accounts->shownValue());
}

void MainMenu::setupAccountsToggle() {
	_toggleAccounts->show();
	_toggleAccounts->setAcceptBoth();
	_toggleAccounts->addClickHandler([=](Qt::MouseButton button) {
		if (button == Qt::LeftButton) {
			toggleAccounts();
		}
	});
}

void MainMenu::setupSetEmojiStatus() {
	_setEmojiStatus->overrideLinkClickHandler([=] {
		_controller->showSettings(Settings::WhitegramMain::Id());
	});
}

void MainMenu::parentResized() {
	resize(st::mainMenuWidth, parentWidget()->height());
}

void MainMenu::showFinished() {
	_showFinished = true;

	_controller->checkHighlightControl(
		u"main-menu/emoji-status"_q,
		_setEmojiStatus,
		Settings::SubsectionTitleHighlight());
	_controller->checkHighlightControl(
		u"main-menu/night-mode"_q,
		_nightThemeToggle);
}

void MainMenu::setupMenu() {
	using namespace Settings;

	const auto &settings = WhiteSettings::getInstance();

	const auto controller = _controller;
	const auto addAction = [&](
			rpl::producer<QString> text,
			IconDescriptor &&descriptor) {
		return AddButtonWithIcon(
			_menu,
			std::move(text),
			st::mainMenuButton,
			std::move(descriptor));
	};
	if (!_controller->session().supportMode()) {
		if (settings.showMyProfileInDrawer())
		_menu->add(
			CreateButtonWithIcon(
				_menu,
				tr::lng_menu_my_profile(),
				st::mainMenuButton,
				{ &st::menuIconProfile })
		)->setClickedCallback([=] {
			controller->showSection(
				Info::Stories::MakeMyProfile(controller->session().user()));
		});

		if (settings.showBotsInDrawer())
		SetupMenuBots(_menu, controller);

		if (settings.showSendBotInDrawer()) {
			addAction(
				Settings::trWhitegram(
					QString::fromUtf8("CryptoBot"),
					QString("CryptoBot")),
				{ &st::menuIconSend }
			)->setClickedCallback([=] {
				controller->showPeerByLink(Window::PeerByLinkInfo{
					.usernameOrId = QString("send"),
					.attachBotMainOpen = true,
				});
			});
		}

		if (settings.showMyProfileInDrawer()
			|| settings.showBotsInDrawer()
			|| settings.showSendBotInDrawer())
		_menu->add(
			object_ptr<Ui::PlainShadow>(_menu),
			{ 0, st::mainMenuSkip, 0, st::mainMenuSkip });

		if (settings.showNewGroupInDrawer())
		AddMyChannelsBox(addAction(
			tr::lng_create_group_title(),
			{ &st::menuIconGroups }
		), controller, true)->addClickHandler([=](Qt::MouseButton which) {
			if (which == Qt::LeftButton) {
				controller->showNewGroup();
			}
		});

		if (settings.showNewChannelInDrawer())
		AddMyChannelsBox(addAction(
			tr::lng_create_channel_title(),
			{ &st::menuIconChannel }
		), controller, false)->addClickHandler([=](Qt::MouseButton which) {
			if (which == Qt::LeftButton) {
				controller->showNewChannel();
			}
		});

		if (settings.showContactsInDrawer())
		addAction(
			tr::lng_menu_contacts(),
			{ &st::menuIconUserShow }
		)->setClickedCallback([=] {
			controller->show(PrepareContactsBox(controller));
		});
		if (settings.showCallsInDrawer())
		addAction(
			tr::lng_menu_calls(),
			{ &st::menuIconPhone }
		)->setClickedCallback([=] {
			::Calls::ShowCallsBox(controller);
		});
		if (settings.showSavedMessagesInDrawer())
		addAction(
			tr::lng_saved_messages(),
			{ &st::menuIconSavedMessages }
		)->setClickedCallback([=] {
			controller->showPeerHistory(controller->session().user());
		});
		addAction(
			Settings::trWhitegram(QString::fromUtf8("Музыка"), u"Music"_q),
			{ &st::menuIconSoundOn }
		)->setClickedCallback([=] {
			// Hiding the layer destroys this menu and the lambda with it.
			const auto window = controller;
			WhiteUi::MusicPage::Show(window);
			window->hideLayer(anim::type::normal);
		});
		if (settings.showMiniGamesInDrawer()) {
			addAction(
				Settings::trWhitegram(
					QString::fromUtf8("Мини-игры"),
					u"Mini-games"_q),
				{ &st::menuIconBot }
			)->setClickedCallback([=] {
				// Hiding the layer destroys this menu and its lambda.
				const auto window = controller;
				WhiteFeatures::MiniGames::Show(window);
				window->hideLayer(anim::type::normal);
			});
		}
		if (settings.showLReadToggleInDrawer()) {
			addAction(
				tr::white_LReadMessages(),
				{&st::whiteLReadMenuIcon}
			)->setClickedCallback([=]() mutable
			{
				auto &ghost = WhiteSettings::ghost(&controller->session());
				const auto prev = ghost.sendReadMessages();
				ghost.setSendReadMessages(false);

				const auto chats = controller->session().data().chatsList();
				MarkAsReadChatList(chats);

				ghost.setSendReadMessages(prev);
			});
		}

		if (settings.showSReadToggleInDrawer()) {
			auto callback = [=](Fn<void()> &&close) mutable {
				auto &ghost = WhiteSettings::ghost(&controller->session());
				const auto prev = ghost.sendReadMessages();
				ghost.setSendReadMessages(true);

				auto chats = controller->session().data().chatsList();
				MarkAsReadChatList(chats);

				// slight delay for forums to send packets
				dispatchToMainThread(crl::guard(controller, [=] {
					auto &ghost = WhiteSettings::ghost(&controller->session());
					ghost.setSendReadMessages(prev);
				}), 200);
				close();
			};

			addAction(
				tr::white_SReadMessages(),
				{&st::whiteSReadMenuIcon}
			)->setClickedCallback([=]
			{
				auto box = Ui::MakeConfirmBox({
					.text = tr::white_ReadConfirmationBoxQuestion(),
					.confirmed = callback,
					.confirmText = tr::white_ReadConfirmationBoxActionText()
				});
				Ui::show(std::move(box));
			});
		}

		const auto session = &controller->session();
		const auto wallet = _menu->add(
			object_ptr<Ui::SlideWrap<Ui::SettingsButton>>(
				_menu,
				CreateButtonWithIcon(
					_menu,
					tr::lng_wallet_menu(),
					st::mainMenuButton,
					{ &st::walletMenuIcon })));
		Ui::NewBadge::AddAfterButtonText(
			wallet->entity(),
			tr::lng_wallet_menu(),
			st::mainMenuButton);
		wallet->toggleOn(session->appConfig().value(
		) | rpl::map([=] {
			return session->appConfig().walletAvailable();
		}) | rpl::distinct_until_changed());
		wallet->finishAnimating();
		wallet->entity()->setClickedCallback([=] {
			controller->window().hideSettingsAndLayer();
			Wallet::ShowWallet(session);
		});
	} else {
		addAction(
			tr::lng_profile_add_contact(),
			{ &st::menuIconProfile }
		)->setClickedCallback([=] {
			controller->showAddContact();
		});
		addAction(
			rpl::single(u"Fix chats order"_q),
			{ &st::menuIconPin }
		)->toggleOn(rpl::single(
			_controller->session().settings().supportFixChatsOrder()
		))->toggledChanges(
		) | rpl::on_next([=](bool fix) {
			_controller->session().settings().setSupportFixChatsOrder(fix);
			_controller->session().saveSettings();
		}, _menu->lifetime());
		addAction(
			rpl::single(u"Reload templates"_q),
			{ &st::menuIconRestore }
		)->setClickedCallback([=] {
			_controller->session().supportTemplates().reload();
		});
	}
	addAction(
		tr::lng_menu_settings(),
		{ &st::menuIconSettings }
	)->setClickedCallback([=] {
		controller->showSettings();
	});

	if (settings.showNightModeToggleInDrawer()) {

	_nightThemeToggle = addAction(
		tr::lng_menu_night_mode(),
		{ &st::menuIconNightMode }
	)->toggleOn(_nightThemeSwitches.events_starting_with(
		Window::Theme::IsNightMode()
	));
	_nightThemeToggle->toggledChanges(
	) | rpl::filter([=](bool night) {
		return (night != Window::Theme::IsNightMode());
	}) | rpl::on_next([=](bool night) {
		if (Window::Theme::Background()->editingTheme()) {
			_nightThemeSwitches.fire(!night);
			controller->show(Ui::MakeInformBox(
				tr::lng_theme_editor_cant_change_theme()));
			return;
		}
		const auto weak = base::make_weak(this);
		const auto toggle = [=] {
			if (!weak) {
				Window::Theme::ToggleNightMode();
				Window::Theme::KeepApplied();
			} else {
				_nightThemeSwitch.callOnce(st::mainMenu.itemToggle.duration);
			}
		};
		Window::Theme::ToggleNightModeWithConfirmation(
			&_controller->window(),
			toggle);
	}, _nightThemeToggle->lifetime());
	Core::App().settings().systemDarkModeValue(
	) | rpl::on_next([=](std::optional<bool> darkMode) {
		const auto darkModeEnabled
			= Core::App().settings().systemDarkModeEnabled();
		if (darkModeEnabled && darkMode.has_value()) {
			_nightThemeSwitches.fire_copy(*darkMode);
		}
	}, _nightThemeToggle->lifetime());

	}

	if (settings.showGhostToggleInDrawer()) {
		auto ghostActiveChanges = WhiteSettings::getInstance().useGlobalGhostModeValue()
			| rpl::map([controller = _controller](bool) {
				return WhiteSettings::ghost(&controller->session()).ghostModeActiveValue();
			})
			| rpl::flatten_latest();

		const auto ghostModeToggle = addAction(
			tr::white_GhostModeToggle(),
			{&st::whiteGhostIcon}
		)->toggleOn(std::move(ghostActiveChanges));

		ghostModeToggle->toggledChanges(
		) | rpl::on_next(
			[controller = _controller](bool ghostMode)
			{
				auto &ghost = WhiteSettings::ghost(&controller->session());
				ghost.setGhostModeEnabled(ghostMode);
			},
			ghostModeToggle->lifetime());
	}

	if (settings.showGlassToggleInDrawer()) {
		const auto glassToggle = addAction(
			Settings::trWhitegram(
				QString::fromUtf8("Эффект стекла"),
				u"Glass effect"_q),
			{ &st::menuIconChangeColors }
		)->toggleOn(WhiteSettings::getInstance().glassEffectValue());

		glassToggle->toggledChanges(
		) | rpl::on_next([](bool enabled) {
			WhiteSettings::getInstance().setGlassEffect(enabled);
		}, glassToggle->lifetime());
	}

	if (settings.showPrivacyBlurToggleInDrawer()) {
		const auto blurToggle = addAction(
			Settings::trWhitegram(
				QString::fromUtf8("Размытие личного"),
				u"Privacy blur"_q),
			{ &st::menuIconSpoiler }
		)->toggleOn(WhiteSettings::getInstance().privacyBlurValue());

		blurToggle->toggledChanges(
		) | rpl::on_next([](bool enabled) {
			WhiteSettings::getInstance().setPrivacyBlur(enabled);
		}, blurToggle->lifetime());
	}

	if (settings.showStreamerToggleInDrawer()) {
		const auto streamerModeToggle = addAction(
			tr::white_StreamerModeToggle(),
			{&st::whiteStreamerModeMenuIcon}
		)->toggleOn(WhiteSettings::getInstance().streamerModeValue());

		streamerModeToggle->toggledChanges(
		) | rpl::on_next(
			[=](bool enabled)
			{
				WhiteSettings::getInstance().setStreamerMode(enabled);
			},
			streamerModeToggle->lifetime());
	}

	if (settings.showCryptoInDrawer()) {
		_menu->add(
			object_ptr<Ui::PlainShadow>(_menu),
			{ 0, st::mainMenuSkip, 0, st::mainMenuSkip });

		auto &crypto = Whitegram::CryptoProvider::instance();
		crypto.start();

		const auto cryptoContainer = _menu->add(
			object_ptr<Ui::VerticalLayout>(_menu));

		// One row: "SYM  price  +x.x%" on the left (shifted left of the
		// menu button text) and a small real sparkline chart on the right.
		// Clicking the chart opens a box with a full interactive chart.
		const auto addRateRow = [=](
				const QString &symbol,
				const QString &text,
				const QString &changeText,
				bool positive,
				const Whitegram::PriceHistory *history,
				const QString &coinId,
				bool fiatRow,
				const QString &fiatCode) {
			const auto &s = WhiteSettings::getInstance();
			const auto showChart = s.showCryptoCharts();
			const auto rowHeight = 40;

			// Fixed height row: RpWidget alone reports height 0 and the
			// vertical layout collapses it to nothing.
			const auto row = Ui::CreateChild<Ui::FixedHeightWidget>(
				cryptoContainer,
				rowHeight);
			row->show();

			const auto labelText = text
				+ (changeText.isEmpty() ? QString() : u"  "_q + changeText);
			const auto label = Ui::CreateChild<Ui::FlatLabel>(
				row,
				rpl::single(labelText),
				st::defaultFlatLabel);
			label->show();

			// The sparkline spans most of the row height, so the line is
			// clearly visible; it hides entirely when disabled in settings.
			const auto sparkHeight = rowHeight - 8;
			const auto sparkline = showChart
				? Ui::CreateChild<Whitegram::Sparkline>(row, sparkHeight)
				: nullptr;
			if (sparkline) {
				sparkline->setColor(positive
					? QColor(0x4e, 0xb5, 0x71)
					: QColor(0xe4, 0x7c, 0x6f));
				sparkline->setPrecision(2);
				sparkline->setPricePrefix(u"$"_q);
				sparkline->show();
				if (history && !history->empty()) {
					sparkline->setEntries(history->points);
				}
				sparkline->clicks(
				) | rpl::on_next([=] {
					ShowCryptoChartBox(
						_controller,
						symbol,
						coinId,
						fiatRow,
						fiatCode);
				}, sparkline->lifetime());
			}

			row->widthValue(
			) | rpl::on_next([=](int width) {
				const auto sparkWidth = 76;
				const auto sparkLeft = showChart
					? (width - sparkWidth - 12)
					: width;
				if (sparkline) {
					sparkline->setGeometryToLeft(
						sparkLeft,
						8,
						sparkWidth,
						sparkHeight,
						width);
				}
				// Resize first: the vertical centering must use the
				// final (possibly wrapped) height, otherwise a
				// two-line label sits too high and its second line
				// disappears under the next row.
				label->resizeToWidth(std::max(
					1,
					sparkLeft - st::mainMenuButton.padding.left() + 24));
				label->moveToLeft(
					st::mainMenuButton.padding.left() - 24,
					(rowHeight - label->height()) / 2,
					width);
			}, row->lifetime());

			cryptoContainer->add(
				object_ptr<Ui::FixedHeightWidget>::fromRaw(row),
				{ 0, 1, 0, 1 });
			return row;
		};

		const auto rebuild = [=] {
			while (cryptoContainer->count()) {
				delete cryptoContainer->widgetAt(0);
			}

			const auto &s = WhiteSettings::getInstance();
			const auto fiat = s.cryptoFiatCurrency();
			const auto &prices = Whitegram::CryptoProvider::instance()
				.currentPrices();
			const auto &histories = Whitegram::CryptoProvider::instance()
				.currentHistories();

			const auto findHistory = [&](const QString &id) {
				for (const auto &h : histories) {
					if (h.id == id) {
						return &h;
					}
				}
				return (const Whitegram::PriceHistory*)nullptr;
			};

			auto shownCoinIds = std::vector<QString>();
			for (const auto &coin : prices) {
				const auto show =
					(coin.symbol == u"BTC"_q && s.showBTC())
					|| (coin.symbol == u"ETH"_q && s.showETH())
					|| (coin.symbol == u"GRAM"_q && s.showTON())
					|| (coin.symbol == u"SOL"_q && s.showSOL())
					|| (coin.symbol == u"BNB"_q && s.showBNB());
				if (!show) {
					continue;
				}
				shownCoinIds.push_back(coin.id);

				const auto price = Whitegram::CryptoProvider::coinPrice(
					coin,
					fiat);

				const auto text = coin.symbol
					+ u"  "_q
					+ Whitegram::CryptoProvider::formatPrice(price, fiat);

				const auto changeText = s.showCryptoChanges()
					? ((coin.change24h >= 0
						? u"+"_q
						: QString())
						+ QString::number(coin.change24h, 'f', 1)
						+ u"%"_q)
					: QString();

				addRateRow(
					coin.symbol,
					text,
					changeText,
					coin.change24h >= 0.0,
					findHistory(coin.id),
					coin.id,
					false,
					QString());
			}

			// Refresh the sparkline data set: the provider fetches the
			// 7-day history for every shown coin and fiat once per 5 min.
			Whitegram::CryptoProvider::instance().refreshHistories(
				shownCoinIds);

			// Fiat calculation hack using BTC as the bridge
			if (!prices.empty()) {
				const auto &btc = prices.front();
				if (btc.priceUsd > 0.0) {
					const auto usdToRub = btc.priceRub / btc.priceUsd;
					const auto eurToRub = btc.priceRub / btc.priceEur;
					const auto usdToEur = btc.priceEur / btc.priceUsd;
					const auto eurToUsd = btc.priceUsd / btc.priceEur;

					if (s.showFiatUSD()) {
						QString text;
						switch (fiat) {
						case 1: text = u"USD  "_q + Whitegram::CryptoProvider::formatPrice(usdToEur, 1); break;
						case 2: text = u"USD  "_q + Whitegram::CryptoProvider::formatPrice(usdToRub, 2); break;
						default: text = u"USD  "_q + Whitegram::CryptoProvider::formatPrice(1.0, 0); break;
						}

						addRateRow(
							u"USD"_q,
							text,
							QString(),
							true,
							findHistory(u"usd"_q),
							QString(),
							true,
							u"USD"_q);
					}

					if (s.showFiatEUR()) {
						QString text;
						switch (fiat) {
						case 0: text = u"EUR  "_q + Whitegram::CryptoProvider::formatPrice(eurToUsd, 0); break;
						case 2: text = u"EUR  "_q + Whitegram::CryptoProvider::formatPrice(eurToRub, 2); break;
						default: text = u"EUR  "_q + Whitegram::CryptoProvider::formatPrice(1.0, 1); break;
						}

						addRateRow(
							u"EUR"_q,
							text,
							QString(),
							true,
							findHistory(u"eur"_q),
							QString(),
							true,
							u"EUR"_q);
					}

					if (s.showFiatRUB()) {
						QString text;
						switch (fiat) {
						case 0: text = u"RUB  "_q + Whitegram::CryptoProvider::formatPrice(1.0 / usdToRub, 0); break;
						case 1: text = u"RUB  "_q + Whitegram::CryptoProvider::formatPrice(1.0 / eurToRub, 1); break;
						default: text = u"RUB  "_q + Whitegram::CryptoProvider::formatPrice(1.0, 2); break;
						}

						addRateRow(
							u"RUB"_q,
							text,
							QString(),
							true,
							findHistory(u"rub"_q),
							QString(),
							true,
							u"RUB"_q);
					}
				}
			}

			cryptoContainer->resizeToWidth(cryptoContainer->width());
		};

		rebuild();

		std::move(
			crypto.pricesValue()
		) | rpl::on_next([=](const std::vector<Whitegram::CoinPrice> &) {
			rebuild();
		}, cryptoContainer->lifetime());

		std::move(
			crypto.historiesValue()
		) | rpl::on_next([=](const std::vector<Whitegram::PriceHistory> &) {
			rebuild();
		}, cryptoContainer->lifetime());

		WhiteSettings::getInstance().cryptoFiatCurrencyChanges(
		) | rpl::on_next([=](int) {
			rebuild();
		}, cryptoContainer->lifetime());

		WhiteSettings::getInstance().showCryptoChartsChanges(
		) | rpl::on_next([=](bool) {
			rebuild();
		}, cryptoContainer->lifetime());

		WhiteSettings::getInstance().showCryptoChangesChanges(
		) | rpl::on_next([=](bool) {
			rebuild();
		}, cryptoContainer->lifetime());

		WhiteSettings::getInstance().cryptoChartDaysChanges(
		) | rpl::on_next([=](int) {
			// The new period changes the wanted history set: the provider
			// refetches it and the rebuild follows from historiesValue().
			auto ids = std::vector<QString>();
			for (const auto &coin : Whitegram::CryptoProvider::instance()
				.currentPrices()) {
				ids.push_back(coin.id);
			}
			Whitegram::CryptoProvider::instance().refreshHistories(ids);
			rebuild();
		}, cryptoContainer->lifetime());
	}

	if (settings.showTimeSpentInDrawer()) {
		_menu->add(
			object_ptr<Ui::PlainShadow>(_menu),
			{ 0, st::mainMenuSkip + 8, 0, st::mainMenuSkip + 8 });

		// The label template is user-chosen (settings → time counter).
		const auto labelPrefix = [](int style) {
			switch (style) {
			case 1: return QString::fromUtf8("В Whitegram: ");
			case 2: return QString::fromUtf8("Залипание: ");
			case 3: return QString::fromUtf8("Онлайн: ");
			default: return QString::fromUtf8("В приложении: ");
			}
		};

		// Subscribe to this window's account, including server corrections
		// received while another account is active.
		auto timeText = rpl::combine(
			WhiteSettings::getInstance().timeSpentValue(_controller->session().userId().bare),
			WhiteSettings::getInstance().timeSpentFormatValue(),
			WhiteSettings::getInstance().timeSpentLabelStyleValue()
		) | rpl::map([labelPrefix](int64 minutes, int format, int labelStyle) {
			return labelPrefix(labelStyle)
				+ formatTimeSpent(minutes, format);
		});

		const auto timeLabel = Ui::CreateChild<Ui::FlatLabel>(
			_menu,
			std::move(timeText),
			st::defaultFlatLabel);

		// Aligned with the crypto rows above (they sit 24px left of the
		// regular menu padding).
		_menu->add(
			object_ptr<Ui::FlatLabel>::fromRaw(timeLabel),
			{ st::mainMenuButton.padding.left() - 24, 8, 0, 8 });
	}
}

void MainMenu::resizeEvent(QResizeEvent *e) {
	_inner->resizeToWidth(width());
	updateControlsGeometry();
}

void MainMenu::updateControlsGeometry() {
	_userpicButton->moveToLeft(
		st::mainMenuUserpicLeft,
		st::mainMenuUserpicTop);
	if (_resetScaleButton) {
		_resetScaleButton->moveToRight(0, 0);
	}
	_setEmojiStatus->moveToLeft(
		st::mainMenuCoverStatusLeft,
		st::mainMenuCoverStatusTop,
		width());
	_toggleAccounts->setGeometry(
		0,
		st::mainMenuCoverNameTop,
		width(),
		st::mainMenuCoverHeight - st::mainMenuCoverNameTop);
	// Allow cover shadow over the scrolled content.
	const auto top = st::mainMenuCoverHeight - st::lineWidth;
	_scroll->setGeometry(0, top, width(), height() - top);
	updateInnerControlsGeometry();
}

void MainMenu::updateInnerControlsGeometry() {
	const auto contentHeight = _accounts->height()
		+ _shadow->height()
		+ st::mainMenuSkip
		+ _menu->height();
	const auto available = height() - st::mainMenuCoverHeight - contentHeight;
	const auto footerHeight = std::max(
		available,
		st::mainMenuFooterHeightMin);
	if (_footer->height() != footerHeight) {
		_footer->resize(_footer->width(), footerHeight);
	}
}

void MainMenu::chooseEmojiStatus() {
	if (_controller->showFrozenError()) {
		return;
	} else if (const auto widget = _badge->widget()) {
		setupEmojiStatusDismiss();
		_emojiStatusPanel->show(_controller, widget, _badge->sizeTag());
	} else {
		ShowPremiumPreviewBox(_controller, PremiumFeature::EmojiStatus);
	}
}

void MainMenu::setupEmojiStatusDismiss() {
	if (_emojiStatusDismissSetup) {
		return;
	}
	_emojiStatusDismissSetup = true;

	base::install_event_filter(this, parentWidget(), [=](
			not_null<QEvent*> e) {
		if (e->type() != QEvent::MouseButtonPress
			|| !_emojiStatusPanel->shown()) {
			return base::EventFilterResult::Continue;
		}
		_emojiStatusPanel->hideAnimated();
		return base::EventFilterResult::Cancel;
	});
}

bool MainMenu::eventHook(QEvent *event) {
	const auto type = event->type();
	if (type == QEvent::TouchBegin
		|| type == QEvent::TouchUpdate
		|| type == QEvent::TouchEnd
		|| type == QEvent::TouchCancel) {
		QGuiApplication::sendEvent(_inner, event);
	}
	return RpWidget::eventHook(event);
}

void MainMenu::hideEvent(QHideEvent *e) {
	_emojiStatusPanel->hideFast();
}

void MainMenu::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);
	const auto clip = e->rect();
	const auto cover = QRect(0, 0, width(), st::mainMenuCoverHeight);

	p.fillRect(clip, st::mainMenuBg);
	if (cover.intersects(clip)) {
		drawName(p);
	}
}

void MainMenu::drawName(Painter &p) {
	const auto widthText = width()
		- st::mainMenuCoverNameLeft
		- _toggleAccounts->rightSkip();

	const auto user = _controller->session().user();
	if (_nameVersion < user->nameVersion()) {
		_nameVersion = user->nameVersion();
		_name.setText(
			st::semiboldTextStyle,
			user->name(),
			Ui::NameTextOptions());
		moveBadge();
	}
	p.setFont(st::semiboldFont);
	p.setPen(st::windowBoldFg);
	const auto badgeWidth = _badge->widget()
		? _badge->widget()->width()
		: 0;
	const auto exteraBadgeWidth = _exteraBadge->widget()
		? _exteraBadge->widget()->width()
		: 0;
	const auto nameGap = badgeWidth ? st::semiboldFont->spacew : 0;
	const auto exteraGap = exteraBadgeWidth
		? st::infoVerifiedCheckPosition.x()
		: 0;
	const auto reserved = nameGap
		+ badgeWidth
		+ exteraGap
		+ exteraBadgeWidth;
	_name.drawLeftElided(
		p,
		st::mainMenuCoverNameLeft,
		st::mainMenuCoverNameTop,
		widthText - reserved,
		width());
}

void MainMenu::initResetScaleButton() {
	_controller->widget()->screenValue(
	) | rpl::map([](not_null<QScreen*> screen) {
		return rpl::single(
			screen->availableGeometry()
		) | rpl::then(
			base::qt_signal_producer(
				screen.get(),
				&QScreen::availableGeometryChanged
			)
		);
	}) | rpl::flatten_latest(
	) | rpl::map([](QRect available) {
		return (available.width() >= st::windowMinWidth)
			&& (available.height() >= st::windowMinHeight);
	}) | rpl::distinct_until_changed(
	) | rpl::on_next([=](bool good) {
		if (good) {
			_resetScaleButton.destroy();
		} else {
			_resetScaleButton.create(this);
			_resetScaleButton->addClickHandler([] {
				cSetConfigScale(style::kScaleDefault);
				Local::writeSettings();
				Core::Restart();
			});
			_resetScaleButton->show();
			updateControlsGeometry();
		}
	}, lifetime());
}

OthersUnreadState OtherAccountsUnreadStateCurrent(
		not_null<Main::Account*> current) {
	const auto &domain = Core::App().domain();
	auto counter = 0;
	auto allMuted = true;
	for (const auto &[index, account] : domain.accounts()) {
		if (account.get() == current) {
			continue;
		} else if (const auto session = account->maybeSession()) {
			const auto &accountNotif = WhiteSettings::accountNotifications(session);
			if (accountNotif.completelyMute() || !accountNotif.includeInUnreadCounter()) {
				continue;
			}
			counter += session->data().unreadWithMentionsBadge();
			if (!session->data().unreadWithMentionsBadgeMuted()) {
				allMuted = false;
			}
		}
	}
	return {
		.count = counter,
		.allMuted = allMuted,
	};
}

rpl::producer<OthersUnreadState> OtherAccountsUnreadState(
		not_null<Main::Account*> current) {
	return rpl::single(rpl::empty) | rpl::then(
		Core::App().unreadBadgeChanges()
	) | rpl::map([=] {
		return OtherAccountsUnreadStateCurrent(current);
	});
}

base::EventFilterResult MainMenu::redirectToInnerChecked(not_null<QEvent*> e) {
	if (_insideEventRedirect) {
		return base::EventFilterResult::Continue;
	}
	const auto weak = base::make_weak(this);
	_insideEventRedirect = true;
	QGuiApplication::sendEvent(_inner, e);
	if (weak) {
		_insideEventRedirect = false;
	}
	return base::EventFilterResult::Cancel;
}

void MainMenu::setupSwipe() {
	const auto outer = _controller->widget()->body();
	base::install_event_filter(this, outer, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::TouchBegin
			|| type == QEvent::TouchUpdate
			|| type == QEvent::TouchEnd
			|| type == QEvent::TouchCancel) {
			return redirectToInnerChecked(e);
		} else if (type == QEvent::Wheel) {
			const auto w = static_cast<QWheelEvent*>(e.get());
			const auto d = Ui::ScrollDeltaF(w);
			if (std::abs(d.x()) > std::abs(d.y())) {
				return redirectToInnerChecked(e);
			}
		}
		return base::EventFilterResult::Continue;
	});
	const auto handles = outer->testAttribute(Qt::WA_AcceptTouchEvents);
	if (!handles) {
		outer->setAttribute(Qt::WA_AcceptTouchEvents);
		lifetime().add([=] {
			outer->setAttribute(Qt::WA_AcceptTouchEvents, false);
		});
	}

	auto update = [=](Ui::Controls::SwipeContextData data) {
		if (data.translation < 0) {
			if (!_swipeBackData.callback) {
				_swipeBackData = Ui::Controls::SetupSwipeBack(
					this,
					[=]() -> std::pair<QColor, QColor> {
						return {
							st::historyForwardChooseBg->c,
							st::historyForwardChooseFg->c,
						};
					});
			}
			_swipeBackData.callback(data);
			return;
		} else if (_swipeBackData.lifetime) {
			_swipeBackData = {};
		}
	};

	auto init = [=](Ui::Controls::SwipeHandlerInitData data) {
		if (data.direction != Qt::LeftToRight) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		if (_emojiStatusPanel && _emojiStatusPanel->hasFocus()) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		return Ui::Controls::DefaultSwipeBackHandlerFinishData([=] {
			closeLayer();
		});
	};

	Ui::Controls::SetupSwipeHandler({
		.widget = _inner,
		.scroll = _scroll.data(),
		.update = std::move(update),
		.init = std::move(init),
	});
}

void MainMenu::updateFooterLayout() {
	const auto telegramTop = _footer->height()
		- st::mainMenuTelegramBottom
		- _telegram->height();
	_telegram->moveToLeft(st::mainMenuFooterLeft, telegramTop);
	const auto betaTop = telegramTop
		+ (_telegram->height() - _betaBadge->height()) / 2;
	_betaBadge->moveToLeft(
		st::mainMenuFooterLeft + _telegram->width() + st::mainMenuBetaSkip,
		betaTop);
	_version->moveToLeft(
		st::mainMenuFooterLeft,
		_footer->height() - st::mainMenuVersionBottom - _version->height());
}

void MainMenu::setupFooterBetaBadge() {
	const auto apply = [=](const QString &text) {
		_betaBadge->setText(text);
		_betaBadge->resizeToNaturalWidth(st::mainMenuWidth);
		updateFooterLayout();
	};
	apply(Whitegram::Backend::BetaBadgeText());
	Whitegram::Backend::betaBadgeTextValue(
	) | rpl::on_next([=](const QString &text) {
		apply(text);
	}, lifetime());
	Whitegram::Backend::FetchClientInfo();
}

} // namespace Window
