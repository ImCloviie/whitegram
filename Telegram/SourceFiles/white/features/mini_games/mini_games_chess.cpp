// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_chess.h"

#include "base/invoke_queued.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "main/main_session.h"
#include "ui/painter.h"
#include "white/features/mini_games/chess_edit_box.h"
#include "white/features/mini_games/mini_games_invite.h"
#include "white/features/mini_games/mini_games_state.h"
#include "window/window_session_controller.h"

#include <QtCore/QDateTime>
#include <QtCore/QJsonArray>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainterPath>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QApplication>

namespace WhiteFeatures::MiniGames {
namespace {

constexpr auto kTick = crl::time(100);
constexpr auto kMoveDuration = crl::time(200);
constexpr auto kShowDuration = crl::time(320);
constexpr auto kLowClock = crl::time(10000);
// A promoted pawn turns into its piece near the end of the slide.
constexpr auto kPromoteAt = 0.7;
constexpr auto kColumnWidth = 216;
constexpr auto kCardHeight = 58;
constexpr auto kMoveRow = 24;
constexpr auto kMoveNumber = 30;
// The column needs a board of squares at least this big beside it.
constexpr auto kWideSquare = kMinSquare + 6;
constexpr auto kScaleDuration = crl::time(260);
constexpr auto kResignConfirm = crl::time(3000);

[[nodiscard]] QString ClockText(crl::time ms) {
	const auto seconds = int((ms + 999) / 1000);
	const auto tail = u"%1:%2"_q.arg((seconds / 60) % 60).arg(
		seconds % 60,
		2,
		10,
		QChar('0'));
	return (seconds < 3600)
		? tail
		: u"%1:%2"_q.arg(seconds / 3600).arg(tail, 5, QChar('0'));
}

[[nodiscard]] QColor WithAlpha(QColor color, int alpha) {
	color.setAlpha(alpha);
	return color;
}

[[nodiscard]] QColor Mix(QColor a, QColor b, float64 ratio) {
	return QColor(
		anim::interpolate(a.red(), b.red(), ratio),
		anim::interpolate(a.green(), b.green(), ratio),
		anim::interpolate(a.blue(), b.blue(), ratio));
}

[[nodiscard]] bool Same(Chess::Cell a, Chess::Cell b) {
	return (a.piece == b.piece)
		&& (a.piece == Chess::Piece::None || a.color == b.color);
}

[[nodiscard]] int Worth(Chess::Piece piece) {
	switch (piece) {
	case Chess::Piece::Pawn: return 1;
	case Chess::Piece::Knight:
	case Chess::Piece::Bishop: return 3;
	case Chess::Piece::Rook: return 5;
	case Chess::Piece::Queen: return 9;
	case Chess::Piece::King:
	case Chess::Piece::None: break;
	}
	return 0;
}

[[nodiscard]] QString ResultTitle(const Room &room) {
	const auto &reason = room.reason;
	return (reason == u"checkmate"_q)
		? Tr("Мат", "Checkmate")
		: (reason == u"stalemate"_q)
		? Tr("Пат", "Stalemate")
		: (reason == u"timeout"_q)
		? Tr("Время вышло", "Out of time")
		: (reason == u"resign"_q)
		? Tr("Сдача", "Resignation")
		: room.winner.isEmpty()
		? Tr("Ничья", "Draw")
		: Tr("Игра окончена", "The game is over");
}

[[nodiscard]] QString GradeName(Chess::Grade grade) {
	switch (grade) {
	case Chess::Grade::Best: return Tr("Лучший ход", "The best move");
	case Chess::Grade::Excellent: return Tr("Отличный ход", "Excellent");
	case Chess::Grade::Good: return Tr("Хороший ход", "A good move");
	case Chess::Grade::Inaccuracy: return Tr("Неточность", "Inaccuracy");
	case Chess::Grade::Mistake: return Tr("Ошибка", "A mistake");
	case Chess::Grade::Blunder: return Tr("Грубая ошибка", "A blunder");
	}
	return QString();
}

[[nodiscard]] QColor GradeColor(Chess::Grade grade, const Palette &palette) {
	switch (grade) {
	case Chess::Grade::Best: return palette.good;
	case Chess::Grade::Excellent: return palette.accent;
	case Chess::Grade::Good: return palette.subFg;
	case Chess::Grade::Inaccuracy: return QColor(0xE2, 0xB2, 0x3A);
	case Chess::Grade::Mistake: return QColor(0xE0, 0x82, 0x3A);
	case Chess::Grade::Blunder: return palette.danger;
	}
	return palette.subFg;
}

// A round mark of a grade: a star, a tick, a dot or question marks.
void PaintGradeMark(
		QPainter &p,
		QRectF rect,
		Chess::Grade grade,
		const Palette &palette) {
	const auto color = GradeColor(grade, palette);
	const auto ink = ReadableOn(color);
	const auto center = rect.center();
	const auto radius = rect.width() / 2.;
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	p.drawEllipse(rect);
	if (grade == Chess::Grade::Best) {
		auto star = QPolygonF();
		for (auto i = 0; i != 10; ++i) {
			const auto angle = (i * 36. - 90.) * M_PI / 180.;
			const auto reach = radius * ((i % 2) ? 0.3 : 0.68);
			const auto x = std::cos(angle);
			const auto ray = QPointF(x, std::sin(angle));
			star.push_back(center + ray * reach);
		}
		p.setBrush(ink);
		p.drawPolygon(star);
	} else if (grade == Chess::Grade::Excellent) {
		const auto pen = std::max(radius * 0.28, 1.2);
		const auto line = Qt::SolidLine;
		p.setPen(QPen(ink, pen, line, Qt::RoundCap, Qt::RoundJoin));
		p.setBrush(Qt::NoBrush);
		p.drawPolyline(QPolygonF({
			center + QPointF(-radius * 0.42, radius * 0.02),
			center + QPointF(-radius * 0.1, radius * 0.36),
			center + QPointF(radius * 0.46, -radius * 0.34),
		}));
	} else if (grade == Chess::Grade::Good) {
		p.setBrush(ink);
		p.drawEllipse(center, radius * 0.3, radius * 0.3);
	} else {
		const auto text = (grade == Chess::Grade::Inaccuracy)
			? u"?!"_q
			: (grade == Chess::Grade::Mistake)
			? u"?"_q
			: u"??"_q;
		p.setFont(Font(std::max(int(rect.height() * 0.62), 6), true));
		p.setPen(ink);
		p.drawText(rect, Qt::AlignCenter, text);
	}
}

} // namespace

ChessWidget::~ChessWidget() {
	stopReview();
}

ChessWidget::ChessWidget(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: BodyWidget(parent, controller)
, _tick([=] { update(); }) {
	_tick.callEach(kTick);
}

Chess::Position ChessWidget::live() const {
	const auto &room = Game().room;
	if (_pending && _pendingVersion == room.version) {
		return *_pending;
	}
	const auto fen = room.state.value(u"fen"_q).toString();
	const auto parsed = Chess::Position::FromFen(fen.toStdString());
	return parsed ? *parsed : Chess::Position();
}

Chess::Position ChessWidget::position() const {
	return viewing() ? _record.positions[shownPly()] : live();
}

bool ChessWidget::viewing() const {
	return (_viewPly >= 0) && !_record.positions.empty();
}

int ChessWidget::plies() const {
	return int(_record.moves.size());
}

int ChessWidget::shownPly() const {
	return viewing() ? std::min(_viewPly, plies()) : plies();
}

bool ChessWidget::hostWhite() const {
	const auto &room = Game().room;
	return room.state.isEmpty()
		? (room.params.value(u"color"_q).toString() != u"black"_q)
		: (room.state.value(u"white"_q).toString() == u"host"_q);
}

uint64 ChessWidget::userOf(bool white) const {
	const auto &room = Game().room;
	return (white == hostWhite()) ? room.host : room.guest;
}

bool ChessWidget::movesNow(bool white) const {
	const auto &room = Game().room;
	const auto turn = room.state.value(u"turn"_q).toString();
	return room.active() && ((turn == u"w"_q) == white);
}

QString ChessWidget::role() const {
	return RoleOf(Game().room, selfId());
}

bool ChessWidget::playingWhite() const {
	const auto &room = Game().room;
	const auto white = room.state.value(u"white"_q).toString();
	if (!white.isEmpty()) {
		return (white == role());
	}
	return room.params.value(u"color"_q).toString() != u"black"_q;
}

bool ChessWidget::turnIsMine() const {
	const auto &game = Game();
	const auto &room = game.room;
	if (PracticeRoom(room)) {
		return room.active();
	}
	const auto pending = _pending && (_pendingVersion == room.version);
	if (!room.active() || game.offline || pending || role().isEmpty()) {
		return false;
	}
	const auto turn = room.state.value(u"turn"_q).toString();
	return (turn == u"w"_q) == playingWhite();
}

bool ChessWidget::myTurn() const {
	return turnIsMine() && !viewing();
}

bool ChessWidget::canPremove() const {
	const auto &game = Game();
	return PrefsRef().look.premove
		&& game.room.active()
		&& !game.offline
		&& !role().isEmpty()
		&& !viewing()
		&& !turnIsMine();
}

QRect ChessWidget::squareRect(int square) const {
	const auto flipped = !playingWhite();
	const auto file = square % 8;
	const auto rank = square / 8;
	const auto column = flipped ? (7 - file) : file;
	const auto row = flipped ? rank : (7 - rank);
	return QRect(
		_board.x() + column * _square,
		_board.y() + row * _square,
		_square,
		_square);
}

int ChessWidget::squareAt(QPoint point) const {
	if (!_square || !_board.contains(point)) {
		return -1;
	}
	const auto flipped = !playingWhite();
	const auto column = (point.x() - _board.x()) / _square;
	const auto row = (point.y() - _board.y()) / _square;
	const auto file = flipped ? (7 - column) : column;
	const auto rank = flipped ? row : (7 - row);
	return rank * 8 + file;
}

QString ChessWidget::nameOf(uint64 userId) const {
	if (userId == selfId()) {
		return Tr("Вы", "You");
	} else if (userId) {
		const auto &owner = controller()->session().data();
		if (const auto user = owner.userLoaded(UserId(userId))) {
			return user->name();
		}
	}
	return Tr("Соперник", "Opponent");
}

std::optional<crl::time> ChessWidget::clockOf(bool white) const {
	const auto &room = Game().room;
	const auto clock = room.state.value(u"clock"_q).toObject();
	if (clock.isEmpty()) {
		return std::nullopt;
	}
	const auto side = white ? u"w"_q : u"b"_q;
	auto left = qint64(clock.value(side).toDouble());
	if (room.active() && clock.value(u"running"_q).toString() == side) {
		const auto since = qint64(clock.value(u"since"_q).toDouble());
		left -= room.serverTime() - since;
	}
	return std::max(left, qint64(0));
}

QString ChessWidget::statusText(const Chess::Position &now) const {
	const auto &game = Game();
	const auto &room = game.room;
	if (viewing()) {
		const auto format = _unseen
			? Tr(
				"Просмотр: ход %1 из %2 · есть новый ход",
				"Viewing: move %1 of %2 · a new move is made")
			: Tr(
				"Просмотр: ход %1 из %2",
				"Viewing: move %1 of %2");
		const auto text = format.arg(shownPly()).arg(plies());
		const auto review = reviewText();
		return review.isEmpty() ? text : (text + u" · "_q + review);
	} else if (PracticeRoom(room) && room.active()) {
		const auto review = reviewText();
		return !review.isEmpty()
			? review
			: Tr(
				"Доска для разбора: ходите за обе стороны",
				"A practice board: move for both sides");
	} else if (_premove && room.active() && !game.offline) {
		return Tr(
			"Ход задан наперёд · правый клик отменяет",
			"A premove is set · right click cancels");
	}
	if (game.offline) {
		return Tr(
			"Нет связи с сервером, переподключаемся…",
			"No connection to the server, reconnecting…");
	} else if (!room.active()) {
		return StatusText(room, selfId());
	}
	const auto offer = room.state.value(u"drawOffer"_q).toString();
	if (!offer.isEmpty() && offer != role()) {
		return Tr("Соперник предлагает ничью", "A draw is offered");
	}
	const auto mine
		= (now.turn() == Chess::Color::White) == playingWhite();
	const auto check = now.inCheck();
	return mine
		? (check
			? Tr("Вам шах", "You are in check")
			: Tr("Ваш ход", "Your move"))
		: (check
			? Tr("Шах сопернику", "Check")
			: Tr("Ход соперника", "Rival's move"));
}

void ChessWidget::addPromotionButtons() {
	const auto pieces = {
		std::pair(Chess::Piece::Queen, Tr("Ферзь", "Queen")),
		std::pair(Chess::Piece::Rook, Tr("Ладья", "Rook")),
		std::pair(Chess::Piece::Bishop, Tr("Слон", "Bishop")),
		std::pair(Chess::Piece::Knight, Tr("Конь", "Knight")),
	};
	const auto skip = Scaled(6);
	const auto each = (_board.width() - 5 * skip) / 4;
	const auto height = Scaled(36);
	auto left = _board.x() + skip;
	const auto top = _board.y() + (_board.height() - height) / 2;
	for (const auto &[piece, text] : pieces) {
		auto move = *_promotion;
		move.promo = piece;
		buttons().add({
			.rect = QRect(left, top, each, height),
			.text = text,
			.click = [=] { send(move); },
			.primary = true,
		});
		left += each + skip;
	}
}

void ChessWidget::addActiveButtons(QRect row) {
	const auto skip = Scaled(8);
	const auto half = (row.width() - skip) / 2;
	const auto left = QRect(row.x(), row.y(), half, row.height());
	const auto right = left.translated(half + skip, 0);
	const auto offer = Game().room.state.value(u"drawOffer"_q).toString();
	if (!offer.isEmpty() && offer != role()) {
		buttons().add({
			.rect = left,
			.text = Tr("Принять ничью", "Accept the draw"),
			.click = [=] { act(u"draw_accept"_q); },
			.primary = true,
		});
		buttons().add({
			.rect = right,
			.text = Tr("Отклонить", "Decline"),
			.click = [=] { act(u"draw_decline"_q); },
		});
		return;
	}
	buttons().add({
		.rect = left,
		.text = offer.isEmpty()
			? Tr("Предложить ничью", "Offer a draw")
			: Tr("Ничья предложена", "Draw offered"),
		.click = [=] { act(u"draw_offer"_q); },
		.disabled = !offer.isEmpty(),
	});
	const auto armed = (crl::now() - _resignArmed) < kResignConfirm;
	buttons().add({
		.rect = right,
		.text = armed
			? Tr("Точно сдаться?", "Really resign?")
			: Tr("Сдаться", "Resign"),
		.click = [=] {
			if ((crl::now() - _resignArmed) < kResignConfirm) {
				act(u"resign"_q);
			} else {
				_resignArmed = crl::now();
				refresh();
			}
		},
		.danger = true,
	});
}

QSize ChessWidget::minimalSize() const {
	const auto board = 8 * Scaled(kMinSquare);
	return QSize(
		board + 2 * Scaled(12),
		board + 2 * Scaled(36) + Scaled(90));
}

void ChessWidget::resetForRoom() {
	_roomId = Game().room.id;
	_shown = std::nullopt;
	_flying.clear();
	_fading.clear();
	_record = Chess::Replay({});
	_recordVersion = -2;
	_movesText = QString();
	_viewPly = -1;
	_unseen = false;
	_archiveOpened = false;
	_saved = false;
	_premove = std::nullopt;
	_arrows.clear();
	_marks.clear();
	_markFrom = -1;
	_listScroll = 0;
	_listPly = -1;
	_userpics[0] = _userpics[1] = Ui::PeerUserpicView();
	stopReview();
	_lines.clear();
	_reviewed.clear();
	_hint = false;
	_pending = std::nullopt;
	_overShown = false;
	_rematching = false;
	_droppedFrom = -1;
	_resultAnimation.stop();
	_moveAnimation.stop();
	_showAnimation.start(
		[=] { update(); },
		0.,
		1.,
		kShowDuration,
		anim::easeOutCirc);
}

void ChessWidget::animateTo(const Chess::Position &now) {
	if (!_shown) {
		_shown = now;
		return;
	}
	const auto old = *_shown;
	_shown = now;
	const auto dropped = std::exchange(_droppedFrom, -1);
	auto sources = std::vector<int>();
	auto targets = std::vector<int>();
	for (auto square = 0; square != 64; ++square) {
		const auto was = old.at(square);
		const auto is = now.at(square);
		if (Same(was, is)) {
			continue;
		} else if (was.piece != Chess::Piece::None) {
			sources.push_back(square);
		}
		if (is.piece != Chess::Piece::None) {
			targets.push_back(square);
		}
	}
	// One move changes two squares at most: more is a jump in the game.
	if (targets.empty() || targets.size() > 2 || anim::Disabled()) {
		return;
	}
	_flying.clear();
	_fading.clear();
	for (const auto to : targets) {
		const auto is = now.at(to);
		auto best = -1;
		for (const auto from : sources) {
			const auto was = old.at(from);
			const auto pawn = (was.piece == Chess::Piece::Pawn);
			const auto gone = ranges::contains(
				_flying,
				from,
				&Fly::from);
			if (was.color != is.color || gone) {
				continue;
			} else if (was.piece == is.piece) {
				best = from;
				break;
			} else if (pawn && best < 0) {
				best = from;
			}
		}
		if (best >= 0 && best != dropped) {
			_flying.push_back({ old.at(best), is, best, to });
		}
		if (old.at(to).piece != Chess::Piece::None) {
			_fading.push_back({ to, old.at(to) });
		}
	}
	for (const auto from : sources) {
		// A pawn taken in passing stands beside the moved one.
		const auto empty = (now.at(from).piece == Chess::Piece::None);
		const auto left = ranges::contains(_flying, from, &Fly::from);
		if (empty && !left && from != dropped) {
			_fading.push_back({ from, old.at(from) });
		}
	}
	_moveAnimation.start(
		[=] { update(); },
		0.,
		1.,
		kMoveDuration,
		anim::easeOutCirc);
}

void ChessWidget::updateHistory() {
	const auto &room = Game().room;
	if (_recordVersion == room.version) {
		return;
	}
	_recordVersion = room.version;
	auto uci = std::vector<std::string>();
	for (const auto &value : room.state.value(u"moves"_q).toArray()) {
		uci.push_back(value.toString().toStdString());
	}
	const auto before = plies();
	_record = Chess::Replay(uci);
	if (viewing() && plies() > before) {
		// The game went on while an earlier position is looked at.
		_unseen = true;
	}
	auto parts = QStringList();
	for (auto i = 0; i != plies(); ++i) {
		const auto text = moveText(i, true);
		parts.push_back((i % 2)
			? text
			: u"%1. %2"_q.arg(i / 2 + 1).arg(text));
	}
	_movesText = parts.join(' ');
}

bool ChessWidget::reviewing() const {
	const auto &room = Game().room;
	// A running online game gets no engine: it would play for the user.
	const auto fair = room.over() || PracticeRoom(room);
	return PrefsRef().look.analysis && fair && room.game == u"chess"_q;
}

void ChessWidget::stopReview() {
	if (const auto stop = base::take(_reviewStop)) {
		stop->store(true);
	}
}

void ChessWidget::updateReview() {
	if (!reviewing()) {
		stopReview();
		_lines.clear();
		_reviewed.clear();
		_hint = false;
		return;
	}
	const auto &moves = _record.moves;
	const auto count = plies() + 1;
	if (_reviewed == moves && int(_lines.size()) == count) {
		return;
	}
	// The positions before the first changed move keep their lines.
	auto same = 0;
	const auto most = int(std::min(_reviewed.size(), moves.size()));
	while (same != most && _reviewed[same] == moves[same]) {
		++same;
	}
	stopReview();
	_lines.resize(std::min(int(_lines.size()), same + 1));
	_lines.resize(count);
	_reviewed = moves;
	// The last two positions first: they grade the newest move.
	auto order = std::vector<int>();
	for (auto i = count; i != std::max(count - 2, 0);) {
		order.push_back(--i);
	}
	for (auto i = 0; i < count - 2; ++i) {
		order.push_back(i);
	}
	auto tasks = std::vector<std::pair<int, Chess::Position>>();
	for (const auto index : order) {
		if (!_lines[index]) {
			tasks.emplace_back(index, _record.positions[index]);
		}
	}
	if (tasks.empty()) {
		return;
	}
	const auto stop = std::make_shared<std::atomic<bool>>(false);
	_reviewStop = stop;
	const auto apply = [=](int index, Chess::Line line) {
		if (_reviewStop == stop && index < int(_lines.size())) {
			_lines[index] = line;
			refresh();
		}
	};
	const auto report = crl::guard(this, apply);
	crl::async([=, tasks = std::move(tasks)] {
		for (const auto &[index, position] : tasks) {
			auto limits = Chess::Limits();
			limits.stop = stop.get();
			const auto line = Chess::Search(position, limits);
			if (stop->load()) {
				return;
			}
			const auto ply = index;
			crl::on_main([=] { report(ply, line); });
		}
	});
}

std::optional<Chess::Line> ChessWidget::lineAt(int ply) const {
	return (ply >= 0 && ply < int(_lines.size()))
		? _lines[ply]
		: std::nullopt;
}

std::optional<double> ChessWidget::lossOf(int index) const {
	const auto before = lineAt(index);
	const auto after = lineAt(index + 1);
	if (!before || !after || index < 0 || index >= plies()) {
		return std::nullopt;
	}
	return Chess::LossOf(before->score, -after->score);
}

std::optional<Chess::Grade> ChessWidget::gradeOf(int index) const {
	const auto loss = lossOf(index);
	if (!loss) {
		return std::nullopt;
	}
	const auto engine = (_record.moves[index] == _lines[index]->best);
	return Chess::GradeOf(*loss, engine);
}

QString ChessWidget::reviewText() const {
	const auto index = shownPly() - 1;
	const auto grade = gradeOf(index);
	if (!grade) {
		return QString();
	}
	const auto best = _lines[index]->best;
	const auto worse = (*grade != Chess::Grade::Best);
	const auto better = worse && (best.from >= 0);
	const auto san = better
		? Chess::ToSan(_record.positions[index], best)
		: std::string();
	return san.empty()
		? GradeName(*grade)
		: Tr("%1 · лучше %2", "%1 · better %2").arg(
			GradeName(*grade),
			QString::fromStdString(san));
}

QString ChessWidget::moveText(int index, bool full) const {
	const auto text = QString::fromStdString(_record.san[index]);
	const auto move = _record.moves[index];
	const auto piece = _record.positions[index].at(move.from).piece;
	const auto lettered = (piece != Chess::Piece::Pawn)
		&& !text.startsWith('O');
	// The list draws the piece itself in place of its letter.
	return (full || !lettered) ? text : text.mid(1);
}

void ChessWidget::updateTaken() {
	_lost[0].clear();
	_lost[1].clear();
	const auto till = shownPly();
	for (auto i = 0; i != till; ++i) {
		if (_record.taken[i] != Chess::Piece::None) {
			// White moves on even plies and takes black pieces.
			_lost[(i % 2) ? 0 : 1].push_back(_record.taken[i]);
		}
	}
	for (auto &list : _lost) {
		ranges::sort(list, std::greater<>());
	}
}

void ChessWidget::showPly(int ply) {
	const auto count = plies();
	const auto follow = (ply < 0)
		|| (ply >= count && Game().room.active());
	_viewPly = follow ? -1 : std::min(ply, count);
	if (follow) {
		_unseen = false;
	}
	_selected = -1;
	_targets.clear();
	_promotion = std::nullopt;
	_dragFrom = -1;
	_dragging = false;
	refresh();
}

void ChessWidget::stepPly(int by) {
	showPly(Chess::StepPly(shownPly(), plies(), by));
}

bool ChessWidget::handleKey(not_null<QKeyEvent*> e) {
	switch (e->key()) {
	case Qt::Key_Left: stepPly(-1); return true;
	case Qt::Key_Right: stepPly(1); return true;
	case Qt::Key_Home: showPly(0); return true;
	case Qt::Key_End: showPly(plies()); return true;
	}
	return false;
}

void ChessWidget::firePremove() {
	const auto set = base::take(_premove);
	// The widget is in the middle of its layout: the move goes after it.
	InvokeQueued(this, [=] {
		const auto move = turnIsMine()
			? Chess::DuePremove(live(), set)
			: std::nullopt;
		if (move) {
			send(*move);
		} else {
			refresh();
		}
	});
}

void ChessWidget::copyPgn() {
	const auto &room = Game().room;
	const auto &owner = controller()->session().data();
	const auto name = [&](bool white) {
		const auto user = owner.userLoaded(UserId(userOf(white)));
		return (user ? user->name() : u"?"_q).toStdString();
	};
	const auto whiteWon = (room.winner == u"host"_q) == hostWhite();
	const auto result = !room.over()
		? "*"
		: room.winner.isEmpty()
		? "1/2-1/2"
		: whiteWon
		? "1-0"
		: "0-1";
	const auto date = LocalRoom(room)
		? QDateTime::fromMSecsSinceEpoch(room.serverNow)
		: QDateTime::currentDateTime();
	const auto tags = Chess::PgnTags{
		.white = name(true),
		.black = name(false),
		.date = date.toString(u"yyyy.MM.dd"_q).toStdString(),
		.result = result,
	};
	const auto pgn = Chess::ToPgn(_record, tags);
	QGuiApplication::clipboard()->setText(QString::fromStdString(pgn));
	showError(Tr("Запись партии скопирована (PGN)", "PGN is copied"));
}

void ChessWidget::makeEdit() {
	const auto &room = Game().room;
	const auto &last = _record.positions.back();
	const auto over = last.inCheck() && last.legalMoves().empty();
	const auto draw = room.winner.isEmpty();
	const auto white = (room.winner == u"host"_q) == hostWhite();
	const auto stopped = draw && (room.reason == u"abandoned"_q);
	Chess::ShowEdit(controller()->uiShow(), {
		.record = _record,
		.lines = _lines,
		.flipped = !playingWhite(),
		.ending = stopped
			? Chess::Ending::Stopped
			: draw
			? Chess::Ending::Draw
			: over
			? Chess::Ending::Mate
			: (room.reason == u"timeout"_q)
			? Chess::Ending::Timeout
			: Chess::Ending::Resign,
		.winner = white ? Chess::Color::White : Chess::Color::Black,
		.title = ResultTitle(room),
		.score = stopped
			? QString()
			: draw
			? u"\u00BD\u2013\u00BD"_q
			: white
			? u"1\u20130"_q
			: u"0\u20131"_q,
	});
}

void ChessWidget::relayout() {
	const auto &room = Game().room;
	if (_roomId != room.id) {
		resetForRoom();
	}
	if (_pendingVersion != room.version) {
		_pending = std::nullopt;
	}
	updateHistory();
	updateReview();
	const auto archive = LocalRoom(room) && !PracticeRoom(room);
	if (archive && !std::exchange(_archiveOpened, true)) {
		// A past game opens on its last position, not on the result.
		_viewPly = plies();
	}
	if (!room.active()) {
		_premove = std::nullopt;
	}
	const auto mine = myTurn();
	if (!mine && !canPremove()) {
		_selected = -1;
		_dragFrom = -1;
		_dragging = false;
	}
	if (!mine) {
		_targets.clear();
		_promotion = std::nullopt;
	} else if (_selected >= 0 && _targets.empty()) {
		// The piece was chosen ahead of the turn: it gets its moves.
		_targets = position().legalMovesFrom(_selected);
	}
	if (_premove && turnIsMine()) {
		firePremove();
	}
	updateTaken();
	animateTo(position());
	if (room.over() && !std::exchange(_saved, true)) {
		SaveChessGame(room);
	}
	if (room.over() && !std::exchange(_overShown, true)) {
		_resultAnimation.start(
			[=] { update(); },
			0.,
			1.,
			kShowDuration,
			anim::easeOutCirc);
	}
	const auto pad = Scaled(12);
	const auto player = Scaled(36);
	const auto column = Scaled(kColumnWidth);
	const auto least = 8 * Scaled(kWideSquare);
	_wide = (width() >= least + column + 3 * pad)
		&& (height() >= least + pad + Scaled(70));
	const auto footer = Scaled(_wide ? 70 : 90);
	const auto above = _wide ? pad : player;
	const auto beside = _wide ? (column + pad) : 0;
	const auto areaWidth = width() - 2 * pad - beside;
	const auto areaHeight = height()
		- above
		- footer
		- (_wide ? 0 : player);
	_square = std::max(std::min(areaWidth, areaHeight) / 8, 0);
	const auto board = _square * 8;
	const auto left = _wide && PrefsRef().look.columnLeft;
	// The board and the column stand together in the middle.
	const auto group = board + (_wide ? (column + pad) : 0);
	const auto start = (width() - group) / 2;
	_board = QRect(
		start + (left ? (column + pad) : 0),
		above + std::max((areaHeight - board) / 2, 0),
		board,
		board);
	_below = _board.y() + board + (_wide ? Scaled(4) : player);
	_column = _wide
		? QRect(
			left ? start : (_board.x() + board + pad),
			_board.y(),
			column,
			board)
		: QRect();
	layoutColumn();
	const auto wide = std::min(
		_wide ? board : (width() - 2 * pad),
		Scaled(320));
	const auto center = _wide ? _board.center().x() : (width() / 2);
	const auto row = QRect(
		center - wide / 2,
		_below + Scaled(_wide ? 28 : 48),
		wide,
		Scaled(32));
	if (_promotion) {
		addPromotionButtons();
	}
	if (viewing()) {
		const auto skip = Scaled(8);
		const auto half = (row.width() - skip) / 2;
		const auto hint = reviewing() ? half : 0;
		if (hint) {
			buttons().add({
				.rect = row.adjusted(0, 0, -half - skip, 0),
				.text = Tr("Лучший ход", "The best move"),
				.click = [=] {
					_hint = !_hint;
					refresh();
				},
				.selected = _hint,
			});
		}
		const auto shift = hint ? (hint + skip) : 0;
		buttons().add({
			.rect = row.adjusted(shift, 0, 0, 0),
			.text = room.active()
				? Tr("К текущей позиции", "To the game")
				: Tr("К итогу партии", "To the result"),
			.click = [=] { showPly(-1); },
			.primary = true,
		});
	} else if (PracticeRoom(room) && room.active()) {
		addPracticeButtons(row);
	} else if (room.waiting() && room.host == selfId()) {
		buttons().add({
			.rect = row,
			.text = Tr(
				"Отменить приглашение",
				"Cancel the invitation"),
			.click = [=] { changeRoom(u"cancel"_q); },
			.danger = true,
		});
	} else if (room.active() && !role().isEmpty()) {
		addActiveButtons(row);
	} else if (room.over()) {
		addResultButtons();
		if (plies()) {
			buttons().add({
				.rect = row,
				.text = Tr("Сделать эдит из партии", "Make a video edit"),
				.click = [=] { makeEdit(); },
			});
		}
	}
}

void ChessWidget::addPracticeButtons(QRect row) {
	const auto skip = Scaled(6);
	const auto each = (row.width() - 2 * skip) / 3;
	const auto session = &controller()->session();
	auto rect = QRect(row.x(), row.y(), each, row.height());
	if (reviewing()) {
		buttons().add({
			.rect = rect,
			.text = Tr("Подсказка", "A hint"),
			.click = [=] {
				_hint = !_hint;
				refresh();
			},
			.selected = _hint,
		});
	}
	rect.translate(each + skip, 0);
	buttons().add({
		.rect = rect,
		.text = Tr("Ход назад", "Take back"),
		.click = [] { PracticeUndo(); },
		.disabled = !plies(),
	});
	rect.translate(each + skip, 0);
	buttons().add({
		.rect = rect,
		.text = Tr("Заново", "Restart"),
		.click = [=] { StartPractice(session); },
		.disabled = !plies(),
	});
}

void ChessWidget::addNavigation(QRect row, bool withPgn) {
	// The PGN button is as wide as two of the others.
	const auto count = withPgn ? 6 : 4;
	const auto gap = Scaled(4);
	const auto each = (row.width() - (count - 1) * gap) / count;
	const auto ply = shownPly();
	const auto last = plies();
	auto left = row.x();
	auto wide = each;
	const auto add = [&](QString text, Fn<void()> click, bool off) {
		buttons().add({
			.rect = QRect(left, row.y(), wide, row.height()),
			.text = text,
			.click = std::move(click),
			.disabled = off,
		});
		left += wide + gap;
	};
	add(u"\u00AB"_q, [=] { showPly(0); }, ply <= 0);
	add(u"\u2039"_q, [=] { stepPly(-1); }, ply <= 0);
	add(u"\u203A"_q, [=] { stepPly(1); }, ply >= last);
	add(u"\u00BB"_q, [=] { showPly(plies()); }, ply >= last);
	if (withPgn) {
		wide = 2 * each + gap;
		add(u"PGN"_q, [=] { copyPgn(); }, !last);
	}
}

void ChessWidget::layoutColumn() {
	const auto gap = Scaled(6);
	if (!_wide) {
		_cards[0] = _cards[1] = _list = QRect();
		const auto side = Scaled(22);
		const auto wide = 6 * side + 5 * Scaled(4);
		const auto row = QRect(
			width() - Scaled(12) - wide,
			_below + Scaled(21),
			wide,
			side);
		addNavigation(row, true);
		return;
	}
	const auto card = Scaled(kCardHeight);
	const auto navigation = Scaled(26);
	_cards[0] = QRect(_column.x(), _column.y(), _column.width(), card);
	_cards[1] = _cards[0].translated(0, _column.height() - card);
	const auto row = QRect(
		_column.x(),
		_cards[1].y() - gap - navigation,
		_column.width(),
		navigation);
	const auto top = _cards[0].y() + card + gap;
	_list = QRect(
		_column.x(),
		top,
		_column.width(),
		std::max(row.y() - gap - top, 0));
	addNavigation(row, true);
	const auto height = Scaled(kMoveRow);
	const auto ply = shownPly();
	if (std::exchange(_listPly, ply) != ply && _list.height() >= height) {
		// The shown move is kept in sight.
		const auto line = ((std::max(ply, 1) - 1) / 2) * height;
		_listScroll = std::clamp(
			_listScroll,
			line + height - _list.height(),
			line);
	}
	const auto rows = (plies() + 1) / 2;
	const auto most = std::max(rows * height - _list.height(), 0);
	_listScroll = std::clamp(_listScroll, 0, most);
}

int ChessWidget::plyAt(QPoint point) const {
	if (!_wide || !_list.contains(point)) {
		return -1;
	}
	const auto number = Scaled(kMoveNumber);
	const auto cell = (_list.width() - number) / 2;
	const auto x = point.x() - _list.x() - number;
	const auto y = point.y() - _list.y() + _listScroll;
	if (x < 0 || cell <= 0) {
		return -1;
	}
	const auto index = (y / Scaled(kMoveRow)) * 2 + std::min(x / cell, 1);
	return (index < plies()) ? (index + 1) : -1;
}

QRect ChessWidget::resultRect() const {
	const auto wide = std::min(_board.width() - Scaled(16), Scaled(280));
	const auto full = Scaled(reviewing() ? 206 : 136);
	const auto tall = std::min(_board.height() - Scaled(16), full);
	return QRect(
		_board.x() + (_board.width() - wide) / 2,
		_board.y() + (_board.height() - tall) / 2,
		wide,
		tall);
}

void ChessWidget::addResultButtons() {
	const auto card = resultRect();
	const auto pad = Scaled(12);
	const auto skip = Scaled(8);
	const auto height = Scaled(32);
	const auto top = card.y() + card.height() - pad - height;
	const auto practice = PracticeRoom(Game().room);
	const auto session = &controller()->session();
	const auto played = practice
		|| (!role().isEmpty()
			&& !LocalRoom(Game().room)
			&& (Game().room.status == u"finished"_q));
	const auto full = card.width() - 2 * pad;
	const auto each = played ? ((full - skip) / 2) : full;
	auto left = card.x() + pad;
	if (played) {
		buttons().add({
			.rect = QRect(left, top, each, height),
			.text = practice
				? Tr("Заново", "Restart")
				: Tr("Реванш", "Rematch"),
			.click = [=] {
				if (practice) {
					StartPractice(session);
				} else {
					rematch();
				}
			},
			.primary = true,
			.disabled = _rematching,
		});
		left += each + skip;
	}
	buttons().add({
		.rect = QRect(left, top, each, height),
		.text = Tr("В меню игр", "Games menu"),
		.click = [] { ShowLobby(); },
		.primary = !played,
	});
}

void ChessWidget::paintPlayer(
		QPainter &p,
		const Palette &palette,
		QRect row,
		bool white) {
	const auto moves = movesNow(white);
	const auto dot = Scaled(12);
	const auto dotRect = QRect(
		row.x(),
		row.y() + (row.height() - dot) / 2,
		dot,
		dot);
	p.setPen(QPen(palette.subFg, 1.));
	p.setBrush(white ? palette.pieceLight : palette.pieceDark);
	p.drawEllipse(dotRect);
	p.setPen(palette.fg);
	const auto font = Font(Scaled(14), moves);
	const auto clock = clockOf(white);
	const auto name = row.adjusted(
		dot + Scaled(8),
		0,
		clock ? -Scaled(84) : 0,
		0);
	const auto text = QFontMetrics(font).elidedText(
		nameOf(userOf(white)),
		Qt::ElideRight,
		name.width() * 55 / 100);
	p.setFont(font);
	p.drawText(name, Qt::AlignLeft | Qt::AlignVCenter, text);
	const auto used = QFontMetrics(font).horizontalAdvance(text);
	const auto taken = name.adjusted(used + Scaled(8), 0, 0, 0);
	paintTaken(p, palette, taken, white);
	const auto box = QRect(
		row.x() + row.width() - Scaled(76),
		row.y() + Scaled(5),
		Scaled(76),
		row.height() - Scaled(10));
	paintClock(p, palette, box, white);
}

void ChessWidget::paintClock(
		QPainter &p,
		const Palette &palette,
		QRect box,
		bool white) {
	const auto clock = clockOf(white);
	if (!clock) {
		return;
	}
	const auto moves = movesNow(white);
	p.setPen(Qt::NoPen);
	const auto low = (*clock < kLowClock);
	// The last seconds tick: the box flashes at the start of each one.
	const auto beat = 1. - ((*clock % 1000) / 1000.);
	const auto fill = (moves && low)
		? Mix(palette.danger, palette.accent, beat)
		: moves
		? palette.accent
		: _wide
		? palette.bg
		: palette.bgOver;
	p.setBrush(fill);
	p.drawRoundedRect(box, Scaled(6), Scaled(6));
	p.setPen(moves
		? palette.accentFg
		: low
		? palette.danger
		: palette.fg);
	p.setFont(Font(Scaled(14), true));
	p.drawText(box, Qt::AlignCenter, ClockText(*clock));
}

void ChessWidget::paintCard(
		QPainter &p,
		const Palette &palette,
		QRect card,
		bool white) {
	const auto moves = movesNow(white);
	const auto pad = Scaled(8);
	const auto radius = Rounding(palette, card.height());
	p.setPen(Qt::NoPen);
	p.setBrush(palette.bgOver);
	p.drawRoundedRect(card, radius, radius);
	const auto side = Scaled(36);
	const auto photo = QRect(
		card.x() + pad + Scaled(2),
		card.y() + (card.height() - side) / 2,
		side,
		side);
	const auto userId = userOf(white);
	const auto &owner = controller()->session().data();
	const auto user = userId ? owner.userLoaded(UserId(userId)) : nullptr;
	if (user) {
		user->paintUserpic(
			p,
			_userpics[white ? 0 : 1],
			photo.x(),
			photo.y(),
			side,
			true);
	} else {
		p.setBrush(palette.subFg);
		p.drawEllipse(photo);
	}
	// The ring shows whose move it is, the dot shows the color.
	const auto ring = Scaled(2);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(moves ? palette.accent : palette.bg, ring));
	p.drawEllipse(photo.adjusted(-ring, -ring, ring, ring));
	const auto dot = Scaled(11);
	p.setPen(QPen(palette.bgOver, 1.5));
	p.setBrush(white ? palette.pieceLight : palette.pieceDark);
	p.drawEllipse(
		photo.x() + side - dot + ring,
		photo.y() + side - dot + ring,
		dot,
		dot);
	const auto left = photo.x() + side + pad + ring;
	const auto right = card.x() + card.width() - pad;
	const auto clock = clockOf(white);
	const auto clockWidth = clock ? Scaled(58) : 0;
	const auto font = Font(Scaled(14), moves);
	const auto name = QRect(
		left,
		card.y() + pad - Scaled(2),
		right - left - clockWidth - (clock ? pad : 0),
		Scaled(22));
	p.setPen(palette.fg);
	p.setFont(font);
	p.drawText(
		name,
		Qt::AlignLeft | Qt::AlignVCenter,
		QFontMetrics(font).elidedText(
			nameOf(userId),
			Qt::ElideRight,
			name.width()));
	paintClock(
		p,
		palette,
		QRect(right - clockWidth, name.y(), clockWidth, Scaled(22)),
		white);
	// This side took the pieces of the other color.
	auto lead = 0;
	for (const auto piece : _lost[white ? 1 : 0]) {
		lead += Worth(piece);
	}
	for (const auto piece : _lost[white ? 0 : 1]) {
		lead -= Worth(piece);
	}
	const auto leadWidth = (lead > 0) ? Scaled(26) : 0;
	const auto taken = QRect(
		left,
		name.y() + name.height() + Scaled(2),
		right - left - leadWidth,
		Scaled(20));
	paintTaken(p, palette, taken, white);
	if (lead > 0) {
		p.setPen(palette.subFg);
		p.setFont(Font(Scaled(12), true));
		const auto box = QRect(
			right - leadWidth,
			taken.y(),
			leadWidth,
			taken.height());
		p.drawText(
			box,
			Qt::AlignRight | Qt::AlignVCenter,
			u"+%1"_q.arg(lead));
	}
}

void ChessWidget::paintMoves(QPainter &p, const Palette &palette) {
	const auto radius = Rounding(palette, Scaled(kCardHeight));
	p.setPen(Qt::NoPen);
	p.setBrush(palette.bgOver);
	p.drawRoundedRect(_list, radius, radius);
	if (!plies()) {
		p.setPen(palette.subFg);
		p.setFont(Font(Scaled(13)));
		p.drawText(
			_list,
			Qt::AlignCenter,
			Tr("Ходов пока нет", "No moves yet"));
		return;
	}
	const auto height = Scaled(kMoveRow);
	const auto number = Scaled(kMoveNumber);
	const auto cell = (_list.width() - number) / 2;
	const auto icon = Scaled(16);
	const auto pad = Scaled(4);
	const auto current = shownPly() - 1;
	const auto hovered = plyAt(cursor()) - 1;
	p.save();
	p.setClipRect(_list.adjusted(0, pad / 2, 0, -pad / 2));
	for (auto i = 0; i != plies(); ++i) {
		const auto top = _list.y() + (i / 2) * height - _listScroll;
		if (top + height < _list.y() || top > _list.bottom()) {
			continue;
		}
		if (i % 2 == 0) {
			p.setPen(palette.subFg);
			p.setFont(Font(Scaled(12)));
			p.drawText(
				QRect(_list.x(), top, number - pad, height),
				Qt::AlignRight | Qt::AlignVCenter,
				QString::number(i / 2 + 1) + '.');
		}
		const auto rect = QRect(
			_list.x() + number + (i % 2) * cell,
			top,
			cell,
			height).adjusted(1, 2, -3, -2);
		if (i == current || i == hovered) {
			p.setPen(Qt::NoPen);
			const auto now = (i == current);
			p.setBrush(now ? palette.accent : palette.bg);
			p.drawRoundedRect(rect, Scaled(5), Scaled(5));
		}
		const auto move = _record.moves[i];
		const auto piece = _record.positions[i].at(move.from).piece;
		PaintPiece(
			p,
			QRectF(
				rect.x() + pad,
				rect.y() + (rect.height() - icon) / 2,
				icon,
				icon),
			piece,
			(i % 2) ? Chess::Color::Black : Chess::Color::White,
			palette);
		p.setPen((i == current) ? palette.accentFg : palette.fg);
		p.setFont(Font(Scaled(13), i == current));
		p.drawText(
			rect.adjusted(2 * pad + icon, 0, 0, 0),
			Qt::AlignLeft | Qt::AlignVCenter,
			moveText(i, false));
		if (const auto grade = gradeOf(i)) {
			const auto side = Scaled(14);
			const auto mark = QRectF(
				rect.right() - side - Scaled(2),
				rect.y() + (rect.height() - side) / 2.,
				side,
				side);
			PaintGradeMark(p, mark, *grade, palette);
		}
	}
	p.restore();
}

void ChessWidget::paintScale(QPainter &p, const Palette &palette) {
	const auto line = lineAt(shownPly());
	if (!reviewing() || !line) {
		return;
	}
	const auto whiteMoves = (shownPly() % 2 == 0);
	const auto score = whiteMoves ? line->score : -line->score;
	const auto target = Chess::WinChance(score);
	const auto done = _scaleAnimation.value(1.);
	const auto now = _scaleFrom + (_scaleTo - _scaleFrom) * done;
	if (target != _scaleTo) {
		_scaleFrom = now;
		_scaleTo = target;
		_scaleAnimation.start(
			[=] { update(); },
			0.,
			1.,
			anim::Disabled() ? 0 : kScaleDuration,
			anim::easeOutCirc);
	}
	const auto wide = Scaled(5);
	const auto bar = QRectF(
		_board.x() - Scaled(4) - wide,
		_board.y(),
		wide,
		_board.height());
	const auto part = bar.height() * std::clamp(now, 3., 97.) / 100.;
	// The share of White grows from the side where White sits.
	const auto white = playingWhite()
		? QRectF(bar.x(), bar.bottom() - part, wide, part)
		: QRectF(bar.x(), bar.y(), wide, part);
	auto clip = QPainterPath();
	clip.addRoundedRect(bar, wide / 2., wide / 2.);
	p.save();
	p.setClipPath(clip);
	p.fillRect(bar, palette.pieceDark);
	p.fillRect(white, palette.pieceLight);
	p.restore();
	p.setPen(QPen(palette.subFg, 1.));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(bar, wide / 2., wide / 2.);
}

void ChessWidget::paintGrade(QPainter &p, const Palette &palette) {
	const auto index = shownPly() - 1;
	if (const auto grade = gradeOf(index)) {
		const auto to = _record.moves[index].to;
		const auto square = QRectF(squareRect(to));
		const auto side = _square * 0.44;
		const auto mark = QRectF(
			square.right() - side * 0.8,
			square.y() - side * 0.2,
			side,
			side);
		PaintGradeMark(p, mark, *grade, palette);
	}
	const auto line = _hint ? lineAt(shownPly()) : std::nullopt;
	if (line && line->best.from >= 0) {
		const auto color = WithAlpha(palette.good, 210);
		paintArrow(p, color, line->best.from, line->best.to);
	}
}

void ChessWidget::paintCounts(
		QPainter &p,
		const Palette &palette,
		QRectF row,
		bool white) {
	auto counts = std::array<int, Chess::kGrades>();
	for (auto i = white ? 0 : 1; i < plies(); i += 2) {
		if (const auto grade = gradeOf(i)) {
			++counts[int(*grade)];
		}
	}
	const auto dot = Scaled(10);
	p.setPen(QPen(palette.subFg, 1.));
	p.setBrush(white ? palette.pieceLight : palette.pieceDark);
	p.drawEllipse(QRectF(
		row.x(),
		row.y() + (row.height() - dot) / 2.,
		dot,
		dot));
	const auto left = row.x() + dot + Scaled(6);
	const auto cell = (row.right() - left) / Chess::kGrades;
	const auto side = std::min(double(Scaled(14)), row.height());
	for (auto i = 0; i != Chess::kGrades; ++i) {
		const auto x = left + i * cell;
		const auto mark = QRectF(
			x,
			row.y() + (row.height() - side) / 2.,
			side,
			side);
		PaintGradeMark(p, mark, Chess::Grade(i), palette);
		p.setFont(Font(Scaled(12), true));
		p.setPen(palette.fg);
		const auto text = x + side + Scaled(3);
		p.drawText(
			QRectF(text, row.y(), cell, row.height()),
			Qt::AlignLeft | Qt::AlignVCenter,
			QString::number(counts[i]));
	}
}

void ChessWidget::paintArrow(QPainter &p, QColor color, int from, int to) {
	const auto start = QRectF(squareRect(from)).center();
	const auto end = QRectF(squareRect(to)).center();
	const auto line = QLineF(start, end);
	if (line.length() < 1.) {
		return;
	}
	const auto head = _square * 0.42;
	const auto unit = QPointF(line.dx(), line.dy()) / line.length();
	const auto across = QPointF(-unit.y(), unit.x());
	const auto neck = end - unit * head;
	p.setPen(QPen(color, _square * 0.16, Qt::SolidLine, Qt::RoundCap));
	p.drawLine(start + unit * (_square * 0.25), neck);
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	p.drawPolygon(QPolygonF({
		end,
		neck + across * (head * 0.55),
		neck - across * (head * 0.55),
	}));
}

void ChessWidget::paintNotes(QPainter &p, const Palette &palette) {
	const auto color = WithAlpha(palette.accent, 215);
	p.setBrush(Qt::NoBrush);
	for (const auto square : _marks) {
		const auto rect = QRectF(squareRect(square));
		const auto pen = std::max(_square / 12., 1.5);
		const auto cut = pen / 2. + 1.;
		p.setPen(QPen(color, pen));
		p.drawEllipse(rect.adjusted(cut, cut, -cut, -cut));
	}
	for (const auto &[from, to] : _arrows) {
		paintArrow(p, color, from, to);
	}
	const auto aim = squareAt(cursor());
	if (_markFrom >= 0 && aim >= 0 && aim != _markFrom) {
		// The arrow that is drawn right now.
		paintArrow(p, WithAlpha(palette.accent, 140), _markFrom, aim);
	}
	if (_premove) {
		const auto ahead = WithAlpha(palette.good, 200);
		paintArrow(p, ahead, _premove->from, _premove->to);
	}
}

void ChessWidget::paintTaken(
		QPainter &p,
		const Palette &palette,
		QRect row,
		bool white) {
	// The pieces this player took: they are of the other color.
	const auto &list = _lost[white ? 1 : 0];
	const auto side = Scaled(18);
	const auto count = int(list.size());
	if (!count || row.width() < side) {
		return;
	}
	const auto step = std::min(
		side * 6 / 10,
		(row.width() - side) / std::max(count - 1, 1));
	const auto color = white ? Chess::Color::Black : Chess::Color::White;
	auto left = row.x();
	for (const auto piece : list) {
		const auto rect = QRect(
			left,
			row.y() + (row.height() - side) / 2,
			side,
			side);
		PaintPiece(p, rect, piece, color, palette);
		left += std::max(step, 1);
	}
}

void ChessWidget::paintMarks(
		QPainter &p,
		const Palette &palette,
		const Chess::Position &now) {
	const auto last = Game().room.state.value(u"last"_q).toString();
	const auto ply = shownPly();
	const auto move = !viewing()
		? Chess::FromUci(last.toStdString())
		: (ply > 0)
		? std::make_optional(_record.moves[ply - 1])
		: std::nullopt;
	if (move) {
		const auto color = WithAlpha(palette.accent, 90);
		p.fillRect(squareRect(move->from), color);
		p.fillRect(squareRect(move->to), color);
	}
	if (_premove) {
		const auto color = WithAlpha(palette.good, 120);
		p.fillRect(squareRect(_premove->from), color);
		p.fillRect(squareRect(_premove->to), color);
	}
	if (_selected >= 0) {
		p.fillRect(
			squareRect(_selected),
			WithAlpha(palette.accent, 150));
	}
	if (now.inCheck()) {
		const auto square = now.kingSquare(now.turn());
		const auto king = QRectF(squareRect(square));
		const auto reach = king.width() * 0.7;
		auto glow = QRadialGradient(king.center(), reach);
		glow.setColorAt(0., WithAlpha(palette.danger, 230));
		glow.setColorAt(0.6, WithAlpha(palette.danger, 150));
		glow.setColorAt(1., WithAlpha(palette.danger, 0));
		p.fillRect(king, glow);
	}
}

void ChessWidget::paintSquares(QPainter &p, const Palette &palette) {
	const auto flipped = !playingWhite();
	const auto font = Font(std::max(_square / 5, 1), true);
	const auto pad = std::max(_square / 14, 1);
	p.setFont(font);
	for (auto square = 0; square != 64; ++square) {
		const auto dark = ((square % 8) + (square / 8)) % 2 == 0;
		const auto rect = squareRect(square);
		p.fillRect(
			rect,
			dark ? palette.darkSquare : palette.lightSquare);
		const auto file = square % 8;
		const auto rank = square / 8;
		const auto inner = rect.adjusted(pad, 0, -pad, 0);
		p.setPen(dark ? palette.lightSquare : palette.darkSquare);
		if (rank == (flipped ? 7 : 0)) {
			p.drawText(
				inner,
				Qt::AlignRight | Qt::AlignBottom,
				QString(QChar('a' + file)));
		}
		if (file == (flipped ? 7 : 0)) {
			p.drawText(
				inner,
				Qt::AlignLeft | Qt::AlignTop,
				QString::number(rank + 1));
		}
	}
}

void ChessWidget::paintPieces(
		QPainter &p,
		const Palette &palette,
		const Chess::Position &now) {
	const auto moving = _moveAnimation.animating();
	const auto progress = _moveAnimation.value(1.);
	for (auto square = 0; square != 64; ++square) {
		const auto flies = moving
			&& ranges::contains(_flying, square, &Fly::to);
		const auto held = _dragging && (square == _dragFrom);
		if (flies || held) {
			continue;
		}
		const auto cell = now.at(square);
		PaintPiece(
			p,
			squareRect(square),
			cell.piece,
			cell.color,
			palette);
	}
	if (!moving) {
		return;
	}
	const auto opacity = p.opacity();
	for (const auto &[square, cell] : _fading) {
		// A taken piece shrinks into its square and fades.
		const auto rect = QRectF(squareRect(square));
		const auto cut = rect.width() * progress * 0.3;
		p.setOpacity(opacity * (1. - progress));
		PaintPiece(
			p,
			rect.adjusted(cut, cut, -cut, -cut),
			cell.piece,
			cell.color,
			palette);
	}
	p.setOpacity(opacity);
	for (const auto &fly : _flying) {
		const auto from = QRectF(squareRect(fly.from));
		const auto to = QRectF(squareRect(fly.to));
		const auto shift = (to.topLeft() - from.topLeft()) * progress;
		const auto promoted = (fly.was.piece != fly.now.piece);
		const auto cell = (promoted && progress < kPromoteAt)
			? fly.was
			: fly.now;
		// The new piece pops out of the pawn.
		const auto pop = (promoted && progress >= kPromoteAt)
			? ((1. - progress) / (1. - kPromoteAt))
			: 0.;
		const auto grow = from.width() * pop * 0.2;
		const auto place = from.translated(shift);
		PaintPiece(
			p,
			place.adjusted(-grow, -grow, grow, grow),
			cell.piece,
			cell.color,
			palette);
	}
}

void ChessWidget::paintResult(QPainter &p, const Palette &palette) {
	const auto &room = Game().room;
	const auto shown = _resultAnimation.value(1.);
	const auto card = QRectF(resultRect()).translated(
		0,
		(1. - shown) * Scaled(12));
	p.setOpacity(shown);
	p.setPen(Qt::NoPen);
	p.setBrush(WithAlpha(palette.bg, 245));
	const auto radius = Rounding(palette, Scaled(84));
	p.drawRoundedRect(card, radius, radius);
	const auto won = !role().isEmpty() && (room.winner == role());
	const auto pad = Scaled(12);
	const auto title = QRectF(
		card.x() + pad,
		card.y() + pad,
		card.width() - 2 * pad,
		Scaled(30));
	p.setPen(won ? palette.good : palette.fg);
	p.setFont(Font(Scaled(20), true));
	p.drawText(title, Qt::AlignCenter, ResultTitle(room));
	p.setPen(palette.subFg);
	p.setFont(Font(Scaled(13)));
	p.drawText(
		title.translated(0, Scaled(30)),
		Qt::AlignCenter,
		PracticeRoom(room)
			? Tr("Доска для разбора", "A practice board")
			: StatusText(room, selfId()));
	if (reviewing()) {
		// How exact each side was, by the mean loss of its moves.
		auto sums = std::array<double, 2>();
		auto moves = std::array<int, 2>();
		for (auto i = 0; i != plies(); ++i) {
			if (const auto loss = lossOf(i)) {
				sums[i % 2] += Chess::AccuracyOf(*loss);
				++moves[i % 2];
			}
		}
		auto ready = 0;
		for (const auto &line : _lines) {
			ready += line ? 1 : 0;
		}
		const auto percent = [&](int side) {
			const auto count = std::max(moves[side], 1);
			const auto mean = sums[side] / count;
			return int(base::SafeRound(mean));
		};
		const auto total = int(_lines.size());
		const auto going = Tr("Разбор: %1 из %2", "Review: %1 of %2");
		const auto text = (ready < total)
			? going.arg(ready).arg(total)
			: Tr(
				"Точность: белые %1% · чёрные %2%",
				"Accuracy: White %1% · Black %2%").arg(
					percent(0)).arg(percent(1));
		const auto line = title.translated(0, Scaled(54));
		p.setPen(palette.fg);
		p.setFont(Font(Scaled(13), true));
		p.drawText(line, Qt::AlignCenter, text);
		const auto row = QRectF(
			line.x(),
			line.y() + Scaled(30),
			line.width(),
			Scaled(18));
		paintCounts(p, palette, row, true);
		paintCounts(p, palette, row.translated(0, Scaled(20)), false);
	}
	p.setOpacity(1.);
}

void ChessWidget::paintContent(QPainter &p, const Palette &palette) {
	auto hq = PainterHighQualityEnabler(p);
	const auto now = position();
	const auto white = playingWhite();
	const auto player = Scaled(36);
	const auto top = QRect(
		_board.x(),
		_board.y() - player,
		_board.width(),
		player);
	if (_wide) {
		paintCard(p, palette, _cards[0], !white);
		paintCard(p, palette, _cards[1], white);
		paintMoves(p, palette);
	} else {
		paintPlayer(p, palette, top, !white);
		paintPlayer(
			p,
			palette,
			top.translated(0, player + _board.height()),
			white);
	}

	const auto &room = Game().room;
	const auto shown = _showAnimation.value(1.);
	const auto result = room.over() && !viewing();
	const auto dimmed = room.waiting() ? 0.45 : result ? 0.6 : 1.;
	const auto radius = Rounding(palette, Scaled(84));
	auto frame = QPainterPath();
	frame.addRoundedRect(QRectF(_board), radius, radius);
	p.save();
	p.setClipPath(frame);
	p.setOpacity(dimmed * shown);
	paintSquares(p, palette);
	paintMarks(p, palette, now);
	p.restore();
	// The pieces rise into their places while the board appears.
	p.setOpacity(dimmed * shown);
	p.translate(0, (1. - shown) * _square / 3.);
	paintPieces(p, palette, now);
	p.translate(0, -(1. - shown) * _square / 3.);
	p.setPen(Qt::NoPen);
	for (const auto &move : _targets) {
		const auto rect = QRectF(squareRect(move.to));
		const auto taken
			= (now.at(move.to).piece != Chess::Piece::None);
		const auto radius = rect.width() * (taken ? 0.46 : 0.16);
		p.setBrush(WithAlpha(palette.accent, taken ? 110 : 190));
		p.drawEllipse(rect.center(), radius, radius);
	}
	p.setOpacity(1.);
	paintScale(p, palette);
	if (!result) {
		paintGrade(p, palette);
	}
	paintNotes(p, palette);
	if (_dragging && _dragFrom >= 0) {
		// The piece in the hand is a little bigger than on the board.
		const auto cell = now.at(_dragFrom);
		const auto side = _square * 1.15;
		const auto rect = QRectF(
			cursor().x() - side / 2.,
			cursor().y() - side / 2.,
			side,
			side);
		PaintPiece(p, rect, cell.piece, cell.color, palette);
	}
	if (_promotion) {
		p.fillRect(_board, WithAlpha(palette.bg, 170));
	}
	if (result) {
		paintResult(p, palette);
	}
	p.setPen(viewing() ? palette.accent : palette.subFg);
	p.setFont(Font(Scaled(13), viewing()));
	const auto status = _wide
		? QRect(_board.x(), _below, _board.width(), Scaled(24))
		: QRect(0, _below, width(), Scaled(24));
	p.drawText(status, Qt::AlignCenter, statusText(now));
	if (_wide) {
		return;
	}
	// The last moves stay in sight: the line is cut on the left.
	const auto pad = Scaled(12);
	const auto taken = 6 * Scaled(22) + 6 * Scaled(4);
	const auto moves = status.translated(0, Scaled(20)).adjusted(
		pad,
		0,
		-pad - taken,
		0);
	const auto font = Font(Scaled(12));
	p.setPen(palette.subFg);
	p.setFont(font);
	p.drawText(
		moves,
		Qt::AlignLeft | Qt::AlignVCenter,
		QFontMetrics(font).elidedText(
			_movesText,
			Qt::ElideLeft,
			moves.width()));
}

bool ChessWidget::clickable(QPoint point) const {
	const auto plays = myTurn() || canPremove();
	return (plays && squareAt(point) >= 0) || (plyAt(point) > 0);
}

void ChessWidget::choose(const Chess::Move &move) {
	if (move.promo != Chess::Piece::None) {
		_promotion = Chess::Move{ move.from, move.to };
		refresh();
	} else {
		send(move);
	}
}

void ChessWidget::pressed(QPoint point, Qt::MouseButton button) {
	const auto square = squareAt(point);
	if (_promotion) {
		_promotion = std::nullopt;
		_droppedFrom = -1;
		refresh();
		return;
	} else if (button == Qt::RightButton) {
		// The right button cancels a premove or else draws a note.
		if (_premove) {
			_premove = std::nullopt;
			refresh();
		} else {
			_markFrom = square;
		}
		return;
	} else if (button != Qt::LeftButton) {
		return;
	} else if (const auto ply = plyAt(point); ply > 0) {
		showPly(ply);
		return;
	} else if (square < 0) {
		return;
	}
	if (!_arrows.empty() || !_marks.empty()) {
		// A plain click on the board wipes the notes.
		_arrows.clear();
		_marks.clear();
		update();
	}
	const auto mine = myTurn();
	const auto ahead = !mine && canPremove();
	if (!mine && !ahead) {
		return;
	}
	const auto now = position();
	const auto target = ranges::find(_targets, square, &Chess::Move::to);
	if (mine && target != end(_targets)) {
		choose(*target);
		return;
	}
	const auto color = PracticeRoom(Game().room)
		? now.turn()
		: playingWhite()
		? Chess::Color::White
		: Chess::Color::Black;
	const auto cell = now.at(square);
	const auto own = (cell.piece != Chess::Piece::None)
		&& (cell.color == color);
	if (ahead && !own) {
		// A square for the chosen piece, or a click aside: a cancel.
		const auto from = std::exchange(_selected, -1);
		if (from >= 0) {
			_premove = Chess::Premove(now, from, square);
		} else {
			_premove = std::nullopt;
		}
		refresh();
		return;
	} else if (ahead) {
		_premove = std::nullopt;
	}
	// An own piece is taken in the hand; a second click lets it go.
	_wasSelected = own && (square == _selected);
	_selected = own ? square : -1;
	_dragFrom = _selected;
	_dragStart = point;
	_dragging = false;
	_targets = (own && mine)
		? now.legalMovesFrom(_selected)
		: std::vector<Chess::Move>();
	refresh();
}

void ChessWidget::mouseMoveEvent(QMouseEvent *e) {
	const auto held = (_dragFrom >= 0) && (e->buttons() & Qt::LeftButton);
	if (held && !_dragging) {
		const auto moved = (e->pos() - _dragStart).manhattanLength();
		_dragging = (moved >= QApplication::startDragDistance());
	}
	BodyWidget::mouseMoveEvent(e);
}

void ChessWidget::mouseReleaseEvent(QMouseEvent *e) {
	const auto square = squareAt(e->pos());
	if (e->button() == Qt::RightButton) {
		const auto from = std::exchange(_markFrom, -1);
		if (from < 0 || square < 0) {
			update();
			return;
		}
		// The same note again removes it.
		if (from == square) {
			const auto i = ranges::find(_marks, square);
			if (i != end(_marks)) {
				_marks.erase(i);
			} else {
				_marks.push_back(square);
			}
		} else {
			const auto arrow = std::pair(from, square);
			const auto i = ranges::find(_arrows, arrow);
			if (i != end(_arrows)) {
				_arrows.erase(i);
			} else {
				_arrows.push_back(arrow);
			}
		}
		update();
		return;
	} else if (e->button() != Qt::LeftButton || _dragFrom < 0) {
		return;
	}
	const auto from = std::exchange(_dragFrom, -1);
	if (!std::exchange(_dragging, false)) {
		if (_wasSelected) {
			_selected = -1;
			_targets.clear();
			refresh();
		}
		return;
	}
	if (!myTurn()) {
		// The piece is dropped on a square ahead of the own move.
		if (canPremove() && square >= 0 && square != from) {
			_premove = Chess::Premove(position(), from, square);
			_selected = -1;
		}
		refresh();
		return;
	}
	const auto target = ranges::find(_targets, square, &Chess::Move::to);
	if (target == end(_targets)) {
		// Not a move: the piece returns and stays chosen.
		update();
		return;
	}
	_droppedFrom = from;
	choose(*target);
}

void ChessWidget::wheelEvent(QWheelEvent *e) {
	if (!_wide || !_list.contains(e->position().toPoint())) {
		e->ignore();
		return;
	}
	const auto step = e->pixelDelta().isNull()
		? (e->angleDelta().y() * Scaled(kMoveRow) / 60)
		: e->pixelDelta().y();
	const auto rows = (plies() + 1) / 2;
	const auto most = rows * Scaled(kMoveRow) - _list.height();
	_listScroll = std::clamp(_listScroll - step, 0, std::max(most, 0));
	update();
	e->accept();
}

void ChessWidget::rematch() {
	const auto &room = Game().room;
	const auto session = &controller()->session();
	const auto rival = (room.host == selfId()) ? room.guest : room.host;
	const auto user = session->data().userLoaded(UserId(rival));
	if (_rematching) {
		return;
	} else if (!user || !CanInvite(user)) {
		showError(Tr(
			"Сопернику нельзя отправить приглашение.",
			"An invitation cannot be sent to the opponent."));
		return;
	}
	// The colors change hands: the new room is made by this side.
	auto params = room.params;
	params.insert(u"color"_q, playingWhite() ? u"black"_q : u"white"_q);
	const auto peerId = user->id;
	_rematching = true;
	refresh();
	const auto done = [=](Room next, Error error) {
		_rematching = false;
		const auto now = session->data().peerLoaded(peerId);
		if (error || !now) {
			showError(ErrorText(error));
			refresh();
			return;
		}
		SendInvite(now, next);
		OpenRoom(session, next);
	};
	CreateRoom(
		session,
		u"chess"_q,
		rival,
		params,
		crl::guard(this, done));
}

void ChessWidget::send(Chess::Move move) {
	auto next = live();
	if (!next.apply(move)) {
		return;
	}
	_arrows.clear();
	_marks.clear();
	if (PracticeRoom(Game().room)) {
		_selected = -1;
		_targets.clear();
		_promotion = std::nullopt;
		PracticeMove(QString::fromStdString(Chess::ToUci(move)));
		return;
	}
	const auto &room = Game().room;
	_pending = next;
	_pendingVersion = room.version;
	_selected = -1;
	_targets.clear();
	_promotion = std::nullopt;
	const auto action = QJsonObject{
		{ u"type"_q, u"move"_q },
		{ u"uci"_q, QString::fromStdString(Chess::ToUci(move)) },
	};
	const auto id = Game().room.id;
	const auto done = crl::guard(this, [=](Room answer, Error error) {
		if (error) {
			_pending = std::nullopt;
			if (!RoomFailed(id, error)) {
				showError(ErrorText(error));
			}
			refresh();
		} else {
			ApplyRoom(answer);
		}
	});
	Act(&controller()->session(), id, action, done);
	refresh();
}

void ChessWidget::act(const QString &type) {
	const auto action = QJsonObject{ { u"type"_q, type } };
	const auto id = Game().room.id;
	const auto done = crl::guard(this, [=](Room answer, Error error) {
		if (error && !RoomFailed(id, error)) {
			showError(ErrorText(error));
		} else if (!error) {
			ApplyRoom(answer);
		}
	});
	Act(&controller()->session(), id, action, done);
}

void ChessWidget::changeRoom(const QString &action) {
	const auto id = Game().room.id;
	const auto done = crl::guard(this, [=](Room answer, Error error) {
		if (error && !RoomFailed(id, error)) {
			showError(ErrorText(error));
		} else if (!error) {
			ApplyRoom(answer);
		}
	});
	ChangeRoom(&controller()->session(), id, action, done);
}

} // namespace WhiteFeatures::MiniGames
