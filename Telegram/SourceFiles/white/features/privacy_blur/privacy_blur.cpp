// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/privacy_blur/privacy_blur.h"

#include "calls/calls_instance.h"
#include "calls/group/calls_group_call.h"
#include "core/application.h"
#include "ui/abstract_button.h"
#include "ui/rp_widget.h"
#include "white/features/eye_background/eye_background.h"
#include "white/features/glass_effect/glass_effect.h"
#include "white/white_settings.h"

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QPainter>
#include <QtGui/QPaintEngine>
#include <QtWidgets/QApplication>
#include <QtWidgets/QGraphicsEffect>

#ifdef Q_OS_WIN
#include <windows.h>
#endif // Q_OS_WIN

namespace WhiteFeatures::PrivacyBlur {
namespace {

// One pixel of the reduced copy per kCell x kCell logical pixels: text is gone.
constexpr auto kCell = 8;
// Bilinear upscale reads the next cell, so partial repaints keep two cells around.
constexpr auto kMargin = 2 * kCell;

// The blurred copy is painted at 1 / kStep of the size, then halved: cheaper than full size.
constexpr auto kStep = kCell / 2;
// The sharp copy follows at most ~40 fps: the eye alone asks for 120+ small repaints a second.
constexpr auto kOverlayFrame = crl::time(25);

// While set, effects paint their widget plain: the overlay takes the sharp copy.
auto SharpPass = false;
// Our own render() calls: their paint events are not screen changes.
auto InnerRender = false;

enum class Children {
	Auto,
	Sharp,
	Blurred,
};

// Widgets that carry our effect right now.
[[nodiscard]] std::vector<QPointer<QWidget>> &Blurred() {
	static auto result = std::vector<QPointer<QWidget>>();
	return result;
}

void Forget(not_null<QWidget*> widget) {
	auto &list = Blurred();
	list.erase(ranges::remove_if(list, [&](const QPointer<QWidget> &w) {
		return !w || w.data() == widget.get();
	}), end(list));
}

[[nodiscard]] bool CaptureOnly() {
	return WhiteSettings::getInstance().privacyBlurCaptureOnly();
}

// The desktop shows through: an opaque copy of only the private parts would be patches.
[[nodiscard]] bool GlassWithoutEye() {
	return (GlassEffect::BackgroundOpacity() < 1.)
		&& !EyeBackground::Enabled();
}

// Sharp copy of the private areas in a window hidden from capture, above the blurred window.
class Overlay final : public QWidget {
public:
	explicit Overlay(not_null<QWidget*> window);

	[[nodiscard]] not_null<QWidget*> target() const {
		return _window;
	}
	[[nodiscard]] bool covers(const QRegion &region) const {
		return _mask.intersects(region);
	}
	void invalidate(const QRegion &region);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	void schedule();
	void flush();
	[[nodiscard]] QRegion collectMask() const;
	[[nodiscard]] bool excluded();
	[[nodiscard]] bool showExcluded();

