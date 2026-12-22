// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_lobby.h"

#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_thread.h"
#include "data/data_user.h"
#include "main/main_session.h"
#include "white/features/mini_games/mini_games_invite.h"
#include "white/features/mini_games/mini_games_state.h"
#include "white/features/whitegram_backend/whitegram_backend.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

#include "styles/style_basic.h"

#include <QtCore/QDateTime>
#include <QtCore/QLocale>
#include <QtGui/QPainter>

namespace WhiteFeatures::MiniGames {
namespace {

constexpr auto kMaxRooms = 3;
constexpr auto kMaxSaved = 8;

[[nodiscard]] QString BestText(const QString &level) {
	const auto best = PrefsRef().best.value(level).toInt();
	if (!best) {
		return Tr("Рекорда пока нет", "No best time yet");
	}
	return Tr("Рекорд %1:%2", "Best %1:%2").arg(best / 60).arg(
		best % 60,
		2,
		10,
		QChar('0'));
}

[[nodiscard]] QString ModeAbout(const QString &mode) {
	return (mode == u"race"_q)
		? Tr(
			"У обоих одинаковое поле. "
			"Кто первым расчистит — победил.",
			"The same field for both. "
			"The first to clear it wins.")
		: (mode == u"coop"_q)
		? Tr(
			"Одно поле на двоих: общая победа или общий взрыв.",
			"One field for two: you win or blow up together.")
		: Tr(
			"Ходите по очереди на одном поле. "
			"Подорвался — проиграл.",
			"Take turns on one field. Hit a mine and you lose.");
}

} // namespace

LobbyWidget::LobbyWidget(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: BodyWidget(parent, controller)
, _level(PrefsRef().minesLevel) {
	const auto session = &controller->session();
	const auto done = [=](std::vector<Room> rooms, Error error) {
		_serverDown = (error.code == u"network"_q);
		_rooms = std::move(rooms);
		refresh();
	};
	FetchMyRooms(session, crl::guard(this, done));
	Whitegram::Backend::whitegramUserUpdates(
	) | rpl::on_next([=] { refresh(); }, lifetime());
}

QRect LobbyWidget::column() const {
	const auto pad = Scaled(14);
	const auto wide = std::min(width() - 2 * pad, Scaled(440));
	return QRect((width() - wide) / 2, 0, std::max(wide, 1), height());
}

PeerData *LobbyWidget::target() const {
	const auto id = Game().targetPeer;
	return id ? controller()->session().data().peerLoaded(id) : nullptr;
}

void LobbyWidget::addLabel(
		int &top,
		const QString &text,
		int size,
		bool bold) {
	const auto area = column();
	const auto tall = Scaled(size) * 3 / 2;
	_labels.push_back({
		.rect = QRect(area.x(), top, area.width(), tall),
		.text = text,
		.size = Scaled(size),
		.bold = bold,
		.dim = !bold,
	});
	top += tall + Scaled(4);
}

void LobbyWidget::addCard(
		int &top,
		const QString &title,
		const QString &about,
		const QString &setup) {
	const auto area = column();
	const auto rect = QRect(area.x(), top, area.width(), Scaled(62));
	buttons().add({ .rect = rect, .click = [=] { ShowSetup(setup); } });
	const auto inner = rect.marginsRemoved(
		{ Scaled(14), Scaled(9), 0, 0 });
	_labels.push_back({
		.rect = QRect(
			inner.x(),
			inner.y(),
			inner.width(),
			Scaled(22)),
		.text = title,
		.size = Scaled(15),
		.bold = true,
	});
	_labels.push_back({
		.rect = QRect(
			inner.x(),
			inner.y() + Scaled(23),
			inner.width() - Scaled(14),
			Scaled(20)),
		.text = about,
		.size = Scaled(13),
		.dim = true,
	});
	top += rect.height() + Scaled(8);
}

void LobbyWidget::addChips(
		int &top,
		const QString &title,
		const Options &options,
		QString *value) {
	addLabel(top, title, 13, false);
	const auto area = column();
	const auto tall = Scaled(30);
	const auto skip = Scaled(6);
	auto left = area.x();
	for (const auto &[key, text] : options) {
		const auto wide = st::semiboldFont->width(text)
			+ 2 * Scaled(12);
		if (left > area.x()
			&& left + wide > area.x() + area.width()) {
			left = area.x();
			top += tall + skip;
		}
		buttons().add({
			.rect = QRect(left, top, wide, tall),
			.text = text,
			.click = [=] {
				*value = key;
				refresh();
			},
			.selected = (*value == key),
		});
		left += wide + skip;
	}
	top += tall + Scaled(12);
}

void LobbyWidget::addWide(int &top, Button button) {
	const auto area = column();
	button.rect = QRect(area.x(), top, area.width(), Scaled(36));
	buttons().add(std::move(button));
	top += Scaled(36) + Scaled(8);
}

void LobbyWidget::layoutLobby(int &top) {
	addLabel(top, Tr("Мини-игры", "Mini-games"), 20, true);
	if (_serverDown) {
		addLabel(
			top,
			Tr(
				"Сервер игр недоступен. "
				"Одиночный сапёр работает.",
				"The game server is down. "
				"Single minesweeper works."),
			13,
			false);
	}
	top += Scaled(6);
	const auto session = &controller()->session();
	auto shown = 0;
	for (const auto &room : _rooms) {
		if (room.over() || ++shown > kMaxRooms) {
			continue;
		}
		const auto format = Tr(
			"Продолжить: %1 (%2)",
			"Continue: %1 (%2)");
		const auto text = format.arg(
			GameName(room.game),
			ParamsText(room.game, room.params));
		addWide(
			top,
			{
				.text = text,
				.click = [=] { OpenRoom(session, room); },
				.primary = true,
			});
	}
	addCard(
		top,
		Tr("Шахматы онлайн", "Chess online"),
		Tr(
			"Партия по приглашению в чате, с часами",
			"By invitation, with a clock"),
		u"chess"_q);
	addCard(
		top,
		Tr("Сапёр", "Minesweeper"),
		Tr(
			"Одиночная игра, три уровня, рекорды",
			"Single game, three levels"),
		u"mines"_q);
	addCard(
		top,
		Tr("Сапёр онлайн", "Minesweeper online"),
		Tr(
			"Гонка, вместе или дуэль по очереди",
			"Race, together or a duel"),
		u"mines_online"_q);
	addWide(
		top,
		{
			.text = Tr(
				"Шахматы: доска для разбора",
				"Chess: a board to practice"),
			.click = [=] { StartPractice(session); },
		});
	addWide(
		top,
		{
			.text = Tr("Таблица лидеров", "Leaderboard"),
			.click = [] { ShowLeaders(); },
		});
	const auto saved = SavedChessGames();
	if (saved.empty()) {
		return;
	}
	top += Scaled(6);
	addLabel(top, Tr("Прошлые партии", "Past games"), 15, true);
	const auto self = selfId();
	auto listed = 0;
	for (const auto &room : saved) {
		if (++listed > kMaxSaved) {
			break;
		}
		const auto hosted = (room.host == self);
		const auto rival = hosted ? room.guest : room.host;
		const auto user = session->data().userLoaded(UserId(rival));
		const auto date = QDateTime::fromMSecsSinceEpoch(
			room.serverNow).date();
		const auto text = u"%1 · %2 · %3"_q.arg(
			user ? user->shortName() : Tr("Соперник", "Opponent"),
			StatusText(room, self),
			QLocale().toString(date, QLocale::ShortFormat));
		addWide(
			top,
			{
				.text = text,
				.click = [=] { OpenRoom(session, room); },
			});
	}
}

void LobbyWidget::layoutTarget(int &top) {
	const auto peer = target();
	const auto name = peer
		? peer->name()
		: Tr("чат не выбран", "no chat chosen");
	addLabel(
		top,
		Tr("Соперник: %1", "Opponent: %1").arg(name),
		13,
		false);
	const auto user = peer ? peer->asUser() : nullptr;
	const auto userId = user ? peerToUser(user->id).bare : 0;
	if (user && !Whitegram::Backend::IsWhitegramUser(userId)) {
		addLabel(
			top,
			Tr(
				"Whitegram у собеседника не найден: "
				"он увидит ссылку.",
				"No Whitegram found there: "
				"they will see a link."),
			12,
			false);
	}
	addWide(
		top,
		{
			.text = Tr("Выбрать чат", "Choose a chat"),
			.click = [=] { chooseChat(); },
		});
	addWide(
		top,
		{
			.text = _sending
				? Tr("Отправляем…", "Sending…")
				: Tr(
					"Отправить приглашение",
					"Send the invitation"),
			.click = [=] { sendInvite(); },
			.primary = true,
			.disabled = !peer || _sending,
		});
}

void LobbyWidget::layoutSetup(int &top) {
	const auto setup = Game().setup;
	const auto levels = Options{
		{ u"easy"_q, Tr("Лёгкий 9×9", "Easy 9×9") },
		{ u"medium"_q, Tr("Средний 16×16", "Medium 16×16") },
		{ u"hard"_q, Tr("Сложный 30×16", "Hard 30×16") },
	};
	if (setup == u"mines"_q) {
		addLabel(top, Tr("Сапёр", "Minesweeper"), 20, true);
		addChips(top, Tr("Уровень", "Level"), levels, &_level);
		addLabel(top, BestText(_level), 13, false);
		const auto level = _level;
		addWide(
			top,
			{
				.text = Tr("Играть", "Play"),
				.click = [=] { StartSolo(level); },
				.primary = true,
			});
		return;
	} else if (setup == u"chess"_q) {
		addLabel(top, Tr("Шахматы онлайн", "Chess online"), 20, true);
		const auto clocks = Options{
			{ u"none"_q, Tr("Без часов", "No clock") },
			{ u"1+0"_q, u"1+0"_q },
			{ u"3+2"_q, u"3+2"_q },
			{ u"5+3"_q, u"5+3"_q },
			{ u"10+5"_q, u"10+5"_q },
			{ u"15+10"_q, u"15+10"_q },
			{ u"30+0"_q, u"30+0"_q },
		};
		const auto colors = Options{
			{ u"random"_q, Tr("Случайно", "Random") },
			{ u"white"_q, Tr("Белые", "White") },
			{ u"black"_q, Tr("Чёрные", "Black") },
		};
		addChips(
			top,
			Tr("Часы, минуты + секунды", "Clock"),
			clocks,
			&_clock);
		addChips(top, Tr("Ваш цвет", "Your color"), colors, &_color);
	} else {
		addLabel(
			top,
			Tr("Сапёр онлайн", "Minesweeper online"),
			20,
			true);
		const auto modes = Options{
			{ u"race"_q, Tr("Гонка", "Race") },
			{ u"coop"_q, Tr("Вместе", "Together") },
			{ u"duel"_q, Tr("Дуэль", "Duel") },
		};
		addChips(top, Tr("Режим", "Mode"), modes, &_mode);
		addLabel(top, ModeAbout(_mode), 12, false);
		addChips(top, Tr("Уровень", "Level"), levels, &_level);
	}
	layoutTarget(top);
}

void LobbyWidget::relayout() {
	_labels.clear();
	auto &game = Game();
	if (!game.targetPeer) {
		const auto peer = controller()->activeChatCurrent().peer();
		if (peer && CanInvite(peer)) {
			game.targetPeer = peer->id;
		}
	}
	auto top = Scaled(12);
	if (game.screen == Screen::Setup) {
		layoutSetup(top);
	} else {
		layoutLobby(top);
	}
}

void LobbyWidget::paintContent(QPainter &p, const Palette &palette) {
}

void LobbyWidget::paintOver(QPainter &p, const Palette &palette) {
	for (const auto &label : _labels) {
		const auto font = Font(label.size, label.bold);
		p.setFont(font);
		p.setPen(label.dim ? palette.subFg : palette.fg);
		const auto text = QFontMetrics(font).elidedText(
			label.text,
			Qt::ElideRight,
			label.rect.width());
		p.drawText(
			label.rect,
			Qt::AlignLeft | Qt::AlignVCenter,
			text);
	}
}

void LobbyWidget::chooseChat() {
	const auto weak = base::make_weak(this);
	auto chosen = [=](not_null<Data::Thread*> thread) {
		const auto peer = thread->peer();
		if (!CanInvite(peer)) {
			return false;
		}
		Game().targetPeer = peer->id;
		if (const auto user = peer->asUser()) {
			Whitegram::Backend::FetchWhitegramUser(
				peerToUser(user->id).bare);
		}
		if (const auto strong = weak.get()) {
			strong->refresh();
		}
		return true;
	};
	Window::ShowChooseRecipientBox(
		controller(),
		std::move(chosen),
		rpl::single(Tr("Кого пригласить", "Whom to invite")));
}

QJsonObject LobbyWidget::inviteParams() const {
	if (Game().setup != u"chess"_q) {
		return { { u"mode"_q, _mode }, { u"level"_q, _level } };
	}
	const auto parts = _clock.split('+');
	const auto clock = (parts.size() != 2)
		? QJsonValue()
		: QJsonValue(QJsonObject{
			{ u"base"_q, parts[0].toInt() * 60 },
			{ u"inc"_q, parts[1].toInt() },
		});
	return { { u"clock"_q, clock }, { u"color"_q, _color } };
}

void LobbyWidget::sendInvite() {
	const auto peer = target();
	if (!peer || _sending) {
		return;
	} else if (!CanInvite(peer)) {
		showError(Tr(
			"В этот чат нельзя отправить приглашение.",
			"An invitation cannot be sent to this chat."));
		return;
	}
	const auto session = &controller()->session();
	const auto chess = (Game().setup == u"chess"_q);
	const auto user = peer->asUser();
	const auto invited = user ? peerToUser(user->id).bare : 0;
	const auto peerId = peer->id;
	_sending = true;
	refresh();
	const auto done = [=](Room room, Error error) {
		_sending = false;
		const auto now = session->data().peerLoaded(peerId);
		if (error || !now) {
			showError(ErrorText(error));
			refresh();
			return;
		}
		SendInvite(now, room);
		OpenRoom(session, room);
	};
	CreateRoom(
		session,
		chess ? u"chess"_q : u"mines"_q,
		invited,
		inviteParams(),
		crl::guard(this, done));
}

} // namespace WhiteFeatures::MiniGames
