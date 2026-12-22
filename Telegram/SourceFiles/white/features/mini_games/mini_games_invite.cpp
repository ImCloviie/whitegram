// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_invite.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "core/click_handler_types.h"
#include "data/data_chat_participant_status.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/view/media/history_view_media.h"
#include "history/view/history_view_cursor_state.h"
#include "history/view/history_view_element.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "ui/chat/chat_style.h"
#include "ui/painter.h"
#include "white/features/mini_games/mini_games_panel.h"
#include "white/features/mini_games/mini_games_state.h"
#include "window/window_session_controller.h"

#include "styles/style_chat.h"
#include "styles/style_menu_icons.h"

namespace WhiteFeatures::MiniGames {
namespace {

using namespace HistoryView;

enum class CardAction {
	Accept,
	Decline,
	Cancel,
	Open,
};

struct CardButton {
	CardAction action = CardAction::Open;
	QString text;
	bool primary = false;
};

struct CardLayout {
	QString title;
	QString status;
	std::vector<CardButton> buttons;
};

class InviteCard final : public Media {
public:
	InviteCard(not_null<Element*> parent, const QString &roomId);

	void draw(Painter &p, const PaintContext &context) const override;
	TextState textState(
		QPoint point,
		StateRequest request) const override;
	bool toggleSelectionByHandlerClick(
		const ClickHandlerPtr &p) const override;
	bool dragItemByHandler(const ClickHandlerPtr &p) const override;
	bool needsBubble() const override;
	bool customInfoLayout() const override;

private:
	QSize countOptimalSize() override;

	[[nodiscard]] uint64 selfId() const;
	[[nodiscard]] CardLayout layout() const;
	[[nodiscard]] QRect buttonRect(int index, int count) const;
	void perform(CardAction action, ClickContext context) const;

