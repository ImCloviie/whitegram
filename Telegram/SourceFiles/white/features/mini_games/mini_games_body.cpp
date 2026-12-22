// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_body.h"

#include "main/main_session.h"
#include "styles/palette.h"
#include "white/features/mini_games/mini_games_state.h"
#include "window/window_session_controller.h"

#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>

namespace WhiteFeatures::MiniGames {

BodyWidget::BodyWidget(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Ui::RpWidget(parent)
, _controller(controller) {
	setMouseTracking(true);
	rpl::merge(
		Game().changes.events(),
		style::PaletteChanged()
	) | rpl::filter([=] {
		// A replaced screen is hidden until it is deleted.
		return !isHidden();
	}) | rpl::on_next([=] { refresh(); }, lifetime());
}

not_null<Window::SessionController*> BodyWidget::controller() const {
	return _controller;
}

Buttons &BodyWidget::buttons() {
	return _buttons;
}

QPoint BodyWidget::cursor() const {
	return _cursor;
}

uint64 BodyWidget::selfId() const {
	return _controller->session().userId().bare;
}

void BodyWidget::refresh() {
	_buttons.clear();
	relayout();
	update();
}

void BodyWidget::showError(const QString &text) {
	_controller->showToast(text);
}

QSize BodyWidget::minimalSize() const {
	return QSize();
}

QSize BodyWidget::wantedSize() const {
	return minimalSize();
}

bool BodyWidget::handleKey(not_null<QKeyEvent*> e) {
	return false;
}

bool BodyWidget::clickable(QPoint point) const {
	return false;
}

void BodyWidget::paintOver(QPainter &p, const Palette &palette) {
}

void BodyWidget::pressed(QPoint point, Qt::MouseButton button) {
}

void BodyWidget::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto palette = Colors();
	paintContent(p, palette);
	_buttons.paint(p, _cursor, palette);
	paintOver(p, palette);
}

void BodyWidget::resizeEvent(QResizeEvent *e) {
	refresh();
}

void BodyWidget::mouseMoveEvent(QMouseEvent *e) {
	_cursor = e->pos();
	const auto pointer = _buttons.has(_cursor) || clickable(_cursor);
	setCursor(pointer ? style::cur_pointer : style::cur_default);
	update();
}

void BodyWidget::mousePressEvent(QMouseEvent *e) {
	_cursor = e->pos();
	if (e->button() == Qt::LeftButton && _buttons.click(_cursor)) {
		return;
	}
	pressed(_cursor, e->button());
}

void BodyWidget::leaveEventHook(QEvent *e) {
	_cursor = QPoint(-1, -1);
	update();
}

} // namespace WhiteFeatures::MiniGames
