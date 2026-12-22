// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/mini_games/chess_edit_sound.h"

#include <QtGui/QColor>
#include <QtGui/QImage>

#include <array>
#include <deque>
#include <future>

class QPainter;

namespace WhiteFeatures::MiniGames::Chess {

class EditSky;

enum class Ending {
	Mate,
	Resign,
	Timeout,
	Draw,
	Stopped,
};

struct EditLook {
	// The light board of the second reference, the dark one of the first.
	bool bright = false;
	// Black is below.
	bool flipped = false;
	Ending ending = Ending::Stopped;
	Color winner = Color::White;
	// The last card: "Мат" and "1–0".
	QString title;
	QString score;
	// What is written under the title of the best move.
	QString feat;
	QString font;
};

// Pictures of the pieces by their color, painted in the main thread only.
using EditFigures = std::array<std::array<QImage, 7>, 2>;
[[nodiscard]] EditFigures PaintEditFigures();

// Pictures shared by all frames, made in any thread.
struct EditAssets;
[[nodiscard]] std::shared_ptr<const EditAssets> MakeEditAssets(
	const EditFigures &figures,
	bool bright);

// Paints any moment on its own, so frames may go in several threads.
class EditPainter final {
public:
	EditPainter(
		std::shared_ptr<const EditAssets> assets,
		Record record,
		std::vector<Mark> marks,
		EditPlan plan,
		EditBeats beats,
		EditLook look);

	[[nodiscard]] crl::time duration() const;
	void paint(QImage &frame, crl::time now) const;

private:
	// All in squares of the board, the roll is in degrees.
	struct Camera {
		QPointF center;
		float64 wide = 8.; // Squares in the width of the frame.
		float64 roll = 0.;
	};
	struct Frame;

	[[nodiscard]] QPointF pointOf(int square) const;
	[[nodiscard]] float64 since(float64 now, float64 beat) const;
	[[nodiscard]] Camera aimAt(int index) const;
	[[nodiscard]] Camera aim(float64 beat) const;
	[[nodiscard]] Camera cameraAt(float64 now) const;
	[[nodiscard]] Color loser() const;

	void paintBoard(QPainter &p, const Frame &f) const;
	void paintMarks(QPainter &p, const Frame &f) const;
	void paintPieces(QPainter &p, const Frame &f) const;
	void paintMoving(QPainter &p, const Frame &f) const;
	void paintLight(QPainter &p, const Frame &f) const;
	void paintGold(QPainter &p, const Frame &f) const;
	void paintRings(QPainter &p, const Frame &f) const;
	void paintDust(QPainter &p, const Frame &f) const;
	void paintChains(QPainter &p, const Frame &f) const;
	void paintCracks(QPainter &p, const Frame &f) const;
	void paintShards(QPainter &p, const Frame &f) const;
	void paintTitle(QPainter &p, const Frame &f) const;
	void paintCard(QPainter &p, const Frame &f) const;
	void paintBadge(
		QPainter &p,
		QPointF center,
		float64 radius,
		Mark mark) const;
	void paintFigure(
		QPainter &p,
		const Frame &f,
		Cell cell,
		QPointF center,
		float64 size,
		float64 angle,
		float64 lift) const;
	void paintFlip(
		QPainter &p,
		const Frame &f,
		Cell cell,
		QPointF center,
		float64 size,
		float64 turn,
		float64 angle) const;
	void strike(QImage &frame, const Frame &f) const;

	const std::shared_ptr<const EditAssets> _assets;
	const Record _record;
	const std::vector<Mark> _marks;
	const EditPlan _plan;
	const EditBeats _beats;
	const EditLook _look;
	QImage _emblem;
	QImage _name;
	QImage _feat;
	QColor _glow;
	// Only for a mate on the dark board.
	std::shared_ptr<const EditSky> _sky;
	std::vector<std::vector<int>> _threats;
	std::vector<int> _closed;

};

// Frames of the video one after another, several are painted at once.
class EditFrames final {
public:
	EditFrames(
		std::shared_ptr<const EditPainter> painter,
		QSize size,
		int fps);

	void next(QImage &frame);

private:
	const std::shared_ptr<const EditPainter> _painter;
	const QSize _size;
	const int _fps = 0;
	std::deque<std::future<QImage>> _ready;
	int64 _index = 0;

};

} // namespace WhiteFeatures::MiniGames::Chess
