// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_mines.h"

#include "main/main_session.h"
#include "ui/effects/animation_value.h"
#include "white/features/mini_games/mini_games_state.h"
#include "window/window_session_controller.h"

#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QApplication>

namespace WhiteFeatures::MiniGames {
namespace {

constexpr auto kTick = crl::time(250);
constexpr auto kMaxCell = 56;
constexpr auto kHeader = 40;
constexpr auto kFooter = 52;
constexpr auto kPad = 12;
// A changed cell shows in this time; the wave goes out from the click.
constexpr auto kCellShow = crl::time(180);
constexpr auto kWaveStep = crl::time(16);
constexpr auto kWaveLimit = 14;
constexpr auto kWinShow = crl::time(900);

[[nodiscard]] QString TimeText(crl::time ms) {
	const auto seconds = int(ms / 1000);
	return u"%1:%2"_q.arg(seconds / 60).arg(
		seconds % 60,
		2,
		10,
		QChar('0'));
}

[[nodiscard]] QString LevelTitle(const QString &level) {
	return (level == u"hard"_q)
		? Tr("Сложный", "Hard")
		: (level == u"medium"_q)
		? Tr("Средний", "Medium")
		: Tr("Лёгкий", "Easy");
}

} // namespace

MinesWidget::MinesWidget(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: BodyWidget(parent, controller)
, _tick([=] { update(); }) {
	_tick.callEach(kTick);
}

bool MinesWidget::online() const {
	return Game().screen == Screen::Online;
}

bool MinesWidget::playable() const {
	const auto &game = Game();
	if (!online()) {
		const auto state = game.solo->state();
		return (state == Mines::State::Ready)
			|| (state == Mines::State::Playing);
	}
	return game.room.active() && !game.room.state.isEmpty();
}

QSize MinesWidget::fieldSize() const {
	const auto &game = Game();
	if (!online()) {
		return { game.solo->width(), game.solo->height() };
	}
	const auto &state = game.room.state;
	if (!state.isEmpty()) {
		return {
			state.value(u"w"_q).toInt(),
			state.value(u"h"_q).toInt(),
		};
	}
	const auto name = game.room.params.value(u"level"_q).toString();
	const auto level = LevelByName(name);
	return { level.width, level.height };
}

QChar MinesWidget::cellAt(int x, int y) const {
	const auto &game = Game();
	if (online()) {
		const auto cells
			= game.room.state.value(u"cells"_q).toString();
		const auto index = y * fieldSize().width() + x;
		return (index < cells.size()) ? cells[index] : QChar('#');
	}
	const auto &board = *game.solo;
	const auto over = (board.state() == Mines::State::Lost)
		|| (board.state() == Mines::State::Won);
	if (board.exploded(x, y)) {
		return 'X';
	} else if (board.opened(x, y)) {
		return QChar('0' + board.number(x, y));
	} else if (board.flagged(x, y)) {
		return 'F';
	} else if (over && board.mine(x, y)) {
		return '*';
	}
	return '#';
}

QPoint MinesWidget::cellFromPoint(QPoint point) const {
	if (!_cell || !_view.contains(point) || !_field.contains(point)) {
		return { -1, -1 };
	}
	const auto x = (point.x() - _field.x()) / _cell;
	const auto y = (point.y() - _field.y()) / _cell;
	return _turned ? QPoint(y, x) : QPoint(x, y);
}

QSize MinesWidget::minimalSize() const {
	// A square of the short side: the field scrolls along one axis.
	const auto size = fieldSize();
	const auto side = std::max(std::min(size.width(), size.height()), 1);
	const auto field = side * Scaled(kMinCell);
	return QSize(
		field + 2 * Scaled(kPad),
		field + Scaled(kHeader) + Scaled(kFooter));
}

QSize MinesWidget::wantedSize() const {
	const auto size = fieldSize();
	const auto cell = Scaled(kMinCell);
	return QSize(
		std::max(size.width(), 1) * cell + 2 * Scaled(kPad),
		std::max(size.height(), 1) * cell
			+ Scaled(kHeader)
			+ Scaled(kFooter));
}

int MinesWidget::flagsLeft() const {
	const auto &game = Game();
	if (!online()) {
		return game.solo->flagsLeft();
	}
	const auto &state = game.room.state;
	const auto cells = state.value(u"cells"_q).toString();
	return state.value(u"mines"_q).toInt() - int(cells.count('F'));
}

crl::time MinesWidget::elapsed() const {
	const auto &game = Game();
	if (!online()) {
		return (game.soloFinished >= 0)
			? game.soloFinished
			: game.soloStarted
			? (crl::now() - game.soloStarted)
			: 0;
	}
	const auto &state = game.room.state;
	const auto started = qint64(state.value(u"startedAt"_q).toDouble());
	const auto ended = qint64(state.value(u"endedAt"_q).toDouble());
	if (!started) {
		return 0;
	}
	const auto till = ended ? ended : game.room.serverTime();
	return std::max(till - started, qint64(0));
}

QString MinesWidget::onlineStatus() const {
	const auto &game = Game();
	const auto &room = game.room;
	const auto role = RoleOf(room, selfId());
	if (game.offline) {
		return Tr(
			"Нет связи с сервером, переподключаемся…",
			"No connection to the server, reconnecting…");
	} else if (!room.active()) {
		return StatusText(room, selfId());
	}
	const auto other = (role == u"host"_q) ? u"guest"_q : u"host"_q;
	const auto opened = room.state.value(u"opened"_q).toObject();
	const auto mine = opened.value(role).toInt();
	const auto theirs = opened.value(other).toInt();
	const auto mode = room.params.value(u"mode"_q).toString();
	if (mode == u"race"_q) {
		const auto total = std::max(
			room.state.value(u"safeTotal"_q).toInt(),
			1);
		return Tr("Вы %1% · соперник %2%", "You %1% · rival %2%").arg(
			mine * 100 / total
		).arg(theirs * 100 / total);
	} else if (mode == u"duel"_q) {
		const auto turn = room.state.value(u"turn"_q).toString();
		const auto text = (turn == role)
			? Tr("Ваш ход", "Your move")
			: Tr("Ход соперника", "Rival's move");
		return u"%1 · %2 : %3"_q.arg(text).arg(mine).arg(theirs);
	}
	return Tr("Играете вместе", "Playing together");
}

QString MinesWidget::statusText() const {
	const auto &game = Game();
	if (online()) {
		return onlineStatus();
	}
	switch (game.solo->state()) {
	case Mines::State::Won:
		return game.soloRecord
			? Tr("Победа! Новый рекорд", "You won! A new record")
			: Tr("Победа!", "You won!");
	case Mines::State::Lost:
		return Tr("Подорвались", "Blown up");
	case Mines::State::Playing:
		return LevelTitle(game.soloLevel);
	case Mines::State::Ready:
		break;
	}
	const auto best = PrefsRef().best.value(game.soloLevel).toInt();
	return best
		? Tr("Рекорд %1", "Best %1").arg(TimeText(best * 1000))
		: Tr("Первый клик безопасен", "The first click is safe");
}

void MinesWidget::addSoloButtons(int top) {
	const auto height = Scaled(32);
	const auto skip = Scaled(8);
	const auto count = 4;
	const auto full = width() - 2 * Scaled(12) - (count - 1) * skip;
	const auto each = std::min(full / count, Scaled(120));
	auto left = (width() - count * each - (count - 1) * skip) / 2;
	const auto current = Game().soloLevel;
	buttons().add({
		.rect = QRect(left, top, each, height),
		.text = Tr("Заново", "Restart"),
		.click = [=] { StartSolo(current); },
		.primary = true,
	});
	for (const auto &level : { u"easy"_q, u"medium"_q, u"hard"_q }) {
		left += each + skip;
		buttons().add({
			.rect = QRect(left, top, each, height),
			.text = LevelTitle(level),
			.click = [=] { StartSolo(level); },
			.selected = (level == current),
		});
	}
}

void MinesWidget::addOnlineButtons(int top) {
	const auto &room = Game().room;
	const auto height = Scaled(32);
	const auto wide = std::min(width() - 2 * Scaled(12), Scaled(260));
	const auto rect = QRect((width() - wide) / 2, top, wide, height);
	if (room.waiting() && room.host == selfId()) {
		buttons().add({
			.rect = rect,
			.text = Tr(
				"Отменить приглашение",
				"Cancel the invitation"),
			.click = [=] { changeRoom(u"cancel"_q); },
			.danger = true,
		});
	} else if (room.over()) {
		buttons().add({
			.rect = rect,
			.text = Tr("В меню игр", "To the games menu"),
			.click = [] { ShowLobby(); },
			.primary = true,
		});
	}
}

void MinesWidget::relayout() {
	const auto pad = Scaled(kPad);
	const auto header = Scaled(kHeader);
	const auto area = QSize(
		std::max(width() - 2 * pad, 0),
		std::max(height() - header - Scaled(kFooter), 0));
	const auto fit = FitField(
		fieldSize(),
		area,
		Scaled(kMinCell),
		Scaled(kMaxCell));
	_cell = fit.cell;
	_turned = fit.turned;
	_reach = fit.reach;
	_scroll = QPoint(
		std::clamp(_scroll.x(), 0, _reach.x()),
		std::clamp(_scroll.y(), 0, _reach.y()));
	const auto shown = fit.content.boundedTo(area);
	_view = QRect(
		pad + (area.width() - shown.width()) / 2,
		header + (area.height() - shown.height()) / 2,
		shown.width(),
		shown.height());
	_field = QRect(_view.topLeft() - _scroll, fit.content);
	trackChanges();
	const auto top = _view.y() + _view.height() + Scaled(10);
	if (online()) {
		addOnlineButtons(top);
	} else {
		addSoloButtons(top);
	}
}

bool MinesWidget::won() const {
	const auto &game = Game();
	return online()
		? (game.room.over() && game.room.reason == u"cleared"_q)
		: (game.solo->state() == Mines::State::Won);
}

void MinesWidget::trackChanges() {
	const auto size = fieldSize();
	auto cells = QString();
	cells.reserve(size.width() * size.height());
	for (auto y = 0; y != size.height(); ++y) {
		for (auto x = 0; x != size.width(); ++x) {
			cells.append(cellAt(x, y));
		}
	}
	const auto same = (size == _sizeShown)
		&& (cells.size() == _cellsShown.size());
	const auto before = std::exchange(_cellsShown, cells);
	_sizeShown = size;
	if (!_effects.animating()) {
		_changed.clear();
	}
	if (cells.count('#') == cells.size()) {
		// A new field: nothing of the last game goes on.
		_changed.clear();
		_wonAt = 0;
		_lastAct = QPoint(-1, -1);
	}
	if (!same || anim::Disabled()) {
		return;
	}
	const auto now = crl::now();
	auto last = crl::time(0);
	for (auto i = 0; i != int(cells.size()); ++i) {
		if (cells[i] == before[i]) {
			continue;
		}
		const auto x = i % size.width();
		const auto y = i / size.width();
		const auto across = std::abs(x - _lastAct.x());
		const auto down = std::abs(y - _lastAct.y());
		const auto away = (_lastAct.x() < 0) ? 0 : (across + down);
		const auto delay = std::min(away, kWaveLimit) * kWaveStep;
		_changed[i] = now + delay;
		last = std::max(last, delay + kCellShow);
	}
	if (won() && !_wonAt) {
		_wonAt = now;
		last = std::max(last, kWinShow);
	}
	if (last > 0) {
		_effects.start([=] { update(); }, 0., 1., last);
	}
}

float64 MinesWidget::freshness(int index, crl::time now) const {
	const auto i = _changed.find(index);
	if (i == end(_changed)) {
		return 1.;
	}
	return std::clamp((now - i->second) / float64(kCellShow), 0., 1.);
}

void MinesWidget::paintWin(
		QPainter &p,
		const Palette &palette,
		QRect rect) {
	// A light runs over the cleared field from corner to corner.
	const auto passed = (crl::now() - _wonAt) / float64(kWinShow);
	if (!_wonAt || passed >= 1. || !_field.width()) {
		return;
	}
	const auto place = (rect.center() - _field.topLeft());
	const auto along = (place.x() + place.y())
		/ float64(_field.width() + _field.height());
	const auto glow = 1. - std::min(std::abs(along - passed) * 5., 1.);
	if (glow > 0.) {
		auto color = palette.good;
		color.setAlphaF(0.55 * glow);
		const auto radius = Rounding(palette, _cell);
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		const auto inner = rect.marginsRemoved({ 1, 1, 1, 1 });
		p.drawRoundedRect(inner, radius, radius);
	}
}

void MinesWidget::paintCell(
		QPainter &p,
		const Palette &palette,
		QRect rect,
		QChar kind,
		bool over,
		float64 fresh) {
	const auto inner = rect.marginsRemoved({ 1, 1, 1, 1 });
	const auto radius = Rounding(palette, _cell);
	const auto closed = (kind == '#') || (kind == 'F');
	auto fill = closed
		? palette.tile
		: (kind == 'X')
		? anim::color(palette.open, palette.danger, 0.55)
		: palette.open;
	if (closed && over) {
		fill = anim::color(fill, palette.accent, 0.25);
	}
	p.setPen(Qt::NoPen);
	p.setBrush(fill);
	p.drawRoundedRect(inner, radius, radius);
	// What is on the cell grows from its middle.
	const auto eased = anim::easeOutCirc(1., fresh);
	const auto cut = inner.width() * (1. - eased) * 0.35;
	const auto mark = QRectF(inner).adjusted(cut, cut, -cut, -cut);
	if (kind == 'F') {
		PaintFlag(p, mark, palette);
	} else if (kind == '*' || kind == 'X') {
		PaintMine(p, mark, palette);
	} else if (kind > '0' && kind <= '8') {
		p.setPen(palette.numbers[kind.unicode() - '1']);
		p.setFont(Font(std::max(int(_cell * 0.6 * eased), 1), true));
		p.drawText(inner, Qt::AlignCenter, QString(kind));
	}
	if (fresh >= 1.) {
		return;
	}
	p.setPen(Qt::NoPen);
	if (kind == 'X') {
		// The blast: a ring that leaves the cell and fades.
		auto ring = palette.danger;
		ring.setAlphaF(0.8 * (1. - fresh));
		const auto reach = _cell * (0.4 + 1.6 * eased);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(ring, std::max(_cell / 8., 1.)));
		p.drawEllipse(QRectF(inner).center(), reach, reach);
	} else if (!closed) {
		// The cover of an opened cell melts away.
		auto cover = palette.tile;
		cover.setAlphaF(1. - eased);
		p.setBrush(cover);
		p.drawRoundedRect(inner, radius, radius);
	}
}

void MinesWidget::paintContent(QPainter &p, const Palette &palette) {
	p.setRenderHint(QPainter::Antialiasing);
	const auto pad = Scaled(12);
	const auto header = QRect(pad, 0, width() - 2 * pad, Scaled(40));
	const auto icon = Scaled(22);
	const auto iconRect = QRect(
		header.x(),
		header.y() + (header.height() - icon) / 2,
		icon,
		icon);
	// The header lies on the panel, not on a cell of the field.
	auto plain = palette;
	plain.ink = palette.fg;
	plain.open = palette.bg;
	PaintMine(p, iconRect, plain);
	p.setPen(palette.fg);
	p.setFont(Font(Scaled(15), true));
	p.drawText(
		header.adjusted(icon + Scaled(6), 0, 0, 0),
		Qt::AlignLeft | Qt::AlignVCenter,
		QString::number(flagsLeft()));
	p.drawText(
		header,
		Qt::AlignRight | Qt::AlignVCenter,
		TimeText(elapsed()));
	p.setPen(palette.subFg);
	p.setFont(Font(Scaled(13)));
	p.drawText(
		header.adjusted(Scaled(64), 0, -Scaled(64), 0),
		Qt::AlignCenter,
		statusText());

	const auto size = fieldSize();
	const auto hovered = playable()
		? cellFromPoint(cursor())
		: QPoint(-1, -1);
	const auto time = crl::now();
	p.save();
	p.setClipRect(_view);
	for (auto y = 0; y != size.height(); ++y) {
		for (auto x = 0; x != size.width(); ++x) {
			const auto rect = QRect(
				_field.x() + (_turned ? y : x) * _cell,
				_field.y() + (_turned ? x : y) * _cell,
				_cell,
				_cell);
			if (!rect.intersects(_view)) {
				continue;
			}
			paintCell(
				p,
				palette,
				rect,
				cellAt(x, y),
				hovered == QPoint(x, y),
				freshness(y * size.width() + x, time));
			paintWin(p, palette, rect);
		}
	}
	p.restore();
	paintScrollBars(p, palette);
}

void MinesWidget::paintScrollBars(QPainter &p, const Palette &palette) {
	const auto thick = Scaled(3);
	const auto gap = Scaled(2);
	p.setPen(Qt::NoPen);
	auto color = palette.fg;
	color.setAlpha(110);
	p.setBrush(color);
	if (_reach.x() > 0) {
		const auto full = _view.width();
		const auto wide = full * full / _field.width();
		const auto bar = QRect(
			_view.x() + _scroll.x() * (full - wide) / _reach.x(),
			_view.y() + _view.height() + gap,
			wide,
			thick);
		p.drawRoundedRect(bar, thick / 2., thick / 2.);
	}
	if (_reach.y() > 0) {
		const auto full = _view.height();
		const auto tall = full * full / _field.height();
		const auto bar = QRect(
			_view.x() + _view.width() + gap,
			_view.y() + _scroll.y() * (full - tall) / _reach.y(),
			thick,
			tall);
		p.drawRoundedRect(bar, thick / 2., thick / 2.);
	}
}

void MinesWidget::scrollBy(QPoint delta) {
	const auto now = QPoint(
		std::clamp(_scroll.x() + delta.x(), 0, _reach.x()),
		std::clamp(_scroll.y() + delta.y(), 0, _reach.y()));
	if (now != _scroll) {
		_scroll = now;
		_field.moveTopLeft(_view.topLeft() - _scroll);
		update();
	}
}

void MinesWidget::wheelEvent(QWheelEvent *e) {
	if (_reach.isNull()) {
		e->ignore();
		return;
	}
	auto delta = e->pixelDelta();
	if (delta.isNull()) {
		delta = e->angleDelta() * 2 * _cell / 120;
	}
	// One axis: Shift turns it, and so does a sideways-only field.
	const auto sideways = (e->modifiers() & Qt::ShiftModifier)
		|| !_reach.y();
	if (sideways && !delta.x()) {
		delta = QPoint(delta.y(), 0);
	}
	scrollBy(-delta);
	e->accept();
}

void MinesWidget::mouseMoveEvent(QMouseEvent *e) {
	if (_press.x() >= 0 && (e->buttons() & Qt::LeftButton)) {
		const auto delta = e->pos() - _press;
		const auto start = QApplication::startDragDistance();
		if (_dragged || delta.manhattanLength() >= start) {
			_dragged = true;
			_press = e->pos();
			scrollBy(-delta);
		}
	}
	BodyWidget::mouseMoveEvent(e);
}

void MinesWidget::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton || _press.x() < 0) {
		return;
	}
	const auto point = std::exchange(_press, QPoint(-1, -1));
	if (!std::exchange(_dragged, false)) {
		act(point, Qt::LeftButton);
	}
}

