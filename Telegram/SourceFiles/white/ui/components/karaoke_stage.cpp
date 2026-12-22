/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/ui/components/karaoke_stage.h"

#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "white/ui/components/karaoke_controls.h"
#include "white/ui/components/lyrics_window.h"

#include "styles/style_basic.h"
#include "styles/style_widgets.h"

#include <QtGui/QScreen>
#include <QtWidgets/QApplication>

#include <array>
#include <cmath>
#include <limits>

namespace WhiteUi {
namespace {

using namespace ::Whitegram::Music;

constexpr auto kEdgeLeft = kKaraokeEdgeLeft;
constexpr auto kEdgeTop = kKaraokeEdgeTop;
constexpr auto kEdgeRight = kKaraokeEdgeRight;
constexpr auto kEdgeBottom = kKaraokeEdgeBottom;
constexpr auto kAllEdges = std::array{
	kEdgeLeft | kEdgeTop,
	kEdgeRight | kEdgeTop,
	kEdgeLeft | kEdgeBottom,
	kEdgeRight | kEdgeBottom,
	kEdgeLeft,
	kEdgeTop,
	kEdgeRight,
	kEdgeBottom,
};
constexpr auto kUndoLimit = 50;
constexpr auto kNudgeMergeMs = crl::time(1000);
constexpr auto kCanvasMargin = 18;
constexpr auto kCanvasRadius = 18;
constexpr auto kShadowSteps = 16;

[[nodiscard]] QString Utf(const char *text) {
	return QString::fromUtf8(text);
}

// The rest keep the proportions of their design.
[[nodiscard]] bool FreeForm(KaraokeElement part) {
	return (part == KaraokeElement::NowCard)
		|| (part == KaraokeElement::Lyrics)
		|| (part == KaraokeElement::StatusBar)
		|| (part == KaraokeElement::Flower)
		|| (part == KaraokeElement::Heartline)
		|| (part == KaraokeElement::ProgressLine);
}

[[nodiscard]] QRectF DefaultPlace(KaraokeElement part) {
	if (int(part) < 4) {
		const auto place = KaraokeCardPlaces(KaraokeStyle())[int(part)];
		return QRectF(
			place.x() / 1920.,
			place.y() / 1080.,
			place.width() / 1920.,
			place.height() / 1080.);
	}
	return QRectF(0.6, 0.02, 0.1, 0.04);
}

[[nodiscard]] QRectF HandleRect(const QRectF &rect, int edges, double size) {
	const auto x = (edges & kEdgeLeft)
		? rect.left()
		: (edges & kEdgeRight)
		? rect.right()
		: rect.center().x();
	const auto y = (edges & kEdgeTop)
		? rect.top()
		: (edges & kEdgeBottom)
		? rect.bottom()
		: rect.center().y();
	return QRectF(x - size / 2., y - size / 2., size, size);
}

[[nodiscard]] bool IsCorner(int edges) {
	return (edges & (kEdgeLeft | kEdgeRight))
		&& (edges & (kEdgeTop | kEdgeBottom));
}

[[nodiscard]] Qt::CursorShape CursorFor(int edges) {
	switch (edges) {
	case kEdgeLeft | kEdgeTop:
	case kEdgeRight | kEdgeBottom: return Qt::SizeFDiagCursor;
	case kEdgeRight | kEdgeTop:
	case kEdgeLeft | kEdgeBottom: return Qt::SizeBDiagCursor;
	case kEdgeLeft:
	case kEdgeRight: return Qt::SizeHorCursor;
	case kEdgeTop:
	case kEdgeBottom: return Qt::SizeVerCursor;
	}
	return Qt::SizeAllCursor;
}

// True for a letter key whatever keyboard layout is active.
[[nodiscard]] bool LatinKey(not_null<QKeyEvent*> e, Qt::Key key) {
#ifdef Q_OS_WIN
	// A Cyrillic layout reports its own letter, the virtual key stays Latin.
	if (e->nativeVirtualKey() == quint32(key)) {
		return true;
	}
#endif // Q_OS_WIN
	return (e->key() == key);
}

} // namespace

QString KaraokePartName(KaraokeElement part) {
	switch (part) {
	case KaraokeElement::NowCard: return Utf("Сейчас играет");
	case KaraokeElement::PlayerCard: return Utf("Плеер");
	case KaraokeElement::LeftWidget: return Utf("Виджет 1");
	case KaraokeElement::RightWidget: return Utf("Виджет 2");
	case KaraokeElement::Lyrics: return Utf("Текст песни");
	case KaraokeElement::Island: return Utf("Островок");
	case KaraokeElement::StatusBar: return Utf("Строка состояния");
	case KaraokeElement::Toast: return Utf("Уведомления");
	case KaraokeElement::Weather: return Utf("Погода");
	case KaraokeElement::Flower: return Utf("Цветок или девочка");
	case KaraokeElement::PulseStrip: return Utf("Полоска пульса");
	case KaraokeElement::FactCard: return Utf("Карточка факта");
	case KaraokeElement::TrackBar: return Utf("Плашка трека");
	case KaraokeElement::Heartline: return Utf("Кардиограмма");
	case KaraokeElement::ProgressLine: return Utf("Линия прогресса");
	}
	return QString();
}

void SetKaraokePartShown(KaraokeStyle &style, KaraokeElement part, bool shown) {
	SetElementOn(style, part, shown);
	if (shown && !ElementShown(style, part)) {
		style.elements[int(part)].rect = DefaultPlace(part);
	}
}

KaraokeEdits::~KaraokeEdits() {
	cancel();
}

void KaraokeEdits::preview(const Change &change) {
	if (!_base) {
		_base = ::Whitegram::Music::Style();
	}
	auto look = *_base;
	change(look);
	PreviewStyle(std::move(look));
}

void KaraokeEdits::commit(const Change &change, bool merge) {
	const auto was = _base ? *_base : ::Whitegram::Music::Style();
	_base = std::nullopt;
	auto now = was;
	change(now);
	if (now == was) {
		PreviewStyle(std::nullopt);
		return;
	}
	if (!merge || _undo.empty()) {
		_undo.push_back(was);
		if (int(_undo.size()) > kUndoLimit) {
			_undo.erase(begin(_undo));
		}
	}
	_redo.clear();
	SetStyle(now);
	_changes.fire({});
}

void KaraokeEdits::cancel() {
	if (_base) {
		_base = std::nullopt;
		PreviewStyle(std::nullopt);
	}
}

void KaraokeEdits::undo() {
	step(_undo, _redo);
}

void KaraokeEdits::redo() {
	step(_redo, _undo);
}

void KaraokeEdits::step(std::vector<Style> &from, std::vector<Style> &to) {
	if (from.empty()) {
		return;
	}
	cancel();
	to.push_back(::Whitegram::Music::Style());
	const auto look = from.back();
	from.pop_back();
	SetStyle(look);
}

KaraokeStage::KaraokeStage(QWidget *parent, not_null<KaraokeEdits*> edits)
: RpWidget(parent)
, _edits(edits)
, _demo(MakeKaraokeDemo()) {
	_canvas = Ui::CreateChild<Ui::RpWidget>(this);
	_canvas->resize(1280, 720);
	_view = Ui::CreateChild<LyricsWindow>(_canvas);
	_view->setPositionCallback([=] { return position(); });
	setPlaying(true);
	_view->startDemo(_demo);
	_canvas->show();
	setupOverlay();
	setupTools();
	StyleChanges() | rpl::on_next([=] {
		_overlay->update();
		placeTools();
	}, lifetime());
}

void KaraokeStage::setBackdrop(const QImage &backdrop) {
	_backdrop = backdrop;
	_frame = QImage();
	update();
	_overlay->update();
}

void KaraokeStage::setWhole(bool whole) {
	_whole = whole;
	placeCanvas();
}

void KaraokeStage::setupTools() {
	_tools = Ui::CreateChild<Ui::RpWidget>(this);
	_tools->paintOn([=](QPainter &p) {
		PaintKaraokeCard(p, _tools->rect(), true);
	});
	struct Tool {
		const char *name;
		Fn<void(QPainter&, QPointF, double)> paint;
		Fn<void()> callback;
	};
	const auto commit = [=](Fn<void(KaraokeStyle&, Part)> change) {
		if (const auto part = _selected.current()) {
			_edits->commit([=](KaraokeStyle &look) { change(look, *part); });
		}
	};
	const auto tools = std::vector<Tool>{
		{ "По центру экрана", [](QPainter &p, QPointF center, double half) {
			p.drawLine(center - QPointF(0., half), center + QPointF(0., half));
			p.drawRoundedRect(QRectF(center - QPointF(half, half * 0.45), QSizeF(half * 2., half * 0.9)), half * 0.2, half * 0.2);
		}, [=] {
			commit([=](KaraokeStyle &look, Part part) {
				auto rect = place(part);
				rect.moveLeft((1. - rect.width()) / 2.);
				look.elements[int(part)].rect = rect;
			});
		} },
		{ "Вернуть на место", [](QPainter &p, QPointF center, double half) {
			const auto box = QRectF(center - QPointF(half, half) * 0.85, QSizeF(half, half) * 1.7);
			p.drawArc(box, 120 * 16, -300 * 16);
			const auto tip = center + QPointF(-half * 0.55, -half * 0.72);
			p.drawLine(tip, tip + QPointF(-half * 0.05, -half * 0.6));
			p.drawLine(tip, tip + QPointF(half * 0.6, -half * 0.05));
		}, [=] {
			commit([](KaraokeStyle &look, Part part) {
				look.elements[int(part)].rect = QRectF();
			});
		} },
		{ "Скрыть (Delete)", [](QPainter &p, QPointF center, double half) {
			const auto d = half * 0.72;
			p.drawLine(center - QPointF(d, d), center + QPointF(d, d));
			p.drawLine(center - QPointF(d, -d), center + QPointF(d, -d));
		}, [=] {
			commit([](KaraokeStyle &look, Part part) {
				SetElementOn(look, part, false);
			});
			select(std::nullopt);
		} },
	};
	const auto side = style::ConvertScale(34);
	const auto skip = style::ConvertScale(4);
	auto left = skip;
	for (const auto &tool : tools) {
		const auto name = Utf(tool.name);
		const auto button = Ui::CreateChild<PaintedButton>(_tools, name, [=, paint = tool.paint](
				QPainter &p,
				const PaintedButton::Look &look) {
			auto over = KaraokeFieldBgOver();
			over.setAlphaF(over.alphaF() * look.over);
			p.setPen(Qt::NoPen);
			p.setBrush(over);
			p.drawEllipse(look.rect.adjusted(2., 2., -2., -2.));
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(KaraokeFg(), style::ConvertScale(3) / 2., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			paint(p, look.rect.center(), look.rect.width() * 0.2);
		});
		button->setToolTip(name);
		button->setClickedCallback(tool.callback);
		button->setGeometry(left, skip, side, side);
		left += side;
		if (!_center) {
			_center = button;
		} else if (!_home) {
			_home = button;
		}
	}
	_tools->resize(left + skip, side + 2 * skip);
	_tools->hide();
	_selected.changes() | rpl::on_next([=] { placeTools(); }, _tools->lifetime());
}

void KaraokeStage::placeTools() {
	const auto rect = _selected.current() ? partRect(*_selected.current()) : QRectF();
	const auto shown = !rect.isEmpty() && !(_drag && _drag->started);
	if (shown) {
		const auto part = *_selected.current();
		const auto now = place(part);
		_center->setDisabled(std::abs(now.center().x() - 0.5) < 0.0005);
		_home->setDisabled(::Whitegram::Music::Style().elements[int(part)].rect.isEmpty());
		const auto skip = style::ConvertScale(12);
		const auto on = rect.toAlignedRect().translated(_canvas->pos());
		// Under the part, or over its lower edge when the screen ends there.
		const auto till = height() - _tools->height() - skip;
		_tools->move(
			std::clamp(on.center().x() - _tools->width() / 2, skip, std::max(width() - _tools->width() - skip, skip)),
			std::min(on.y() + on.height() + skip, till));
		_tools->raise();
	}
	_tools->setVisible(shown);
}

void KaraokeStage::scaleSelected(double by) {
	const auto part = *_selected.current();
	const auto was = place(part);
	if (was.isEmpty()) {
		return;
	}
	// The part grows around its own centre.
	const auto grown = moved(
		part,
		was,
		kEdgeRight | kEdgeBottom,
		{ was.width() * (by - 1.), was.height() * (by - 1.) });
	const auto rect = moved(part, grown, 0, was.center() - grown.center());
	const auto now = crl::now();
	const auto merge = _nudgedAt && (now - _nudgedAt < kNudgeMergeMs);
	_nudgedAt = now;
	_edits->commit([=](KaraokeStyle &look) {
		look.elements[int(part)].rect = rect;
	}, merge);
}

void KaraokeStage::setupOverlay() {
	_overlay = Ui::CreateChild<Ui::RpWidget>(this);
	_overlay->setMouseTracking(true);
	_overlay->paintOn([=](QPainter &p) { paintOverlay(p); });
	_overlay->events() | rpl::on_next([=](not_null<QEvent*> e) {
		switch (e->type()) {
		case QEvent::MouseButtonPress:
			mousePress(static_cast<QMouseEvent*>(e.get()));
			break;
		case QEvent::MouseMove:
			mouseMove(static_cast<QMouseEvent*>(e.get()));
			break;
		case QEvent::MouseButtonRelease:
			mouseRelease(static_cast<QMouseEvent*>(e.get()));
			break;
		case QEvent::Wheel: {
			const auto wheel = static_cast<QWheelEvent*>(e.get());
			const auto turns = wheel->angleDelta().y() / 120.;
			if (_selected.current() && !_drag && turns) {
				scaleSelected(std::pow(1.04, turns));
			}
			wheel->accept();
		} break;
		case QEvent::Leave:
			_hovered = std::nullopt;
			_overlay->update();
			break;
		default:
			break;
		}
	}, _overlay->lifetime());
	_overlay->show();
}

void KaraokeStage::resizeEvent(QResizeEvent *e) {
	placeCanvas();
}

void KaraokeStage::placeCanvas() {
	const auto margin = _whole ? 0 : style::ConvertScale(kCanvasMargin);
	const auto available = size() - QSize(2 * margin, 2 * margin);
	if (available.width() <= 0 || available.height() <= 0) {
		return;
	}
	// The karaoke opens over the whole screen, so the canvas keeps its proportions.
	const auto full = screen() ? screen()->size() : QSize(16, 9);
	const auto fitted = full.scaled(available, Qt::KeepAspectRatio);
	_canvas->setGeometry(QRect(
		QPoint((width() - fitted.width()) / 2, (height() - fitted.height()) / 2),
		fitted));
	_overlay->setGeometry(rect());
	_overlay->raise();
	_frame = QImage();
	placeTools();
	update();
}

void KaraokeStage::validateFrame() {
	const auto ratio = style::DevicePixelRatio();
	if (_frame.size() == size() * ratio) {
		return;
	}
	_frame = QImage(size() * ratio, QImage::Format_ARGB32_Premultiplied);
	_frame.setDevicePixelRatio(ratio);
	_frame.fill(QColor(15, 15, 17));
	auto p = QPainter(&_frame);
	if (!_backdrop.isNull()) {
		p.drawImage(rect(), _backdrop, QRect(pos() * ratio, size() * ratio));
	}
	if (_whole) {
		return;
	}
	auto hq = PainterHighQualityEnabler(p);
	const auto canvas = QRectF(_canvas->geometry());
	const auto radius = double(style::ConvertScale(kCanvasRadius));
	const auto step = style::ConvertScale(kCanvasMargin) / double(kShadowSteps);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0, 4));
	for (auto i = kShadowSteps; i != 0; --i) {
		// The steps grow outwards, so the shadow has no visible edge.
		const auto skip = i * i * step / kShadowSteps;
		p.drawRoundedRect(
			canvas.marginsAdded({ skip, skip * 0.7, skip, skip }),
			radius + skip,
			radius + skip);
	}
	p.setCompositionMode(QPainter::CompositionMode_Clear);
	p.setBrush(QColor(0, 0, 0));
	p.drawRoundedRect(canvas, radius, radius);
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(255, 255, 255, 28), 1.));
	p.drawRoundedRect(canvas.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
}

