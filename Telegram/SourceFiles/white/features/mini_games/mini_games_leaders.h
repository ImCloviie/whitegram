// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "ui/effects/animations.h"
#include "ui/userpic_view.h"
#include "white/features/mini_games/mini_games_api.h"
#include "white/features/mini_games/mini_games_body.h"

#include <map>

namespace WhiteFeatures::MiniGames {

// The best players of every game: ten places, a hundred on demand.
class LeadersWidget final : public BodyWidget {
public:
	LeadersWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

protected:
	void wheelEvent(QWheelEvent *e) override;

private:
	void relayout() override;
	void paintContent(QPainter &p, const Palette &palette) override;

	[[nodiscard]] QString boardKey() const;
	[[nodiscard]] bool timed() const;
	[[nodiscard]] QString scoreText(const LeaderRow &row) const;
	[[nodiscard]] int contentHeight() const;
	[[nodiscard]] int maxScroll() const;
	// The own row stays at the bottom while it is not among the shown.
	[[nodiscard]] bool pinned() const;
	void load();
	void choose(int game, const QString &level);
	void toggle();
	void addChips(int &top);
	void paintPhoto(QPainter &p, const LeaderRow &row, QRect rect);
	void paintPodium(QPainter &p, const Palette &palette, int top);
	void paintRow(
		QPainter &p,
		const Palette &palette,
		const LeaderRow &row,
		QRect rect);
	void paintNote(QPainter &p, const Palette &palette);

	// 0 is chess, 1 the single minesweeper, 2 the online one.
	int _game = 0;
	QString _level = QString::fromLatin1("easy");
	Leaders _data;
	Error _error;
	bool _loading = false;
	bool _expanded = false;
	QRect _column;
	QRect _list;
	QRect _own;
	QRect _noteRect;
	QString _note;
	int _scroll = 0;
	std::map<uint64, Ui::PeerUserpicView> _userpics;
	Ui::Animations::Simple _expand;

};

} // namespace WhiteFeatures::MiniGames
