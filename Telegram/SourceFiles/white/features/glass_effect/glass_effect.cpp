// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/glass_effect/glass_effect.h"

#include "white/features/eye_background/eye_background.h"
#include "white/white_settings.h"
#include "white/ui/settings/settings_white_utils.h"
#include "base/algorithm.h"
#include "base/timer.h"
#include "core/application.h"
#include "ui/effects/animations.h"
#include "ui/image/image_prepare.h"
#include "ui/layers/box_content.h"
#include "ui/layers/layer_widget.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/style/style_core_palette.h"
#include "ui/ui_utility.h"
#include "window/main_window.h"
#include "window/window_controller.h"
#include "styles/palette.h"
#include "styles/style_layers.h"

#include <QtCore/QEvent>
#include <QtCore/QOperatingSystemVersion>
#include <QtCore/QPointer>
#include <QtCore/QSettings>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainterPath>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

#ifdef Q_OS_WIN
#include "platform/win/windows_dlls.h"
#endif // Q_OS_WIN

namespace WhiteFeatures::GlassEffect {
namespace {

// The sharp copy for capture-only privacy blur is opaque: glass stays only with the eye.
[[nodiscard]] bool GlassWanted() {
	const auto &settings = WhiteSettings::getInstance();
	return settings.glassEffect()
		&& !(settings.privacyBlur()
			&& settings.privacyBlurCaptureOnly()
			&& !settings.eyeBackground());
}

constexpr auto kCrossfadeDuration = crl::time(480);
constexpr auto kSliderApplyDelay = crl::time(30);
constexpr auto kMinAlpha = 3;
constexpr auto kLayerTintAlpha = 70;
constexpr auto kPopupTintAlpha = 30;
constexpr auto kSolidTintAlpha = 150;
constexpr auto kBlurProperty = "WhitegramGlassBlur";
constexpr auto kBackdropName = "WhitegramLayerBackdrop";

enum class Kind {
	Base,  // window, chat list, title, compose area: the slider value
	Inner, // rows drawn over an already filled panel: a light extra layer
	Hover, // hover and active rows: a bit denser than the base
	Layer, // boxes, side menu, profiles: glass over a strong blur
	Panel, // emoji panel: a glass popup over the chat, or a glass column
};

struct Entry {
	const char *name = nullptr;
	const style::color *color = nullptr;
	Kind kind = Kind::Base;
};

[[nodiscard]] const std::vector<Entry> &Entries() {
	static const auto result = std::vector<Entry>{
		{ "windowBg", &st::windowBg, Kind::Base },
		{ "dialogsBg", &st::dialogsBg, Kind::Base },
		{ "topBarBg", &st::topBarBg, Kind::Base },
		{ "titleBg", &st::titleBg, Kind::Base },
		{ "titleBgActive", &st::titleBgActive, Kind::Base },
		{ "sideBarBg", &st::sideBarBg, Kind::Base },
		{ "historyComposeAreaBg", &st::historyComposeAreaBg, Kind::Base },
		{ "historyPinnedBg", &st::historyPinnedBg, Kind::Base },
		{ "historyReplyBg", &st::historyReplyBg, Kind::Base },
		{ "mediaPlayerBg", &st::mediaPlayerBg, Kind::Base },
		{ "historyComposeButtonBg", &st::historyComposeButtonBg, Kind::Base },
		{ "titleButtonBg", &st::titleButtonBg, Kind::Base },
		{ "titleButtonBgActive", &st::titleButtonBgActive, Kind::Base },
		// The close button keeps own copies of these colors.
		{ "titleButtonCloseBg", &st::titleButtonCloseBg, Kind::Base },
		{
			"titleButtonCloseBgActive",
			&st::titleButtonCloseBgActive,
			Kind::Base,
		},
		{
			"titleButtonCloseBgOver",
			&st::titleButtonCloseBgOver,
			Kind::Hover,
		},
		{
			"titleButtonCloseBgActiveOver",
			&st::titleButtonCloseBgActiveOver,
			Kind::Hover,
		},
		{ "filterInputInactiveBg", &st::filterInputInactiveBg, Kind::Hover },
		{ "filterInputActiveBg", &st::filterInputActiveBg, Kind::Hover },
		{
			"historyComposeButtonBgOver",
			&st::historyComposeButtonBgOver,
			Kind::Hover,
		},
		{ "contactsBg", &st::contactsBg, Kind::Inner },
		{ "contactsBgOver", &st::contactsBgOver, Kind::Hover },
		{ "searchedBarBg", &st::searchedBarBg, Kind::Hover },
		{ "boxDividerBg", &st::boxDividerBg, Kind::Hover },
		{ "windowBgOver", &st::windowBgOver, Kind::Hover },
		{ "dialogsBgOver", &st::dialogsBgOver, Kind::Hover },
		{ "sideBarBgActive", &st::sideBarBgActive, Kind::Hover },
		{ "boxBg", &st::boxBg, Kind::Layer },
		{ "mainMenuBg", &st::mainMenuBg, Kind::Layer },
		{ "emojiPanBg", &st::emojiPanBg, Kind::Panel },
		{ "emojiPanCategories", &st::emojiPanCategories, Kind::Panel },
	};
	return result;
}

[[nodiscard]] bool IsMainWindow(QObject *object) {
	if (!object || !object->isWidgetType()) {
		return false;
	}
	const auto widget = static_cast<QWidget*>(object);
	return widget->isWindow()
		&& (dynamic_cast<Window::MainWindow*>(widget) != nullptr);
}

[[nodiscard]] bool IsTranslucent(not_null<QWidget*> window) {
	return window->testAttribute(Qt::WA_TranslucentBackground);
}

[[nodiscard]] float64 KindAlpha(Kind kind, float64 base, bool sidePanel) {
	switch (kind) {
	case Kind::Base: return base;
	case Kind::Inner: return base * 0.35;
	case Kind::Hover: return base + (1. - base) * 0.35;
	case Kind::Layer: return base + (1. - base) * 0.4;
	case Kind::Panel: return sidePanel ? base : (base + (1. - base) * 0.12);
	}
	return base;
}

[[nodiscard]] bool IsWindows11() {
	static const auto result
		= (QOperatingSystemVersion::current().microVersion() >= 22000);
	return result;
}

// Density of the color film over the blur, from the strength slider.
[[nodiscard]] int FilmAlpha(int strength) {
	return std::clamp(0x10 + strength * 0xD6 / 100, 0x10, 0xE6);
}

void SetBlurBehind(
		not_null<QWidget*> window,
		bool enabled,
		QColor tint,
		int strength,
		bool plain) {
	if (!window->internalWinId()) {
		return;
	}
#ifdef Q_OS_WIN
	using namespace Platform;
	const auto handle = reinterpret_cast<HWND>(window->winId());

	auto behind = DWM_BLURBEHIND();
	behind.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
	behind.fEnable = TRUE;
	behind.hRgnBlur = CreateRectRgn(0, 0, -1, -1);
	DwmEnableBlurBehindWindow(handle, &behind);
	if (behind.hRgnBlur) {
		DeleteObject(behind.hRgnBlur);
	}

	if (!Dlls::SetWindowCompositionAttribute) {
		return;
	}
	// Off at 0% and when Windows transparency is off: DWM paints it solid.
	const auto system = QSettings(
		u"HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion"
		"\\Themes\\Personalize"_q,
		QSettings::NativeFormat);
	if (strength <= 0
		|| system.value(u"EnableTransparency"_q, 1).toInt() == 0) {
		enabled = false;
	}
	// Acrylic stutters on Windows 10; plain blur on 11 is the user's choice.
	const auto acrylic = IsWindows11() && !plain;
	const auto alpha = FilmAlpha(strength);
	const auto gradient = DWORD((alpha << 24)
		| (tint.blue() << 16)
		| (tint.green() << 8)
		| tint.red());
	const auto key = enabled
		? (qint64(gradient) | (qint64(acrylic ? 1 : 0) << 32))
		: qint64(-1);
	if (window->property(kBlurProperty).toLongLong() == key) {
		return;
	}
	window->setProperty(kBlurProperty, key);

	enum AccentState : int {
		AccentDisabled = 0,
		AccentBlurBehind = 3,
		AccentAcrylicBlurBehind = 4,
	};
	struct AccentPolicy {
		int state = 0;
		int flags = 0;
		DWORD gradientColor = 0;
		int animationId = 0;
	};
	auto policy = AccentPolicy();
	if (enabled) {
		policy.state = acrylic ? AccentAcrylicBlurBehind : AccentBlurBehind;
		// WHY: Windows 11 paints plain blur black with the color flag set.
		policy.flags = (acrylic || !IsWindows11()) ? 2 : 0;
		policy.gradientColor = gradient;
	}
	auto data = Dlls::WINDOWCOMPOSITIONATTRIBDATA{
		Dlls::WINDOWCOMPOSITIONATTRIB::WCA_ACCENT_POLICY,
		&policy,
		sizeof(policy),
	};
	Dlls::SetWindowCompositionAttribute(handle, &data);
#endif // Q_OS_WIN
}

// Fades the pre-switch snapshot out over the restyled window.
class Crossfade final : public Ui::RpWidget {
public:
	Crossfade(QWidget *window, QPixmap snapshot)
	: RpWidget(window)
	, _snapshot(std::move(snapshot)) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
		setGeometry(window->rect());
		show();
		raise();
		_animation.start(
			[=] {
				update();
				if (!_animation.animating()) {
					deleteLater();
				}
			},
			1.,
			0.,
			kCrossfadeDuration,
			anim::easeOutCubic);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		p.setOpacity(_animation.value(0.));
		p.drawPixmap(0, 0, _snapshot);
	}

private:
	QPixmap _snapshot;
	Ui::Animations::Simple _animation;

};

class Controller final : public QObject {
public:
	Controller() {
		qApp->installEventFilter(this);
		style::PaletteChanged(
		) | rpl::filter([=] {
			return !_applyingPalette;
		}) | rpl::on_next([=] {
			// A theme or night mode switch replaced the palette.
			_captured = false;
			applyNow();
		}, _lifetime);
	}