void KaraokeStage::paintEvent(QPaintEvent *e) {
	validateFrame();
	QPainter(this).drawImage(0, 0, _frame);
}

void KaraokeStage::select(std::optional<Part> part) {
	_nudgedAt = 0;
	_selected = part;
	_overlay->update();
}

std::int64_t KaraokeStage::position() const {
	const auto passed = _playing ? (crl::now() - _positionAt) : 0;
	return (_position + passed) % _demo.duration;
}

void KaraokeStage::setPlaying(bool playing) {
	_position = _positionAt ? position() : 0;
	_playing = playing;
	syncPlayback();
}

void KaraokeStage::seek(std::int64_t position) {
	_position = std::clamp<std::int64_t>(position, 0, _demo.duration - 1);
	syncPlayback();
}

void KaraokeStage::syncPlayback() {
	_positionAt = crl::now();
	_view->setPlayback(_position, _demo.duration, _playing, 1.);
}

QRectF KaraokeStage::partRect(Part part) const {
	return ElementShown(Style(), part) ? _view->partRect(part) : QRectF();
}

QRectF KaraokeStage::fraction(const QRectF &rect) const {
	const auto w = double(_canvas->width());
	const auto h = double(_canvas->height());
	return QRectF(
		rect.x() / w,
		rect.y() / h,
		rect.width() / w,
		rect.height() / h);
}

