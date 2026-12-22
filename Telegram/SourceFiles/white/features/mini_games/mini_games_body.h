// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "ui/rp_widget.h"
#include "white/features/mini_games/mini_games_paint.h"

namespace Window {
class SessionController;
} // namespace Window

namespace WhiteFeatures::MiniGames {

// A screen of the games panel: it lays out and paints itself by hand.
class BodyWidget : public Ui::RpWidget {
public:
	BodyWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	// The floating window is never smaller than this, if it has room.
	[[nodiscard]] virtual QSize minimalSize() const;
	// The floating window grows to this when the game changes.
	[[nodiscard]] virtual QSize wantedSize() const;
	// A key of the panel; false leaves it to the panel.
	virtual bool handleKey(not_null<QKeyEvent*> e);

protected:
	[[nodiscard]] not_null<Window::SessionController*> controller() const;
	[[nodiscard]] Buttons &buttons();
	[[nodiscard]] QPoint cursor() const;
	[[nodiscard]] uint64 selfId() const;
	void refresh();
	void showError(const QString &text);

	virtual void relayout() = 0;
	virtual void paintContent(QPainter &p, const Palette &palette) = 0;
	virtual void paintOver(QPainter &p, const Palette &palette);
	[[nodiscard]] virtual bool clickable(QPoint point) const;
	virtual void pressed(QPoint point, Qt::MouseButton button);

	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;

private:
	const not_null<Window::SessionController*> _controller;
	Buttons _buttons;
	QPoint _cursor = QPoint(-1, -1);

};

} // namespace WhiteFeatures::MiniGames
