// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "base/timer.h"
#include "ui/effects/animations.h"
#include "ui/userpic_view.h"
#include "white/features/mini_games/chess_engine.h"
#include "white/features/mini_games/chess_notation.h"
#include "white/features/mini_games/mini_games_body.h"

namespace WhiteFeatures::MiniGames {

// The chess board of a room: the server checks every move.
class ChessWidget final : public BodyWidget {
public:
	ChessWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~ChessWidget();

	[[nodiscard]] QSize minimalSize() const override;
	bool handleKey(not_null<QKeyEvent*> e) override;

protected:
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;

private:
	// A piece that slides to its square after a move.
	struct Fly {
		Chess::Cell was;
		Chess::Cell now;
		int from = -1;
		int to = -1;
	};

	void relayout() override;
	void paintContent(QPainter &p, const Palette &palette) override;
	[[nodiscard]] bool clickable(QPoint point) const override;
	void pressed(QPoint point, Qt::MouseButton button) override;

	// What the board shows: the game or an earlier position of it.
	[[nodiscard]] Chess::Position position() const;
	[[nodiscard]] Chess::Position live() const;
	[[nodiscard]] QString role() const;
	[[nodiscard]] bool playingWhite() const;
	[[nodiscard]] bool hostWhite() const;
	[[nodiscard]] uint64 userOf(bool white) const;
	[[nodiscard]] bool movesNow(bool white) const;
	[[nodiscard]] bool turnIsMine() const;
	[[nodiscard]] bool myTurn() const;
	[[nodiscard]] bool canPremove() const;
	// The engine looks at a finished game and at the practice board only.
	[[nodiscard]] bool reviewing() const;
	[[nodiscard]] std::optional<Chess::Line> lineAt(int ply) const;
	[[nodiscard]] std::optional<double> lossOf(int index) const;
	[[nodiscard]] std::optional<Chess::Grade> gradeOf(int index) const;
	[[nodiscard]] QString reviewText() const;
	[[nodiscard]] bool viewing() const;
	[[nodiscard]] int plies() const;
	[[nodiscard]] int shownPly() const;
	[[nodiscard]] int plyAt(QPoint point) const;
	[[nodiscard]] QString moveText(int index, bool full) const;
	[[nodiscard]] QRect squareRect(int square) const;
	[[nodiscard]] int squareAt(QPoint point) const;
	[[nodiscard]] QString nameOf(uint64 userId) const;
	[[nodiscard]] QString statusText(const Chess::Position &now) const;
	[[nodiscard]] std::optional<crl::time> clockOf(bool white) const;
	void addActiveButtons(QRect row);
	void addPromotionButtons();
	void paintPlayer(
		QPainter &p,
		const Palette &palette,
		QRect row,
		bool white);
	void paintMarks(
		QPainter &p,
		const Palette &palette,
		const Chess::Position &now);
	void paintClock(
		QPainter &p,
		const Palette &palette,
		QRect box,
		bool white);
	void paintCard(
		QPainter &p,
		const Palette &palette,
		QRect card,
		bool white);
	void paintMoves(QPainter &p, const Palette &palette);
	void paintNotes(QPainter &p, const Palette &palette);
	void paintArrow(QPainter &p, QColor color, int from, int to);
	void layoutColumn();
	void addNavigation(QRect row, bool withPgn);
	void updateTaken();
	void showPly(int ply);
	void stepPly(int by);
	void firePremove();
	void copyPgn();
	void makeEdit();
	void updateReview();
	void stopReview();
	void addPracticeButtons(QRect row);
	void paintScale(QPainter &p, const Palette &palette);
	void paintGrade(QPainter &p, const Palette &palette);
	void paintCounts(
		QPainter &p,
		const Palette &palette,
		QRectF row,
		bool white);
	void paintSquares(QPainter &p, const Palette &palette);
	void paintPieces(
		QPainter &p,
		const Palette &palette,
		const Chess::Position &now);
	void paintTaken(
		QPainter &p,
		const Palette &palette,
		QRect row,
		bool white);
	void paintResult(QPainter &p, const Palette &palette);
	[[nodiscard]] QRect resultRect() const;
	void addResultButtons();
	void resetForRoom();
	void animateTo(const Chess::Position &now);
	void updateHistory();
	void choose(const Chess::Move &move);
	void rematch();
	void send(Chess::Move move);
	void act(const QString &type);
	void changeRoom(const QString &action);

	QRect _board;
	int _square = 0;
	int _selected = -1;
	std::vector<Chess::Move> _targets;
	std::optional<Chess::Move> _promotion;
	// The position after an own move, until the server answers.
	std::optional<Chess::Position> _pending;
	int _pendingVersion = -1;
	crl::time _resignArmed = 0;
	QString _roomId;
	std::optional<Chess::Position> _shown;
	std::vector<Fly> _flying;
	std::vector<std::pair<int, Chess::Cell>> _fading;
	Chess::Record _record;
	int _recordVersion = -2;
	QString _movesText;
	// Taken pieces by their color, white ones first, at the shown ply.
	std::vector<Chess::Piece> _lost[2];
	// The ply that is looked at, -1 while the board follows the game.
	int _viewPly = -1;
	bool _unseen = false;
	bool _archiveOpened = false;
	bool _saved = false;
	// The own next move, set while the opponent thinks.
	std::optional<Chess::Move> _premove;
	// Notes for oneself, drawn with the right button.
	std::vector<std::pair<int, int>> _arrows;
	std::vector<int> _marks;
	int _markFrom = -1;
	// The column with the players and the moves beside the board.
	bool _wide = false;
	QRect _column;
	QRect _cards[2];
	QRect _list;
	int _listScroll = 0;
	int _listPly = -1;
	int _below = 0;
	Ui::PeerUserpicView _userpics[2];
	// The line of the engine for every position of the record.
	std::vector<std::optional<Chess::Line>> _lines;
	std::vector<Chess::Move> _reviewed;
	std::shared_ptr<std::atomic<bool>> _reviewStop;
	bool _hint = false;
	// Chances of White on the scale: it slides from one to another.
	float64 _scaleFrom = 50.;
	float64 _scaleTo = 50.;
	Ui::Animations::Simple _scaleAnimation;
	// A press on an own piece: a click or the start of a drag.
	int _dragFrom = -1;
	QPoint _dragStart;
	bool _dragging = false;
	bool _wasSelected = false;
	// The piece was put on its square by hand: it does not slide there.
	int _droppedFrom = -1;
	bool _overShown = false;
	bool _rematching = false;
	Ui::Animations::Simple _moveAnimation;
	Ui::Animations::Simple _showAnimation;
	Ui::Animations::Simple _resultAnimation;
	base::Timer _tick;

};

} // namespace WhiteFeatures::MiniGames