QRectF KaraokeStage::place(Part part) const {
	return fraction(partRect(part));
}

QRectF KaraokeStage::moved(
		Part part,
		const QRectF &place,
		int edges,
		QPointF shift) const {
	const auto w = double(_canvas->width());
	const auto h = double(_canvas->height());
	return place.isEmpty() ? QRectF() : fraction(DragKaraokePart(
		QRectF(
			place.x() * w,
			place.y() * h,
			place.width() * w,
			place.height() * h),
		edges,
		QPointF(shift.x() * w, shift.y() * h),
		_canvas->size(),
		!FreeForm(part)));
}

void KaraokeStage::nudge(QPointF shift) {
	const auto part = *_selected.current();
	const auto rect = moved(part, place(part), 0, shift);
	if (rect.isEmpty()) {
		return;
	}
	// A series of key presses is one step of the undo history.
	const auto now = crl::now();
	const auto merge = _nudgedAt && (now - _nudgedAt < kNudgeMergeMs);
	_nudgedAt = now;
	_edits->commit([=](KaraokeStyle &look) {
		look.elements[int(part)].rect = rect;
	}, merge);
}

bool KaraokeStage::handleKey(not_null<QKeyEvent*> e) {
	const auto control = (e->modifiers() & Qt::ControlModifier) != 0;
	const auto shift = (e->modifiers() & Qt::ShiftModifier) != 0;
	if (e->key() == Qt::Key_Escape) {
		if (_drag) {
			_drag = std::nullopt;
			_guides.clear();
			_edits->cancel();
			_overlay->update();
		} else if (_selected.current()) {
			select(std::nullopt);
		} else {
			return false;
		}
		return true;
	} else if (control && LatinKey(e, Qt::Key_Z)) {
		_nudgedAt = 0;
		if (shift) {
			_edits->redo();
		} else {
			_edits->undo();
		}
		return true;
	} else if (control && LatinKey(e, Qt::Key_Y)) {
		_nudgedAt = 0;
		_edits->redo();
		return true;
	} else if (e->key() == Qt::Key_Space) {
		setPlaying(!_playing);
		return true;
	} else if (!_selected.current() || _drag) {
		return false;
	}
	const auto step = shift ? 10. : 1.;
	const auto x = step / _canvas->width();
	const auto y = step / _canvas->height();
	switch (e->key()) {
	case Qt::Key_Left: nudge({ -x, 0. }); return true;
	case Qt::Key_Right: nudge({ x, 0. }); return true;
	case Qt::Key_Up: nudge({ 0., -y }); return true;
	case Qt::Key_Down: nudge({ 0., y }); return true;
	case Qt::Key_Delete:
		_edits->commit([part = *_selected.current()](KaraokeStyle &look) {
			SetElementOn(look, part, false);
		});
		select(std::nullopt);
		return true;
	}
	return false;
}