	[[nodiscard]] float64 backgroundOpacity() const {
		return _applied ? _alpha : 1.;
	}

	[[nodiscard]] bool layerBlurActive() const {
		return _applied && WhiteSettings::getInstance().glassBlur();
	}

	void sync(bool toggle) {
		const auto enabled = GlassWanted();
		if (enabled && !allWindowsTranslucent()) {
			// Opaque native windows can't become per-pixel translucent.
			if (toggle) {
				promptRestart();
			}
			return;
		}
		if (!toggle) {
			_sliderTimer.callOnce(kSliderApplyDelay);
			return;
		}
		auto snapshots = std::vector<std::pair<QPointer<QWidget>, QPixmap>>();
		forEachWindow([&](not_null<QWidget*> window) {
			if (window->isVisible()) {
				snapshots.emplace_back(
					QPointer<QWidget>(window.get()),
					Ui::GrabWidget(window));
			}
		});
		applyNow();
		for (auto &[window, snapshot] : snapshots) {
			if (window) {
				Ui::CreateChild<Crossfade>(
					window.data(),
					std::move(snapshot));
			}
		}
	}

	void applyNow() {
		applyPalette();
		updateWindows();
	}

	void registerSidePanel(not_null<QWidget*> panel) {
		_sidePanels.emplace_back(panel.get());
		QObject::connect(panel, &QObject::destroyed, this, [=] {
			_sidePanelTimer.callOnce(0);
		});
		_sidePanelTimer.callOnce(0);
	}

protected:
	bool eventFilter(QObject *object, QEvent *event) override {
		const auto type = event->type();
		if (type == QEvent::Paint && _applied && object->isWidgetType()) {
			const auto widget = static_cast<QWidget*>(object);
			const auto paint = static_cast<QPaintEvent*>(event);
			if (IsMainWindow(object)) {
				// Layered windows let clicks through fully transparent pixels.
				paintWindow(widget, paint->rect());
			} else if (const auto layer = dynamic_cast<Ui::LayerWidget*>(
					static_cast<QWidget*>(object))) {
				// Every layer (box, profile, side menu) gets the same glass.
				auto p = QPainter(layer);
				p.setClipRegion(static_cast<QPaintEvent*>(event)->region());
				const auto radius = (layer->x() <= 0) ? 0 : st::boxRadius;
				PaintLayerBackdrop(p, layer, radius);
			} else {
				paintUnderOpaque(widget, paint->rect());
			}
			return false;
		}
		if (type == QEvent::Show
			&& _applied
			&& object->isWidgetType()
			&& dynamic_cast<Ui::BoxContent*>(static_cast<QWidget*>(object))) {
			// An opaque box would hide the layer glass drawn under it.
			static_cast<QWidget*>(object)->setAttribute(
				Qt::WA_OpaquePaintEvent,
				false);
		}
		if ((type == QEvent::Show || type == QEvent::Hide)
			&& isSidePanel(object)) {
			_sidePanelTimer.callOnce(0);
		}
		if ((type == QEvent::Show || type == QEvent::WinIdChange)
			&& IsMainWindow(object)) {
			const auto window = static_cast<QWidget*>(object);
			if (type == QEvent::WinIdChange) {
				// The new native window has no accent policy yet.
				window->setProperty(kBlurProperty, QVariant());
			} else if (GlassWanted()
				&& !paletteHoldsWritten()) {
				// The startup theme may load without a palette notification.
				_captured = false;
				applyPalette();
			}
			applyTo(window);
		}
		return false;
	}

private:
	template <typename Callback>
	void forEachWindow(Callback &&callback) {
		for (const auto widget : QApplication::topLevelWidgets()) {
			if (IsMainWindow(widget)) {
				callback(not_null<QWidget*>(widget));
			}
		}
	}