	const QString _roomId;
	std::vector<ClickHandlerPtr> _links;
	rpl::lifetime _lifetime;

};

[[nodiscard]] int Scale(int value) {
	return style::ConvertScale(value);
}

[[nodiscard]] int ButtonsTop() {
	return Scale(10)
		+ st::semiboldFont->height
		+ Scale(2)
		+ st::normalFont->height
		+ Scale(10);
}

InviteCard::InviteCard(not_null<Element*> parent, const QString &roomId)
: Media(parent)
, _roomId(roomId) {
	const auto actions = {
		CardAction::Accept,
		CardAction::Decline,
		CardAction::Cancel,
		CardAction::Open,
	};
	for (const auto action : actions) {
		const auto handler = [=](ClickContext context) {
			perform(action, context);
		};
		auto link = std::make_shared<LambdaClickHandler>(handler);
		_links.push_back(std::move(link));
	}
	WatchSummary(&history()->session(), roomId);
	SummaryUpdates(
	) | rpl::filter([=](const QString &id) {
		return (id == _roomId);
	}) | rpl::on_next([=] {
		history()->owner().requestViewResize(_parent);
	}, _lifetime);
}

uint64 InviteCard::selfId() const {
	return history()->session().userId().bare;
}

CardLayout InviteCard::layout() const {
	auto result = CardLayout();
	const auto room = Summary(_roomId);
	const auto unknown = Tr("Мини-игра Whitegram", "Whitegram mini-game");
	if (!room) {
		result.title = unknown;
		result.status = Tr("Загружаем приглашение…", "Loading…");
		return result;
	} else if (room->game.isEmpty()) {
		result.title = unknown;
		result.status = StatusText(*room, selfId());
		return result;
	}
	result.title = GameName(room->game)
		+ u" · "_q
		+ ParamsText(room->game, room->params);
	const auto sender = peerToUser(_parent->data()->from()->id).bare;
	if (sender != room->host) {
		result.status = Tr(
			"Недействительное приглашение",
			"The invitation is not valid");
		return result;
	}
	const auto me = selfId();
	const auto role = RoleOf(*room, me);
	result.status = StatusText(*room, me);
	const auto open = CardButton{
		CardAction::Open,
		Tr("Открыть", "Open"),
		true,
	};
	if (room->waiting() && role == u"host"_q) {
		result.buttons.push_back(open);
		result.buttons.push_back({
			CardAction::Cancel,
			Tr("Отменить", "Cancel"),
		});
	} else if (room->waiting() && (!room->peer || room->peer == me)) {
		result.buttons.push_back({
			CardAction::Accept,
			Tr("Принять", "Accept"),
			true,
		});
		if (room->peer == me) {
			result.buttons.push_back({
				CardAction::Decline,
				Tr("Отклонить", "Decline"),
			});
		}
	} else if (!role.isEmpty() && !room->waiting()) {
		const auto played = room->active()
			|| (room->status == u"finished"_q);
		if (played) {
			result.buttons.push_back(open);
		}
	}
	return result;
}

QRect InviteCard::buttonRect(int index, int count) const {
	const auto left = st::msgPadding.left();
	const auto skip = Scale(8);
	const auto full = width() - left - st::msgPadding.right();
	const auto each = (full - (count - 1) * skip) / std::max(count, 1);
	return QRect(
		left + index * (each + skip),
		ButtonsTop(),
		each,
		Scale(30));
}

QSize InviteCard::countOptimalSize() {
	const auto data = layout();
	const auto text = std::max(
		st::semiboldFont->width(data.title),
		st::normalFont->width(data.status));
	const auto wide = st::msgPadding.left()
		+ std::max(text, Scale(220))
		+ st::msgPadding.right();
	// The time and the checks of the message get a line of their own.
	const auto info = isBubbleBottom()
		? (st::msgDateFont->height + st::msgPadding.bottom())
		: Scale(10);
	const auto tall = data.buttons.empty()
		? (ButtonsTop() - Scale(10) + info)
		: (ButtonsTop() + Scale(30) + Scale(4) + info);
	const auto least = _parent->bottomInfoFirstLineWidth()
		+ st::msgPadding.left()
		+ st::msgPadding.right();
	return { std::max(std::min(wide, Scale(320)), least), tall };
}

void InviteCard::draw(Painter &p, const PaintContext &context) const {
	const auto data = layout();
	const auto stm = context.messageStyle();
	const auto left = st::msgPadding.left();
	const auto available = width() - left - st::msgPadding.right();
	if (available < 1) {
		return;
	}
	auto top = Scale(10);
	p.setFont(st::semiboldFont);
	p.setPen(stm->historyFileNameFg);
	p.drawTextLeft(
		left,
		top,
		width(),
		st::semiboldFont->elided(data.title, available));
	top += st::semiboldFont->height + Scale(2);
	p.setFont(st::normalFont);
	p.setPen(stm->mediaFg);
	p.drawTextLeft(
		left,
		top,
		width(),
		st::normalFont->elided(data.status, available));

	auto hq = PainterHighQualityEnabler(p);
	const auto count = int(data.buttons.size());
	for (auto i = 0; i != count; ++i) {
		const auto &button = data.buttons[i];
		const auto rect = buttonRect(i, count);
		if (button.primary) {
			p.setPen(Qt::NoPen);
			p.setBrush(stm->msgFileBg);
		} else {
			p.setPen(stm->msgFileBg->c);
			p.setBrush(Qt::NoBrush);
		}
		p.drawRoundedRect(rect, Scale(6), Scale(6));
		p.setFont(st::semiboldFont);
		p.setPen(button.primary
			? stm->historyFileRadialFg
			: stm->historyFileNameFg);
		p.drawText(rect, Qt::AlignCenter, button.text);
	}
}

TextState InviteCard::textState(QPoint point, StateRequest request) const {
	auto result = TextState(_parent);
	const auto data = layout();
	const auto count = int(data.buttons.size());
	for (auto i = 0; i != count; ++i) {
		if (buttonRect(i, count).contains(point)) {
			result.link = _links[int(data.buttons[i].action)];
			break;
		}
	}
	return result;
}

bool InviteCard::toggleSelectionByHandlerClick(
		const ClickHandlerPtr &p) const {
	return false;
}

bool InviteCard::dragItemByHandler(const ClickHandlerPtr &p) const {
	return false;
}

bool InviteCard::needsBubble() const {
	return true;
}

bool InviteCard::customInfoLayout() const {
	return false;
}

void InviteCard::perform(CardAction action, ClickContext context) const {
	const auto my = context.other.value<ClickHandlerContext>();
	const auto controller = my.sessionWindow.get();
	const auto room = Summary(_roomId);
	if (!controller || !room) {
		return;
	}
	const auto session = &controller->session();
	if (action == CardAction::Open) {
		ShowRoom(controller, *room);
		return;
	}
	const auto weak = my.sessionWindow;
	const auto join = (action == CardAction::Accept);
	const auto done = [=](Room answer, Error error) {
		const auto strong = weak.get();
		if (!strong) {
			return;
		} else if (error) {
			strong->showToast(ErrorText(error));
		} else if (join) {
			ShowRoom(strong, answer);
		} else {
			ApplySummary(answer);
		}
	};
	const auto name = join
		? u"join"_q
		: (action == CardAction::Decline)
		? u"decline"_q
		: u"cancel"_q;
	ChangeRoom(session, _roomId, name, done);
}

} // namespace

bool CanInvite(not_null<PeerData*> peer) {
	if (!Data::CanSendTexts(peer)) {
		return false;
	} else if (const auto user = peer->asUser()) {
		return !user->isBot()
			&& !user->isSelf()
			&& !user->isServiceUser();
	}
	return peer->isChat() || peer->isMegagroup();
}

void SendInvite(not_null<PeerData*> peer, const Room &room) {
	const auto history = peer->owner().history(peer);
	auto action = Api::SendAction(history);
	action.clearDraft = false;
	auto message = Api::MessageToSend(action);
	message.textWithTags = { InviteText(room) };
	message.webPage.removed = true;
	peer->session().api().sendMessage(std::move(message));
}

std::unique_ptr<HistoryView::Media> TryCreateInviteMedia(
		not_null<HistoryView::Element*> view) {
	const auto item = view->data();
	const auto media = item->media();
	if (item->isService() || (media && !media->webpage())) {
		// A photo or a file with such a caption stays what it is.
		return nullptr;
	}
	const auto &text = item->originalText().text;
	if (!text.contains(u"whitegrambeta?mg="_q)) {
		return nullptr;
	}
	const auto id = InviteRoomId(text);
	if (id.isEmpty()) {
		return nullptr;
	}
	return std::make_unique<InviteCard>(view, id);
}

QString InviteActionText() {
	return Tr("Пригласить в мини-игру", "Invite to a mini-game");
}

void AddAction(
		PeerData *peer,
		not_null<Window::SessionController*> controller,
		const Window::PeerMenuCallback &addAction) {
	if (!peer || !CanInvite(peer)) {
		return;
	}
	const auto weak = base::make_weak(controller);
	const auto callback = [=] {
		if (const auto strong = weak.get()) {
			ShowInvite(strong, peer);
		}
	};
	addAction(InviteActionText(), callback, &st::menuIconBot);
}

} // namespace WhiteFeatures::MiniGames