KaraokeStage::Hit KaraokeStage::hitTest(QPointF point) const {
	if (const auto selected = _selected.current()) {
		const auto rect = partRect(*selected);
		const auto size = double(style::ConvertScale(18));
		for (const auto edges : kAllEdges) {
			if (!rect.isEmpty()
				&& (IsCorner(edges) || FreeForm(*selected))
				&& HandleRect(rect, edges, size).contains(point)) {
				return { selected, edges };
			}
		}
	}
	// The smallest part under the mouse: cards often lie inside the lyrics box.
	auto result = Hit();
	auto best = std::numeric_limits<double>::max();
	for (auto i = 0; i != kKaraokeElementCount; ++i) {
		const auto rect = partRect(Part(i));
		const auto area = rect.width() * rect.height();
		if (rect.contains(point) && area < best) {
			best = area;
			result.part = Part(i);
		}
	}
	return result;
}

double KaraokeStage::snapShift(
		Part part,
		const std::vector<double> &edges,
		bool vertical) {
	const auto w = double(_canvas->width());
	const auto h = double(_canvas->height());
	const auto till = vertical ? h : w;
	auto lines = std::vector<double>{ 0., till / 2., till };
	for (auto i = 0; i != kKaraokeElementCount; ++i) {
		const auto rect = (Part(i) == part) ? QRectF() : partRect(Part(i));
		if (!rect.isEmpty()) {
			lines.push_back(vertical ? rect.top() : rect.left());
			lines.push_back(vertical ? rect.center().y() : rect.center().x());
			lines.push_back(vertical ? rect.bottom() : rect.right());
		}
	}
	auto shift = 0.;
	auto line = -1.;
	auto best = double(style::ConvertScale(7));
	for (const auto edge : edges) {
		for (const auto to : lines) {
			if (std::abs(to - edge) < best) {
				best = std::abs(to - edge);
				shift = to - edge;
				line = to;
			}
		}
	}
	if (line >= 0.) {
		_guides.push_back(vertical
			? QLineF(0., line, w, line)
			: QLineF(line, 0., line, h));
	}
	return shift;
}