	[[nodiscard]] bool allWindowsTranslucent() {
		auto result = true;
		forEachWindow([&](not_null<QWidget*> window) {
			if (!IsTranslucent(window)) {
				result = false;
			}
		});
		return result;
	}

	void promptRestart() {
		const auto window = Core::App().activePrimaryWindow();
		const auto controller = window
			? window->sessionController()
			: nullptr;
		if (controller) {
			Settings::ShowRestartPrompt(controller);
		}
	}

	void applyTo(not_null<QWidget*> window) {
		if (!IsTranslucent(window)) {
			return;
		}
		const auto &settings = WhiteSettings::getInstance();
		const auto tint = _base.empty() ? st::windowBg->c : _base.front();
		SetBlurBehind(
			window,
			GlassWanted() && settings.glassBlur(),
			tint,
			settings.glassBlurStrength(),
			settings.glassPlainBlur());
	}

	// WHY: Qt paints no window, and so no eye, under an opaque child.
	void paintUnderOpaque(not_null<QWidget*> widget, QRect clip) {
		if (!widget->testAttribute(Qt::WA_OpaquePaintEvent)
			|| !EyeBackground::Enabled()
			|| !IsMainWindow(widget->window())) {
			return;
		}
		// A layer lies on its blurred snapshot, not on the window.
		auto parent = widget->parentWidget();
		for (; parent; parent = parent->parentWidget()) {
			if (dynamic_cast<Ui::LayerWidget*>(parent)) {
				return;
			}
		}
		auto p = QPainter(widget);
		EyeBackground::PaintBehind(p, widget, clip, true);
	}

