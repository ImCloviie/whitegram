// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "base/flat_map.h"
#include "base/timer.h"
#include "ui/effects/animations.h"
#include "white/features/mini_games/mini_games_body.h"

namespace WhiteFeatures::MiniGames {

// The minesweeper field: the single game or a room of the server.
class MinesWidget final : public BodyWidget {
public:
	MinesWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] QSize minimalSize() const override;
	[[nodiscard]] QSize wantedSize() const override;

protected:
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;

private:
	void relayout() override;
	void paintContent(QPainter &p, const Palette &palette) override;
	[[nodiscard]] bool clickable(QPoint point) const override;
	void pressed(QPoint point, Qt::MouseButton button) override;

	[[nodiscard]] bool online() const;
	[[nodiscard]] bool playable() const;
	[[nodiscard]] QSize fieldSize() const;
	[[nodiscard]] QChar cellAt(int x, int y) const;
	[[nodiscard]] QPoint cellFromPoint(QPoint point) const;
	[[nodiscard]] int flagsLeft() const;
	[[nodiscard]] crl::time elapsed() const;
	[[nodiscard]] QString statusText() const;
	[[nodiscard]] QString onlineStatus() const;
	void addSoloButtons(int top);
	void addOnlineButtons(int top);
	void paintCell(
		QPainter &p,
		const Palette &palette,
		QRect rect,
		QChar kind,
		bool over,
		float64 fresh);
	void trackChanges();
	[[nodiscard]] bool won() const;
	[[nodiscard]] float64 freshness(int index, crl::time now) const;
	void paintWin(QPainter &p, const Palette &palette, QRect rect);
	void act(QPoint point, Qt::MouseButton button);
	void scrollBy(QPoint delta);
	void paintScrollBars(QPainter &p, const Palette &palette);
	void actSolo(int x, int y, Qt::MouseButton button);
	void actOnline(int x, int y, Qt::MouseButton button);
	void changeRoom(const QString &action);

	// The whole field; it is wider than the view when it scrolls.
	QRect _field;
	QRect _view;
	QPoint _scroll;
	QPoint _reach;
	int _cell = 0;
	bool _turned = false;
	// A left press on a scrolled field: a click or the start of a drag.
	QPoint _press = QPoint(-1, -1);
	bool _dragged = false;
	// What was painted last and when each changed cell starts to show.
	QString _cellsShown;
	QSize _sizeShown;
	base::flat_map<int, crl::time> _changed;
	QPoint _lastAct = QPoint(-1, -1);
	crl::time _wonAt = 0;
	Ui::Animations::Simple _effects;
	base::Timer _tick;

};

} // namespace WhiteFeatures::MiniGames