QRectF KaraokeStage::dragged(const Drag &drag, QPointF to, bool snap) {
	_guides.clear();
	auto shift = to - drag.from;
	const auto keepRatio = !FreeForm(drag.part);
	const auto &was = drag.rect;
	if (snap && !drag.edges) {
		const auto rect = was.translated(shift);
		shift += QPointF(
			snapShift(
				drag.part,
				{ rect.left(), rect.center().x(), rect.right() },
				false),
			snapShift(
				drag.part,
				{ rect.top(), rect.center().y(), rect.bottom() },
				true));
	} else if (snap && !keepRatio) {
		if (drag.edges & (kEdgeLeft | kEdgeRight)) {
			const auto left = (drag.edges & kEdgeLeft) != 0;
			const auto edge = left ? was.left() : was.right();
			shift.rx() += snapShift(drag.part, { edge + shift.x() }, false);
		}
		if (drag.edges & (kEdgeTop | kEdgeBottom)) {
			const auto top = (drag.edges & kEdgeTop) != 0;
			const auto edge = top ? was.top() : was.bottom();
			shift.ry() += snapShift(drag.part, { edge + shift.y() }, true);
		}
	}
	return DragKaraokePart(was, drag.edges, shift, _canvas->size(), keepRatio);
}

void KaraokeStage::mousePress(not_null<QMouseEvent*> e) {
	parentWidget()->setFocus();
	if (e->button() != Qt::LeftButton) {
		return;
	}
	const auto point = e->position() - _canvas->pos();
	const auto hit = hitTest(point);
	select(hit.part);
	if (hit.part) {
		const auto rect = partRect(*hit.part);
		_drag = Drag{
			.part = *hit.part,
			.edges = hit.edges,
			.from = point,
			.rect = rect,
			.current = rect,
		};
	}
}