	void paintWindow(not_null<QWidget*> window, QRect clip) {
		const auto size = window->size();
		auto p = QPainter(window);
		// The eye is opaque: it replaces the blurred desktop.
		if (!EyeBackground::Paint(p, window, size, 0, clip)) {
			p.fillRect(clip, windowFilm());
		}
	}

	[[nodiscard]] QColor windowFilm() const {
		const auto &settings = WhiteSettings::getInstance();
		const auto strength = settings.glassBlurStrength();
		if (!IsWindows11()
			|| !settings.glassBlur()
			|| !settings.glassPlainBlur()
			|| strength <= 0) {
			return QColor(0, 0, 0, 1);
		}
		// Plain blur there takes no color from DWM: the film is painted here.
		auto result = _base.empty() ? st::windowBg->c : _base.front();
		result.setAlpha(FilmAlpha(strength));
		return result;
	}

	void updateWindows() {
		forEachWindow([&](not_null<QWidget*> window) {
			applyTo(window);
			window->update();
		});
	}

	void applyPalette() {
		const auto &settings = WhiteSettings::getInstance();
		const auto enabled = GlassWanted()
			&& allWindowsTranslucent();
		const auto &entries = Entries();
		const auto count = int(entries.size());
		if (!_captured) {
			_base.resize(count);
			_written.resize(count);
			for (auto i = 0; i != count; ++i) {
				const auto now = (*entries[i].color)->c;
				// WHY: a palette may still hold our own translucent value;
				// taking it as the base would multiply the alpha again.
				if (!_applied || now.rgba() != _written[i].rgba()) {
					_base[i] = now;
					if (entries[i].kind == Kind::Base) {
						// Heals a base that was saved already translucent.
						_base[i].setAlpha(255);
					}
				}
			}
			_captured = true;
		}
		if (!enabled && !_applied) {
			return;
		}
		_alpha = settings.glassOpacity() / 100.;
		_applyingPalette = true;
		for (auto i = 0; i != count; ++i) {
			auto color = _base[i];
			if (enabled && color.alpha() > 0) {
				// At least kMinAlpha: Windows passes clicks through alpha 0.
				const auto scaled = int(base::SafeRound(color.alpha()
					* KindAlpha(entries[i].kind, _alpha, _sidePanelShown)));
				color = QColor(
					color.red(),
					color.green(),
					color.blue(),
					std::clamp(scaled, kMinAlpha, 255));
			}
			_written[i] = color;
			style::main_palette::setColor(
				QLatin1String(entries[i].name),
				uchar(color.red()),
				uchar(color.green()),
				uchar(color.blue()),
				uchar(color.alpha()));
		}
		_applied = enabled;
		style::NotifyPaletteChanged();
		_applyingPalette = false;
	}