	const not_null<QWidget*> _window;
	QImage _cache;
	QRegion _dirty;
	QRegion _mask;
	crl::time _flushedAt = 0;
	bool _scheduled = false;
	bool _failed = false;

};

[[nodiscard]] std::vector<QPointer<Overlay>> &Overlays() {
	static auto result = std::vector<QPointer<Overlay>>();
	return result;
}

[[nodiscard]] Overlay *FindOverlay(not_null<QWidget*> window) {
	for (const auto &overlay : Overlays()) {
		if (overlay && overlay->target() == window) {
			return overlay.data();
		}
	}
	return nullptr;
}

// Every repaint inside a window with an overlay refreshes the sharp copy there.
class PaintWatcher final : public QObject {
public:
	using QObject::QObject;

protected:
	bool eventFilter(QObject *o, QEvent *e) override {
		if (e->type() != QEvent::Paint
			|| SharpPass
			|| InnerRender
			|| !o->isWidgetType()) {
			return false;
		}
		const auto widget = static_cast<QWidget*>(o);
		const auto window = widget->window();
		if (const auto overlay = FindOverlay(window)) {
			const auto region = static_cast<QPaintEvent*>(e)->region();
			const auto mapped = (widget == window)
				? region
				: region.translated(widget->mapTo(window, QPoint()));
			// Blurred widgets report their own repaints, see Effect::draw.
			if (overlay->covers(mapped)) {
				overlay->invalidate(mapped);
			}
		}
		return false;
	}

};

void EnsureOverlay(not_null<QWidget*> window) {
	static auto watcher = QPointer<PaintWatcher>();
	if (!watcher) {
		watcher = new PaintWatcher(qApp);
		qApp->installEventFilter(watcher);
	}
	if (FindOverlay(window)) {
		return;
	}
	auto &list = Overlays();
	list.erase(ranges::remove_if(list, [](const QPointer<Overlay> &o) {
		return !o;
	}), end(list));
	const auto overlay = new Overlay(window);
	list.push_back(overlay);
	overlay->invalidate(QRegion(window->rect()));
}

Overlay::Overlay(not_null<QWidget*> window)
: QWidget(
	window,
	Qt::Tool
		| Qt::FramelessWindowHint
		| Qt::NoDropShadowWindowHint
		| Qt::WindowDoesNotAcceptFocus
		| Qt::WindowTransparentForInput)
, _window(window) {
	setAttribute(Qt::WA_ShowWithoutActivating);
	// Opaque on purpose: a per-pixel translucent copy loses its mask and shows the blur.
	setAttribute(Qt::WA_OpaquePaintEvent);
	setAttribute(Qt::WA_NoSystemBackground);
	window->installEventFilter(this);
}

void Overlay::invalidate(const QRegion &region) {
	if (_failed) {
		return;
	}
	_dirty += region;
	schedule();
}

void Overlay::schedule() {
	if (_scheduled) {
		return;
	}
	_scheduled = true;
	const auto wait = _flushedAt + kOverlayFrame - crl::now();
	QTimer::singleShot(int(std::max(wait, crl::time(0))), this, [=] {
		_scheduled = false;
		flush();
	});
}

bool Overlay::eventFilter(QObject *o, QEvent *e) {
	if (o == _window.get()) {
		switch (e->type()) {
		case QEvent::Move:
			if (!isHidden()) {
				setGeometry(_window->geometry());
			}
			break;
		case QEvent::Hide:
			hide();
			break;
		case QEvent::Resize:
		case QEvent::Show:
		case QEvent::WindowStateChange:
			invalidate(QRegion(_window->rect()));
			break;
		default:
			break;
		}
	}
	return QWidget::eventFilter(o, e);
}

QRegion Overlay::collectMask() const {
	auto result = QRegion();
	for (const auto &widget : Blurred()) {
		if (!widget || widget->window() != _window || !widget->isVisible()) {
			continue;
		}
		result += widget->visibleRegion().translated(
			widget->mapTo(_window.get(), QPoint()));
	}
	return result & _window->rect();
}

void Overlay::flush() {
	_flushedAt = crl::now();
	const auto shown = (CaptureOnly()
		&& _window->isVisible()
		&& !_window->isMinimized())
		? collectMask()
		: QRegion();
	// Glass turns frosted under a whole-window copy while private parts are shown.
	const auto mask = (!shown.isEmpty() && GlassWithoutEye())
		? QRegion(_window->rect())
		: shown;
	if (mask.isEmpty() || _failed) {
		_dirty = QRegion();
		_mask = QRegion();
		hide();
		return;
	}
	const auto ratio = _window->devicePixelRatioF();
	const auto size = _window->size() * ratio;
	if (_cache.size() != size || _cache.devicePixelRatio() != ratio) {
		_cache = QImage(size, QImage::Format_ARGB32_Premultiplied);
		_cache.setDevicePixelRatio(ratio);
		_cache.fill(st::windowBg->c);
		_dirty = QRegion(_window->rect());
	}
	// Parts that just joined the mask were not kept up to date.
	const auto region = (_dirty + (mask - _mask)) & mask;
	_dirty = QRegion();
	if (!region.isEmpty()) {
		{
			auto p = QPainter(&_cache);
			p.setClipRegion(region);
			p.fillRect(region.boundingRect(), st::windowBg);
		}
		SharpPass = true;
		_window->render(&_cache, region.boundingRect().topLeft(), region);
		SharpPass = false;
	}
	if (geometry() != _window->geometry()) {
		setGeometry(_window->geometry());
	}
	if (_mask != mask) {
		_mask = mask;
		setMask(mask);
	}
	if (isHidden()) {
		if (!showExcluded()) {
			_failed = true;
			hide();
			LOG(("Privacy Blur: overlay can't be hidden from capture, "
				"blur stays visible on screen."));
		}
	} else if (!region.isEmpty()) {
		update(region);
	}
}

bool Overlay::excluded() {
#ifdef Q_OS_WIN
	const auto handle = reinterpret_cast<HWND>(winId());
	auto affinity = DWORD();
	return handle
		&& GetWindowDisplayAffinity(handle, &affinity)
		&& affinity == WDA_EXCLUDEFROMCAPTURE;
#else // Q_OS_WIN
	return false;
#endif // Q_OS_WIN
}

bool Overlay::showExcluded() {
#ifdef Q_OS_WIN
	// Invisible until Windows confirms capture can't see it: no sharp frame leaks.
	setWindowOpacity(0.);
	show();
	if (!excluded()) {
		SetWindowDisplayAffinity(
			reinterpret_cast<HWND>(winId()),
			WDA_EXCLUDEFROMCAPTURE);
	}
	if (!excluded()) {
		return false;
	}
	setWindowOpacity(1.);
	return true;
#else // Q_OS_WIN
	return false;
#endif // Q_OS_WIN
}

void Overlay::paintEvent(QPaintEvent *e) {
	if (!excluded()) {
		// Capture could see this window: draw nothing sharp.
		return;
	}
	auto p = QPainter(this);
	p.setClipRegion(e->region());
	p.drawImage(0, 0, _cache);
}

[[nodiscard]] int AlignDown(int value) {
	return (value >= 0)
		? (value / kCell) * kCell
		: -((-value + kCell - 1) / kCell) * kCell;
}

// The cell grid is fixed in widget coordinates, so partial repaints match.
[[nodiscard]] QRect Aligned(QRect rect) {
	const auto left = AlignDown(rect.x() - kMargin);
	const auto top = AlignDown(rect.y() - kMargin);
	const auto right = AlignDown(
		rect.x() + rect.width() + kMargin + kCell - 1);
	const auto bottom = AlignDown(
		rect.y() + rect.height() + kMargin + kCell - 1);
	return QRect(left, top, right - left, bottom - top);
}

[[nodiscard]] bool KeepSharp(not_null<QWidget*> child) {
	if (dynamic_cast<Ui::AbstractButton*>(child.get())) {
		return true;
	}
	for (const auto inner : child->children()) {
		if (dynamic_cast<Ui::AbstractButton*>(inner)) {
			return true;
		}
	}
	return false;
}

// Fills cells outside `inside` from the nearest inner one, so the upscale doesn't fade at the edges.
void Extend(QImage &small, QRect inside) {
	inside &= small.rect();
	if (inside.isEmpty() || inside == small.rect()) {
		return;
	}
	const auto c0 = inside.x();
	const auto c1 = inside.x() + inside.width() - 1;
	const auto r0 = inside.y();
	const auto r1 = inside.y() + inside.height() - 1;
	for (auto row = 0; row != small.height(); ++row) {
		const auto from = reinterpret_cast<const uint32*>(
			small.constScanLine(std::clamp(row, r0, r1)));
		auto line = reinterpret_cast<uint32*>(small.scanLine(row));
		for (auto col = 0; col != small.width(); ++col) {
			if (row < r0 || row > r1 || col < c0 || col > c1) {
				line[col] = from[std::clamp(col, c0, c1)];
			}
		}
	}
}

class Effect final : public QGraphicsEffect {
public:
	Effect(not_null<QWidget*> widget, Children children)
	: _widget(widget)
	, _children(children) {
	}

protected:
	void draw(QPainter *p) override;

private:
	[[nodiscard]] QRect dirtyRect(QPainter *p) const;
	[[nodiscard]] bool keepSharp(not_null<QWidget*> child) const;
	[[nodiscard]] QImage image(QSize size, double ratio) const;
	[[nodiscard]] QImage blurred(QRect area) const;
	void drawSharp(QPainter *p, QRect dirty);