void KaraokeStage::mouseMove(not_null<QMouseEvent*> e) {
	const auto point = e->position() - _canvas->pos();
	if (!_drag) {
		const auto hit = hitTest(point);
		_overlay->setCursor(hit.part
			? CursorFor(hit.edges)
			: Qt::ArrowCursor);
		if (_hovered != hit.part) {
			_hovered = hit.part;
			_overlay->update();
		}
		return;
	}
	if (!_drag->started) {
		const auto distance = (point - _drag->from).manhattanLength();
		if (distance < QApplication::startDragDistance()) {
			return;
		}
		_drag->started = true;
		placeTools();
	}
	const auto snap = !(e->modifiers() & Qt::ControlModifier);
	_drag->current = dragged(*_drag, point, snap);
	const auto rect = fraction(_drag->current);
	_edits->preview([=, part = int(_drag->part)](KaraokeStyle &look) {
		look.elements[part].rect = rect;
	});
	_overlay->update();
}

void KaraokeStage::mouseRelease(not_null<QMouseEvent*> e) {
	if (!_drag || e->button() != Qt::LeftButton) {
		return;
	}
	const auto drag = *_drag;
	_drag = std::nullopt;
	_guides.clear();
	if (drag.started) {
		const auto rect = fraction(drag.current);
		_edits->commit([=](KaraokeStyle &look) {
			look.elements[int(drag.part)].rect = rect;
		});
	}
	placeTools();
	_overlay->update();
}