bool MinesWidget::clickable(QPoint point) const {
	return playable() && (cellFromPoint(point).x() >= 0);
}

void MinesWidget::pressed(QPoint point, Qt::MouseButton button) {
	// A scrolled field is dragged by the left button: it acts on release.
	const auto drags = (button == Qt::LeftButton)
		&& !_reach.isNull()
		&& _view.contains(point);
	if (drags) {
		_press = point;
		_dragged = false;
	} else {
		act(point, button);
	}
}

void MinesWidget::act(QPoint point, Qt::MouseButton button) {
	const auto cell = cellFromPoint(point);
	if (!playable() || cell.x() < 0) {
		return;
	}
	_lastAct = cell;
	if (online()) {
		actOnline(cell.x(), cell.y(), button);
	} else {
		actSolo(cell.x(), cell.y(), button);
	}
}

void MinesWidget::actSolo(int x, int y, Qt::MouseButton button) {
	auto &game = Game();
	auto &board = *game.solo;
	if (button == Qt::RightButton) {
		board.toggleFlag(x, y);
	} else if (button == Qt::MiddleButton || board.opened(x, y)) {
		board.chord(x, y);
	} else if (button == Qt::LeftButton) {
		board.open(x, y);
	}
	const auto state = board.state();
	if (state != Mines::State::Ready && !game.soloStarted) {
		game.soloStarted = crl::now();
	}
	const auto over = (state == Mines::State::Won)
		|| (state == Mines::State::Lost);
	if (over && game.soloFinished < 0) {
		game.soloFinished = crl::now() - game.soloStarted;
		const auto seconds = int((game.soloFinished + 999) / 1000);
		auto &prefs = PrefsRef();
		const auto best = prefs.best.value(game.soloLevel).toInt();
		if (state == Mines::State::Won && (!best || seconds < best)) {
			prefs.best.insert(
				game.soloLevel,
				std::max(seconds, 1));
			game.soloRecord = true;
			SavePrefs();
			if (prefs.leaderboard) {
				SubmitMinesTime(
					&controller()->session(),
					game.soloLevel,
					std::max(seconds, 1));
			}
		}
	}
	refresh();
}