	[[nodiscard]] bool isSidePanel(QObject *object) const {
		for (const auto &panel : _sidePanels) {
			if (panel.data() == object) {
				return true;
			}
		}
		return false;
	}

	void refreshSidePanels() {
		_sidePanels.erase(
			ranges::remove_if(_sidePanels, [](const auto &panel) {
				return !panel;
			}),
			end(_sidePanels));
		const auto shown = ranges::any_of(_sidePanels, [](const auto &panel) {
			return panel && panel->isVisible();
		});
		if (_sidePanelShown == shown) {
			return;
		}
		// A sticker column lies on the window glass like the chat list.
		_sidePanelShown = shown;
		if (_applied) {
			applyPalette();
		}
	}

	[[nodiscard]] bool paletteHoldsWritten() const {
		const auto &entries = Entries();
		if (!_applied || _written.size() != entries.size()) {
			return false;
		}
		for (auto i = 0; i != int(entries.size()); ++i) {
			if ((*entries[i].color)->c.rgba() != _written[i].rgba()) {
				return false;
			}
		}
		return true;
	}

	std::vector<QColor> _base;
	std::vector<QColor> _written;
	float64 _alpha = 1.;
	bool _captured = false;
	bool _applied = false;
	bool _applyingPalette = false;
	base::Timer _sliderTimer = base::Timer([=] { applyNow(); });
	std::vector<QPointer<QWidget>> _sidePanels;
	bool _sidePanelShown = false;
	base::Timer _sidePanelTimer = base::Timer([=] { refreshSidePanels(); });
	rpl::lifetime _lifetime;

};

// Keeps a downscaled blurred snapshot of the window content under a layer.
class LayerBackdrop final : public QObject {
public:
	LayerBackdrop(
		not_null<QWidget*> layer,
		QWidget *host,
		QWidget *excluded,
		bool withHostPaint,
		int tintAlpha,
		bool spot = false)
	: QObject(layer.get())
	, _layer(layer)
	, _host(host)
	, _excluded(excluded)
	, _withHostPaint(withHostPaint)
	, _tintAlpha(tintAlpha)
	, _spot(spot) {
		setObjectName(QLatin1String(kBackdropName));
		layer->installEventFilter(this);
		schedule();
		if (_spot && layer->isVisible()) {
			_refreshTimer.callEach(kSpotRefresh);
		}
	}

	void paint(QPainter &p, const QRectF &shape, double radius) {
		const auto host = _host.data();
		if (!host || (_blurred.isNull() && !_tintAlpha)) {
			return;
		}
		const auto area = shape.toAlignedRect();
		const auto origin = _layer->mapTo(host, QPoint());
		p.save();
		auto path = QPainterPath();
		path.addRoundedRect(shape, radius, radius);
		p.setClipPath(path, Qt::IntersectClip);
		// WHY: a translucent snapshot must replace the sharp text, not cover it.
		p.setCompositionMode(QPainter::CompositionMode_Source);
		// Until the snapshot is grabbed the live eye fills the layer.
		if (!EyeBackground::PaintBehind(p, _layer, area)) {
			p.fillRect(area, Qt::transparent);
		}
		if (!_blurred.isNull()) {
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			p.drawImage(
				QRect(_grabbed.topLeft() - origin, _grabbed.size()),
				_blurred);
		}
		p.setCompositionMode(QPainter::CompositionMode_SourceOver);
		// Translucent rows of the layer lie on this, so text stays readable.
		auto tint = st::boxBg->c;
		tint.setAlpha(_tintAlpha);
		p.fillRect(area, tint);
		p.restore();
	}

protected:
	bool eventFilter(QObject *object, QEvent *event) override {
		const auto type = event->type();
		if (_spot
			&& (type == QEvent::Resize || type == QEvent::Move)
			&& !_blurred.isNull()
			&& !covered()) {
			_reach = kSpotReach;
			_grabTimer.callOnce(1);
		} else if (type == QEvent::Show || type == QEvent::Resize) {
			schedule();
		}
		if (_spot && type == QEvent::Show) {
			_refreshTimer.callEach(kSpotRefresh);
		} else if (_spot && type == QEvent::Hide) {
			_refreshTimer.cancel();
		}
		return false;
	}

private:
	static constexpr auto kDownscale = 4;
	static constexpr auto kMinBlurRadius = 9;
	static constexpr auto kGrabDelay = crl::time(150);
	static constexpr auto kSpotRefresh = crl::time(250);
	static constexpr auto kSpotMargin = 64;
	// A spot that opens or moves outgrows its snapshot long before the next refresh.
	static constexpr auto kSpotReach = 320;

