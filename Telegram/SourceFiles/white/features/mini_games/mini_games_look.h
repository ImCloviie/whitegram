// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/mini_games/mini_games_body.h"

namespace WhiteFeatures::MiniGames {

// The appearance of the games: background, accent, board, field, corners.
class LookWidget final : public BodyWidget {
public:
	LookWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	// Outside of the games panel the screen paints its own background.
	void setSolid();

protected:
	void wheelEvent(QWheelEvent *e) override;

private:
	struct Label {
		QRect rect;
		QString text;
	};
	struct Swatch {
		QRect rect;
		QColor color;
	};
	struct Chip {
		QString text;
		bool selected = false;
		Fn<void()> click;
		// A valid color draws its sample inside the chip.
		QColor swatch;
		bool disabled = false;
	};

	void relayout() override;
	void paintContent(QPainter &p, const Palette &palette) override;
	void paintOver(QPainter &p, const Palette &palette) override;

	[[nodiscard]] QRect column() const;
	void addTitle(int &top, const QString &text);
	void addRow(int &top, const std::vector<Chip> &chips);
	void addBackdrop(int &top);
	void addAccent(int &top);
	void addBoard(int &top);
	void addField(int &top);
	void addChess(int &top);
	void addLeaders(int &top);
	void pickColor(
		const QString &title,
		QColor current,
		Fn<void(QColor)> done);

	std::vector<Label> _labels;
	std::vector<Swatch> _swatches;
	QRect _preview;
	int _scroll = 0;
	int _full = 0;
	bool _solid = false;

};

} // namespace WhiteFeatures::MiniGames