	const not_null<QWidget*> _widget;
	const Children _children = Children::Auto;

};

QRect Effect::dirtyRect(QPainter *p) const {
	const auto bounds = _widget->rect();
	if (const auto engine = p->paintEngine()) {
		const auto clip = engine->systemClip();
		if (!clip.isEmpty()) {
			const auto local = p->deviceTransform().inverted().mapRect(
				clip.boundingRect()) & bounds;
			if (!local.isEmpty()) {
				return local;
			}
		}
	}
	// No clip known: the whole visible part, a tall chat is never fully rendered.
	return _widget->visibleRegion().boundingRect() & bounds;
}

bool Effect::keepSharp(not_null<QWidget*> child) const {
	return (_children == Children::Sharp)
		|| (_children == Children::Auto && KeepSharp(child));
}

QImage Effect::image(QSize size, double ratio) const {
	auto result = QImage(size, QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(ratio);
	result.fill(Qt::transparent);
	return result;
}

void Effect::drawSharp(QPainter *p, QRect dirty) {
	// drawSource() would open a second painter on the overlay image and paint nothing.
	const auto device = p->device();
	const auto ratio = device ? device->devicePixelRatio() : 1.;
	auto sharp = image(dirty.size() * ratio, ratio);
	_widget->render(&sharp, QPoint(), QRegion(dirty));
	p->drawImage(dirty.topLeft(), sharp);
}

// One pixel per kCell x kCell: painted at 1 / kStep, then halved smoothly. Never at full size, so no glyph is ever readable.
QImage Effect::blurred(QRect area) const {
	const auto source = area & _widget->rect();
	auto quarter = image(area.size() / kStep, 1.);
	if (!source.isEmpty()) {
		auto q = QPainter(&quarter);
		q.setRenderHint(QPainter::SmoothPixmapTransform);
		q.scale(1. / kStep, 1. / kStep);
		const auto was = std::exchange(InnerRender, true);
		// Inside draw() Qt skips the effect, so render() gives the plain paint.
		_widget->render(
			&q,
			source.topLeft() - area.topLeft(),
			QRegion(source),
			QWidget::RenderFlags());
		for (const auto child : _widget->children()) {
			const auto widget = qobject_cast<QWidget*>(child);
			if (!widget
				|| widget->isWindow()
				|| widget->isHidden()
				|| keepSharp(widget)) {
				continue;
			}
			const auto part = source & widget->geometry();
			if (!part.isEmpty()) {
				widget->render(
					&q,
					part.topLeft() - area.topLeft(),
					QRegion(part.translated(-widget->pos())),
					QWidget::DrawChildren);
			}
		}
		InnerRender = was;
	}
	auto result = quarter.scaled(
		area.size() / kCell,
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation);
	const auto left = (source.x() - area.x()) / kCell;
	const auto top = (source.y() - area.y()) / kCell;
	Extend(result, QRect(
		left,
		top,
		(source.x() + source.width() - area.x() + kCell - 1) / kCell - left,
		(source.y() + source.height() - area.y() + kCell - 1) / kCell - top));
	return result;
}

void Effect::draw(QPainter *p) {
	const auto dirty = dirtyRect(p);
	if (dirty.isEmpty()) {
		return;
	} else if (SharpPass) {
		drawSharp(p, dirty);
		return;
	} else if (CaptureOnly()) {
		const auto window = _widget->window();
		EnsureOverlay(window);
		if (const auto overlay = FindOverlay(window)) {
			overlay->invalidate(QRegion(
				dirty.translated(_widget->mapTo(window, QPoint()))));
		}
	}
	const auto bounds = _widget->rect();
	const auto area = Aligned(dirty);
	const auto small = blurred(area);

	p->save();
	p->setClipRect(bounds, Qt::IntersectClip);
	p->setRenderHint(QPainter::SmoothPixmapTransform);
	p->drawImage(QRectF(area), small, QRectF(QPointF(), small.size()));

	// Buttons stay sharp and live.
	const auto device = p->device();
	const auto ratio = device ? device->devicePixelRatio() : 1.;
	for (const auto child : _widget->children()) {
		const auto widget = qobject_cast<QWidget*>(child);
		if (!widget
			|| widget->isWindow()
			|| widget->isHidden()
			|| !keepSharp(widget)) {
			continue;
		}
		const auto part = dirty & widget->geometry();
		if (part.isEmpty()) {
			continue;
		}
		auto sharp = image(part.size() * ratio, ratio);
		const auto was = std::exchange(InnerRender, true);
		widget->render(
			&sharp,
			QPoint(),
			QRegion(part.translated(-widget->pos())),
			QWidget::DrawChildren);
		InnerRender = was;
		p->drawImage(part.topLeft(), sharp);
	}
	p->restore();
}

[[nodiscard]] rpl::producer<bool> SharingScreenValue() {
	return Core::App().calls().currentGroupCallValue(
	) | rpl::map([](Calls::GroupCall *call) -> rpl::producer<bool> {
		if (!call) {
			return rpl::single(false);
		}
		return call->isSharingScreenValue();
	}) | rpl::flatten_latest();
}

[[nodiscard]] rpl::producer<bool> ActiveValue(Part part) {
	const auto &settings = WhiteSettings::getInstance();
	return rpl::combine(
		settings.privacyBlurValue(),
		settings.privacyBlurPartsValue(),
		settings.privacyBlurOnShareValue(),
		SharingScreenValue()
	) | rpl::map([=](bool on, int parts, bool onShare, bool sharing) {
		return (on || (onShare && sharing)) && (parts & int(part)) != 0;
	}) | rpl::distinct_until_changed();
}

} // namespace

bool PartEnabled(Part part) {
	return (WhiteSettings::getInstance().privacyBlurParts() & int(part)) != 0;
}

void SetPartEnabled(Part part, bool enabled) {
	auto &settings = WhiteSettings::getInstance();
	const auto parts = settings.privacyBlurParts();
	settings.setPrivacyBlurParts(enabled
		? (parts | int(part))
		: (parts & ~int(part)));
}

namespace {

void WatchWith(
		not_null<Ui::RpWidget*> widget,
		Part part,
		Children children) {
	const auto raw = widget.get();
	// While off no effect is set: painting costs exactly as before.
	ActiveValue(part) | rpl::on_next([=](bool active) {
		const auto current = raw->graphicsEffect();
		const auto ours = dynamic_cast<Effect*>(current);
		if (active && !current) {
			Blurred().push_back(raw);
			raw->setGraphicsEffect(new Effect(raw, children));
		} else if (!active && ours) {
			Forget(raw);
			raw->setGraphicsEffect(nullptr);
		}
	}, widget->lifetime());
	// Repaint so the overlay shows up or goes away at once.
	WhiteSettings::getInstance().privacyBlurCaptureOnlyValue(
	) | rpl::skip(1) | rpl::on_next([=] {
		if (dynamic_cast<Effect*>(raw->graphicsEffect())) {
			raw->update();
		}
	}, widget->lifetime());
	widget->lifetime().add([=] { Forget(raw); });
}

} // namespace

void Watch(not_null<Ui::RpWidget*> widget, Part part, bool ownOnly) {
	WatchWith(widget, part, ownOnly ? Children::Sharp : Children::Auto);
}

void WatchAll(not_null<Ui::RpWidget*> widget, Part part) {
	WatchWith(widget, part, Children::Blurred);
}

} // namespace WhiteFeatures::PrivacyBlur