	void schedule() {
		// A layer resizes every frame while it animates: grab once it rests.
		_grabTimer.callOnce(kGrabDelay);
	}

	[[nodiscard]] bool covered() const {
		const auto host = _host.data();
		const auto slack = kSpotMargin / 2;
		return !host || _grabbed.contains(QRect(
			_layer->mapTo(host, QPoint()),
			_layer->size()
		).marginsAdded({ slack, slack, slack, slack }).intersected(host->rect()));
	}

	void grab() {
		const auto host = _host.data();
		const auto reach = std::exchange(_reach, kSpotMargin);
		if (!host || host->size().isEmpty()) {
			return;
		}
		const auto ratio = style::DevicePixelRatio();
		// A spot keeps only its own surroundings, wide enough for the blur radius.
		const auto margin = QMargins(reach, reach, reach, reach);
		const auto area = _spot
			? QRect(_layer->mapTo(host, QPoint()), _layer->size()).marginsAdded(
				margin).intersected(host->rect())
			: host->rect();
		if (area.isEmpty()) {
			return;
		}
		auto full = QImage(
			area.size() * ratio,
			QImage::Format_ARGB32_Premultiplied);
		full.setDevicePixelRatio(ratio);
		full.fill(Qt::transparent);
		{
			auto p = QPainter(&full);
			// The window paints the eye: a child render lacks it.
			p.translate(-area.topLeft());
			EyeBackground::PaintBehind(p, host, area);
			p.translate(area.topLeft());
			if (_withHostPaint) {
				// The chat wallpaper is painted by the host itself.
				host->render(&p, QPoint(), QRegion(area), {});
			}
			for (const auto child : host->children()) {
				const auto widget = qobject_cast<QWidget*>(child);
				if (!widget
					|| widget == _excluded.data()
					|| widget->isWindow()
					|| widget->isHidden()) {
					continue;
				}
				const auto part = area.translated(-widget->pos()).intersected(
					widget->rect());
				if (part.isEmpty()) {
					continue;
				}
				widget->render(
					&p,
					part.topLeft() + widget->pos() - area.topLeft(),
					QRegion(part),
					QWidget::DrawChildren);
			}
		}
		auto small = full.scaled(
			full.size() / (ratio * kDownscale),
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
		small.setDevicePixelRatio(1.);
		const auto strength = WhiteSettings::getInstance().glassBlurStrength();
		_blurred = Images::BlurLargeImage(
			std::move(small),
			kMinBlurRadius + strength / 6);
		_grabbed = area;
	}

	const not_null<QWidget*> _layer;
	const QPointer<QWidget> _host;
	const QPointer<QWidget> _excluded;
	const bool _withHostPaint = false;
	const int _tintAlpha = 0;
	const bool _spot = false;
	QImage _blurred;
	QRect _grabbed;
	int _reach = kSpotMargin;
	base::Timer _grabTimer = base::Timer([=] {
		grab();
		_layer->update();
	});
	base::Timer _refreshTimer = base::Timer([=] {
		grab();
		_layer->update();
	});

};

// Without blur a dense film replaces the content under a layer.
void PaintSolidBackdrop(
		QPainter &p,
		not_null<QWidget*> widget,
		QRect area,
		int radius) {
	auto tint = st::boxBg->c;
	tint.setAlpha(kSolidTintAlpha);
	auto hq = PainterHighQualityEnabler(p);
	p.save();
	auto path = QPainterPath();
	path.addRoundedRect(QRectF(area), radius, radius);
	p.setClipPath(path, Qt::IntersectClip);
	p.setCompositionMode(QPainter::CompositionMode_Source);
	// The film lies over the eye where it replaces the desktop.
	if (EyeBackground::PaintBehind(p, widget, area)) {
		p.setCompositionMode(QPainter::CompositionMode_SourceOver);
	}
	p.fillRect(area, tint);
	p.restore();
}

Controller *Instance() {
	static auto instance = (Controller*)nullptr;
	if (!instance && qApp) {
		instance = new Controller();
		instance->setParent(qApp);
	}
	return instance;
}

} // namespace

bool CreateTranslucent() {
	// Windows 10 can't hide a DirectComposition (glass) window from capture.
	static const auto streamerOnWindows10 = WhiteSettings::getInstance()
		.streamerMode()
		&& (QOperatingSystemVersion::current().microVersion() < 22000);
	return WhiteSettings::getInstance().glassEffect() && !streamerOnWindows10;
}

double BackgroundOpacity() {
	const auto instance = Instance();
	return instance ? instance->backgroundOpacity() : 1.;
}

void PaintLayerBackdrop(QPainter &p, QWidget *layer, int radius) {
	const auto instance = Instance();
	if (!layer || !instance || instance->backgroundOpacity() >= 1.) {
		return;
	} else if (!instance->layerBlurActive()) {
		PaintSolidBackdrop(p, layer, layer->rect(), radius);
		return;
	}
	const auto found = layer->findChild<QObject*>(
		QLatin1String(kBackdropName),
		Qt::FindDirectChildrenOnly);
	const auto stack = layer->parentWidget();
	const auto backdrop = found
		? static_cast<LayerBackdrop*>(found)
		: new LayerBackdrop(
			layer,
			stack ? stack->parentWidget() : nullptr,
			stack,
			false,
			kLayerTintAlpha);
	backdrop->paint(p, layer->rect(), radius);
}

void PaintPopupBackdrop(
		QPainter &p,
		QWidget *popup,
		QRect area,
		int radius) {
	const auto instance = Instance();
	if (!popup || !instance || instance->backgroundOpacity() >= 1.) {
		return;
	} else if (!instance->layerBlurActive()) {
		PaintSolidBackdrop(p, popup, area, radius);
		return;
	}
	const auto found = popup->findChild<QObject*>(
		QLatin1String(kBackdropName),
		Qt::FindDirectChildrenOnly);
	const auto backdrop = found
		? static_cast<LayerBackdrop*>(found)
		: new LayerBackdrop(
			popup,
			popup->parentWidget(),
			popup,
			true,
			kPopupTintAlpha);
	backdrop->paint(p, area, radius);
}

void PaintSpotBackdrop(
		QPainter &p,
		QWidget *widget,
		const QRectF &area,
		double radius) {
	if (!widget || !widget->parentWidget()) {
		return;
	}
	const auto found = widget->findChild<QObject*>(
		QLatin1String(kBackdropName),
		Qt::FindDirectChildrenOnly);
	const auto backdrop = found
		? static_cast<LayerBackdrop*>(found)
		: new LayerBackdrop(
			widget,
			widget->parentWidget(),
			widget,
			true,
			0,
			true);
	backdrop->paint(p, area, radius);
}

void DropSpotBackdrop(QWidget *widget) {
	if (widget) {
		delete widget->findChild<QObject*>(
			QLatin1String(kBackdropName),
			Qt::FindDirectChildrenOnly);
	}
}

void RegisterSidePanel(QWidget *panel) {
	if (!panel) {
		return;
	} else if (const auto instance = Instance()) {
		instance->registerSidePanel(panel);
	}
}

void init() {
	if (CreateTranslucent()) {
		// WHY: Qt scrolls by shifting already painted pixels, which keeps
		// stale translucent rows and garbage; Qt reads this once on first use.
		qputenv("QT_NO_FAST_SCROLL", "1");
		qputenv("QT_NO_FAST_MOVE", "1");
	}
	if (const auto instance = Instance()) {
		instance->applyNow();
	}
}

void sync(bool toggle) {
	if (const auto instance = Instance()) {
		instance->sync(toggle);
	}
}

} // namespace AyuFeatures::GlassEffect