void KaraokeStage::paintOverlay(QPainter &p) {
	auto hq = PainterHighQualityEnabler(p);
	const auto accent = KaraokeAccent();
	const auto line = double(style::ConvertScale(2));
	const auto radius = double(style::ConvertScale(5));
	const auto canvas = QRectF(_canvas->geometry());

	// The canvas is an opaque widget, so its corners are rounded from above.
	validateFrame();
	const auto ratio = style::DevicePixelRatio();
	const auto side = _whole ? 0 : style::ConvertScale(kCanvasRadius);
	const auto area = _canvas->geometry();
	for (const auto x : { area.x(), area.x() + area.width() - side }) {
		for (const auto y : { area.y(), area.y() + area.height() - side }) {
			const auto corner = QRect(x, y, side, side);
			p.drawImage(
				corner,
				_frame,
				QRect(corner.topLeft() * ratio, corner.size() * ratio));
		}
	}

	p.translate(canvas.topLeft());
	const auto paintName = [&](
			const QRectF &rect,
			const QString &name,
			QColor color,
			QColor text) {
		const auto &font = st::semiboldFont;
		const auto padding = double(style::ConvertScale(7));
		const auto size = QSizeF(
			font->width(name) + 2 * padding,
			font->height + style::ConvertScale(6));
		const auto above = rect.top() - size.height() - 2 * line;
		const auto tag = QRectF(
			QPointF(
				std::clamp(
					rect.left(),
					0.,
					std::max(canvas.width() - size.width(), 0.)),
				(above >= -canvas.top()) ? above : (rect.top() + padding)),
			size);
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawRoundedRect(tag, radius, radius);
		p.setPen(text);
		p.setFont(font);
		p.drawText(tag, Qt::AlignCenter, name);
	};
	const auto selected = _selected.current();
	const auto outline = [&](Part part, QPen pen) {
		const auto rect = partRect(part);
		p.setBrush(Qt::NoBrush);
		p.setPen(pen);
		p.drawRoundedRect(rect, radius, radius);
		return rect;
	};
	if (_drag && _drag->started) {
		for (auto i = 0; i != kKaraokeElementCount; ++i) {
			if (selected != Part(i) && !partRect(Part(i)).isEmpty()) {
				outline(Part(i), QPen(QColor(255, 255, 255, 60), 1.));
			}
		}
	} else if (_hovered
		&& _hovered != selected
		&& !partRect(*_hovered).isEmpty()) {
		outline(*_hovered, QPen(QColor(0, 0, 0, 90), line * 1.75));
		const auto rect = outline(
			*_hovered,
			QPen(QColor(255, 255, 255, 220), line * 0.75));
		paintName(
			rect,
			KaraokePartName(*_hovered),
			QColor(0, 0, 0, 190),
			QColor(255, 255, 255));
	}
	p.setPen(QPen(QColor(255, 90, 160), line / 2.));
	for (const auto &guide : _guides) {
		p.drawLine(guide);
	}
	const auto rect = selected ? partRect(*selected) : QRectF();
	if (rect.isEmpty()) {
		return;
	}
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(QColor(0, 0, 0, 130), line * 2.));
	p.drawRoundedRect(rect, line, line);
	p.setPen(QPen(accent, line));
	p.drawRoundedRect(rect, line, line);
	paintName(
		rect,
		KaraokePartName(*selected),
		accent,
		KaraokeOnAccent());
	for (const auto edges : kAllEdges) {
		if (!IsCorner(edges) && !FreeForm(*selected)) {
			continue;
		}
		const auto handle = HandleRect(rect, edges, style::ConvertScale(11));
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, 60));
		p.drawEllipse(handle.adjusted(-1., 0., 1., 2.));
		p.setPen(QPen(KaraokeOnAccent(), line * 0.75));
		p.setBrush(QColor(255, 255, 255));
		p.drawEllipse(handle);
	}
}

} // namespace WhiteUi