void MinesWidget::actOnline(int x, int y, Qt::MouseButton button) {
	const auto kind = cellAt(x, y);
	const auto number = (kind > '0' && kind <= '8');
	const auto type = (button == Qt::RightButton)
		? u"flag"_q
		: (button == Qt::MiddleButton || number)
		? u"chord"_q
		: u"open"_q;
	if ((type == u"chord"_q && !number)
		|| (type == u"open"_q && kind == 'F')) {
		return;
	}
	const auto action = QJsonObject{
		{ u"type"_q, type },
		{ u"x"_q, x },
		{ u"y"_q, y },
	};
	const auto id = Game().room.id;
	const auto done = crl::guard(this, [=](Room room, Error error) {
		if (!error) {
			ApplyRoom(room);
		} else if (error.code != u"illegal"_q
			&& !RoomFailed(id, error)) {
			showError(ErrorText(error));
		}
	});
	Act(&controller()->session(), id, action, done);
}

void MinesWidget::changeRoom(const QString &action) {
	const auto id = Game().room.id;
	const auto done = crl::guard(this, [=](Room room, Error error) {
		if (error && !RoomFailed(id, error)) {
			showError(ErrorText(error));
		} else if (!error) {
			ApplyRoom(room);
		}
	});
	ChangeRoom(&controller()->session(), id, action, done);
}

} // namespace WhiteFeatures::MiniGames
