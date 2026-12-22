// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_panel.h"

#include "base/invoke_queued.h"
#include "data/data_peer.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "styles/palette.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "white/features/glass_effect/glass_effect.h"
#include "white/features/mini_games/mini_games_chess.h"
#include "white/features/mini_games/mini_games_leaders.h"
#include "white/features/mini_games/mini_games_lobby.h"
#include "white/features/mini_games/mini_games_look.h"
#include "white/features/mini_games/mini_games_mines.h"
#include "white/features/mini_games/mini_games_state.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include "styles/style_basic.h"
#include "styles/style_layers.h"

#include <QtCore/QCoreApplication>
#include <QtGui/QMouseEvent>

namespace WhiteFeatures::MiniGames {
namespace {

constexpr auto kBar = 44;
constexpr auto kMinSide = 300;
constexpr auto kDefaultSide = 400;
constexpr auto kMinFloat = 280;
constexpr auto kLookBoxHeight = 460;

enum class Drag {
	None,
	Move,
	Resize,
	Side,
};

class Panel final : public Ui::RpWidget {
public:
	Panel(
		not_null<MainWidget*> parent,
		not_null<Window::SessionController*> controller);
	~Panel();

	void appear();
	[[nodiscard]] int dock(int right, int available);

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void leaveEventHook(QEvent *e) override;

private:
	[[nodiscard]] QString title() const;
	[[nodiscard]] QString bodyKey() const;
	[[nodiscard]] Drag dragAt(QPoint point) const;
	[[nodiscard]] QRect floatRect() const;
	void setMode(ViewMode mode);
	void applyMode();
	void applyFloat();
	void growFloat();
	void relayoutParent();
	void layoutBar();
	void syncBody();
	void closePanel();
	void dragTo(QPoint global);

	const not_null<Window::SessionController*> _controller;
	QPointer<BodyWidget> _body;
	QString _bodyKey;
	QSize _wanted;
	Buttons _buttons;
	QPoint _cursor = QPoint(-1, -1);
	// How the panel is shown now: a narrow window turns Side into Float.
	ViewMode _shown = ViewMode::Full;
	Drag _drag = Drag::None;
	QPoint _dragStart;
	QRect _dragGeometry;
	int _dockRight = 0;
	bool _dockCalled = false;

};

[[nodiscard]] std::vector<QPointer<Panel>> &Panels() {
	static auto result = std::vector<QPointer<Panel>>();
	return result;
}

[[nodiscard]] Panel *PanelFor(QWidget *content) {
	for (const auto &panel : Panels()) {
		if (panel && panel->parentWidget() == content) {
			return panel.data();
		}
	}
	return nullptr;
}

Panel::Panel(
	not_null<MainWidget*> parent,
	not_null<Window::SessionController*> controller)
: Ui::RpWidget(parent)
, _controller(controller) {
	setMouseTracking(true);
	Panels().push_back(this);

	parent->sizeValue(
	) | rpl::on_next([=] {
		_dockCalled = false;
		InvokeQueued(this, [=] {
			// One column has no place beside the chat.
			const auto side = (PrefsRef().mode == ViewMode::Side);
			if (side && !_dockCalled) {
				relayoutParent();
			}
			if (side && !_dockCalled) {
				applyFloat();
			} else if (!side) {
				applyMode();
			}
		});
	}, lifetime());

	rpl::merge(
		Game().changes.events(),
		style::PaletteChanged()
	) | rpl::on_next([=] {
		syncBody();
		growFloat();
		layoutBar();
		update();
		const auto notice = base::take(Game().notice);
		if (!notice.isEmpty()) {
			_controller->showToast(notice);
		}
	}, lifetime());
}

Panel::~Panel() {
	GlassEffect::DropSpotBackdrop(this);
	auto &panels = Panels();
	panels.erase(
		ranges::remove_if(panels, [&](const QPointer<Panel> &panel) {
			return !panel || (panel.data() == this);
		}),
		end(panels));
	if (panels.empty()) {
		// Nobody looks at the game: the server is not asked anymore.
		auto &game = Game();
		game.pollerLifetime.destroy();
		game.poller = nullptr;
	}
}

QString Panel::title() const {
	const auto &game = Game();
	if (game.screen == Screen::SoloMines) {
		return Tr("Сапёр", "Minesweeper");
	} else if (game.screen == Screen::Look) {
		return Tr("Оформление игр", "Games appearance");
	} else if (game.screen == Screen::Leaders) {
		return Tr("Таблица лидеров", "Leaderboard");
	} else if (game.screen == Screen::Online) {
		const auto &room = game.room;
		return GameName(room.game)
			+ u" · "_q
			+ ParamsText(room.game, room.params);
	}
	return Tr("Мини-игры", "Mini-games");
}

QString Panel::bodyKey() const {
	const auto &game = Game();
	switch (game.screen) {
	case Screen::SoloMines: return u"solo"_q;
	case Screen::Online: return game.room.game;
	case Screen::Look: return u"look"_q;
	case Screen::Leaders: return u"leaders"_q;
	case Screen::Lobby:
	case Screen::Setup: break;
	}
	return u"lobby"_q;
}

void Panel::syncBody() {
	const auto key = bodyKey();
	if (_body && key == _bodyKey) {
		return;
	}
	if (const auto old = _body.data()) {
		// The old screen may be inside its own click handler now.
		old->hide();
		old->deleteLater();
	}
	_bodyKey = key;
	if (key == u"lobby"_q) {
		_body = Ui::CreateChild<LobbyWidget>(this, _controller);
	} else if (key == u"look"_q) {
		_body = Ui::CreateChild<LookWidget>(this, _controller);
	} else if (key == u"leaders"_q) {
		_body = Ui::CreateChild<LeadersWidget>(this, _controller);
	} else if (key == u"chess"_q) {
		_body = Ui::CreateChild<ChessWidget>(this, _controller);
	} else {
		_body = Ui::CreateChild<MinesWidget>(this, _controller);
	}
	const auto bar = Scaled(kBar);
	_body->setGeometry(0, bar, width(), std::max(height() - bar, 0));
	_body->show();
}

void Panel::layoutBar() {
	_buttons.clear();
	const auto side = Scaled(32);
	const auto top = (Scaled(kBar) - side) / 2;
	const auto skip = Scaled(4);
	const auto screen = Game().screen;
	if (screen != Screen::Lobby) {
		const auto look = (screen == Screen::Look);
		_buttons.add({
			.rect = QRect(Scaled(6), top, side, side),
			.click = [=] { look ? LeaveLook() : ShowLobby(); },
			.glyph = Glyph::Back,
		});
	}
	auto left = width() - Scaled(6) - side;
	_buttons.add({
		.rect = QRect(left, top, side, side),
		.click = [=] { closePanel(); },
		.glyph = Glyph::Close,
	});
	const auto modes = {
		std::pair(ViewMode::Float, Glyph::Float),
		std::pair(ViewMode::Side, Glyph::Side),
		std::pair(ViewMode::Full, Glyph::Full),
	};
	for (const auto &[mode, glyph] : modes) {
		left -= side + skip;
		_buttons.add({
			.rect = QRect(left, top, side, side),
			.click = [=] { setMode(mode); },
			.glyph = glyph,
			.selected = (PrefsRef().mode == mode),
		});
	}
	left -= side + skip;
	_buttons.add({
		.rect = QRect(left, top, side, side),
		.click = [] { ShowLook(); },
		.glyph = Glyph::Gear,
		.selected = (screen == Screen::Look),
	});
}

QRect Panel::floatRect() const {
	const auto outer = parentWidget()->rect();
	auto rect = PrefsRef().floating;
	if (rect.isEmpty()) {
		const auto size = QSize(Scaled(380), Scaled(500));
		const auto margin = Scaled(24);
		rect = QRect(
			outer.width() - size.width() - margin,
			outer.height() - size.height() - margin,
			size.width(),
			size.height());
	}
	// A game sets its own floor: cells and squares stay readable.
	const auto floor = Scaled(kMinFloat);
	const auto game = _body ? _body->minimalSize() : QSize();
	const auto least = QSize(
		std::max(floor, game.width()),
		std::max(floor, game.height() + Scaled(kBar)));
	const auto wide = std::clamp(
		rect.width(),
		std::min(least.width(), outer.width()),
		outer.width());
	const auto tall = std::clamp(
		rect.height(),
		std::min(least.height(), outer.height()),
		outer.height());
	return QRect(
		std::clamp(rect.x(), 0, outer.width() - wide),
		std::clamp(rect.y(), 0, outer.height() - tall),
		wide,
		tall);
}

void Panel::growFloat() {
	const auto wanted = _body ? _body->wantedSize() : QSize();
	if (_shown != ViewMode::Float || wanted == _wanted) {
		return;
	}
	// Once per game or level: after that the user sizes the window.
	_wanted = wanted;
	const auto now = geometry();
	const auto size = now.size().expandedTo(
		wanted + QSize(0, Scaled(kBar)));
	// The window grows up and to the left: it sits in the right corner.
	PrefsRef().floating = QRect(
		now.x() + now.width() - size.width(),
		now.y() + now.height() - size.height(),
		size.width(),
		size.height());
	setGeometry(floatRect());
}

void Panel::applyFloat() {
	_shown = ViewMode::Float;
	setGeometry(floatRect());
	growFloat();
	raise();
	update();
}

void Panel::relayoutParent() {
	const auto parent = parentWidget();
	auto event = QResizeEvent(parent->size(), parent->size());
	QCoreApplication::sendEvent(parent, &event);
}

void Panel::applyMode() {
	const auto mode = PrefsRef().mode;
	const auto wasSide = (_shown == ViewMode::Side);
	if (mode == ViewMode::Full) {
		_shown = mode;
		setGeometry(parentWidget()->rect());
	} else if (mode == ViewMode::Float) {
		applyFloat();
	}
	if (mode == ViewMode::Side || wasSide) {
		// The main widget asks DockWidth() while it lays itself out.
		_dockCalled = false;
		if (mode != ViewMode::Side) {
			_shown = mode;
		}
		relayoutParent();
		if (mode == ViewMode::Side && _shown != ViewMode::Side) {
			applyFloat();
		}
	}
	if (_shown != ViewMode::Float) {
		GlassEffect::DropSpotBackdrop(this);
	}
	raise();
	update();
}

int Panel::dock(int right, int available) {
	_dockCalled = true;
	if (isHidden() || PrefsRef().mode != ViewMode::Side) {
		return 0;
	}
	const auto minimum = Scaled(kMinSide);
	if (available < minimum) {
		applyFloat();
		return 0;
	}
	const auto saved = PrefsRef().sideWidth;
	const auto wide = std::clamp(
		saved ? saved : Scaled(kDefaultSide),
		minimum,
		available);
	const auto parent = parentWidget();
	_shown = ViewMode::Side;
	_dockRight = right;
	const auto left = parent->width() - right - wide;
	setGeometry(left, 0, wide, parent->height());
	return wide;
}

void Panel::setMode(ViewMode mode) {
	auto &prefs = PrefsRef();
	if (prefs.mode != mode) {
		prefs.mode = mode;
		SavePrefs();
	}
	applyMode();
	layoutBar();
}

void Panel::appear() {
	SyncLeaderProfile(&_controller->session());
	syncBody();
	show();
	applyMode();
	layoutBar();
	setFocus();
}

void Panel::closePanel() {
	const auto docked = (_shown == ViewMode::Side);
	// Qt hands the focus of a hidden widget to the chats search field.
	_controller->content()->setInnerFocus();
	hide();
	if (docked) {
		relayoutParent();
	}
	// A panel that waits for its deletion must not be shown again.
	auto &panels = Panels();
	panels.erase(
		ranges::remove_if(panels, [&](const QPointer<Panel> &panel) {
			return (panel.data() == this);
		}),
		end(panels));
	deleteLater();
}

Drag Panel::dragAt(QPoint point) const {
	if (_shown == ViewMode::Side) {
		return (point.x() < Scaled(6)) ? Drag::Side : Drag::None;
	} else if (_shown != ViewMode::Float) {
		return Drag::None;
	}
	const auto grip = Scaled(16);
	const auto corner = QRect(
		width() - grip,
		height() - grip,
		grip,
		grip);
	return corner.contains(point)
		? Drag::Resize
		: (point.y() < Scaled(kBar))
		? Drag::Move
		: Drag::None;
}

void Panel::dragTo(QPoint global) {
	const auto parent = parentWidget();
	const auto delta = global - _dragStart;
	auto &prefs = PrefsRef();
	if (_drag == Drag::Side) {
		const auto edge = parent->mapFromGlobal(global).x();
		prefs.sideWidth = std::max(
			parent->width() - _dockRight - edge,
			Scaled(kMinSide));
		relayoutParent();
		return;
	}
	auto rect = _dragGeometry;
	if (_drag == Drag::Move) {
		rect.translate(delta);
	} else {
		rect.setWidth(rect.width() + delta.x());
		rect.setHeight(rect.height() + delta.y());
	}
	prefs.floating = rect;
	prefs.floating = floatRect();
	setGeometry(prefs.floating);
}

void Panel::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto palette = Colors();
	const auto bar = Scaled(kBar);
	const auto &look = PrefsRef().look;
	const auto glass = (look.backdrop == Backdrop::Glass)
		&& (GlassEffect::BackgroundOpacity() < 1.);
	const auto rounded = (_shown == ViewMode::Float) ? Scaled(10) : 0;
	auto fill = palette.bg;
	if (glass) {
		// Blurred chat under a film dense enough to read the text.
		const auto area = rect();
		GlassEffect::PaintSpotBackdrop(p, this, area, rounded);
		fill.setAlphaF(look.glass / 100.);
	} else {
		GlassEffect::DropSpotBackdrop(this);
	}
	if (_shown == ViewMode::Float) {
		const auto radius = rounded;
		auto border = palette.fg;
		border.setAlpha(40);
		p.setPen(QPen(border, 1.));
		p.setBrush(fill);
		p.drawRoundedRect(
			QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
			radius,
			radius);
		const auto grip = Scaled(5);
		p.setPen(QPen(palette.subFg, 1.));
		for (auto i = 1; i != 3; ++i) {
			p.drawLine(
				width() - i * grip - 2,
				height() - 3,
				width() - 3,
				height() - i * grip - 2);
		}
	} else {
		p.fillRect(rect(), fill);
		if (_shown == ViewMode::Side) {
			const auto line = st::lineWidth;
			p.fillRect(0, 0, line, height(), st::shadowFg);
		}
	}
	const auto line = st::lineWidth;
	p.fillRect(0, bar - line, width(), line, st::shadowFg);
	const auto back = (Game().screen != Screen::Lobby);
	const auto left = back ? Scaled(46) : Scaled(16);
	const auto right = Scaled(6) + 5 * (Scaled(32) + Scaled(4));
	const auto available = width() - left - right;
	if (available > 0) {
		p.setPen(palette.fg);
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(left, 0, available, bar),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::semiboldFont->elided(title(), available));
	}
	_buttons.paint(p, _cursor, palette);
}

void Panel::resizeEvent(QResizeEvent *e) {
	const auto bar = Scaled(kBar);
	if (_body) {
		const auto tall = std::max(height() - bar, 0);
		_body->setGeometry(0, bar, width(), tall);
	}
	layoutBar();
}

void Panel::keyPressEvent(QKeyEvent *e) {
	// A key that goes on to the chats would start a search there.
	if (_body && _body->handleKey(e)) {
		// The game took the key: the moves are browsed by arrows.
	} else if (e->key() == Qt::Key_Escape) {
		closePanel();
	}
	e->accept();
}

void Panel::mousePressEvent(QMouseEvent *e) {
	_cursor = e->pos();
	if (e->button() != Qt::LeftButton || _buttons.click(_cursor)) {
		return;
	}
	_drag = dragAt(_cursor);
	_dragStart = e->globalPosition().toPoint();
	_dragGeometry = geometry();
}

void Panel::mouseMoveEvent(QMouseEvent *e) {
	_cursor = e->pos();
	if (_drag != Drag::None) {
		dragTo(e->globalPosition().toPoint());
		return;
	}
	const auto drag = dragAt(_cursor);
	setCursor(_buttons.has(_cursor)
		? style::cur_pointer
		: (drag == Drag::Side)
		? style::cur_sizehor
		: (drag == Drag::Resize)
		? style::cur_sizefdiag
		: style::cur_default);
	update();
}

void Panel::mouseReleaseEvent(QMouseEvent *e) {
	if (_drag != Drag::None) {
		_drag = Drag::None;
		SavePrefs();
	}
}

void Panel::wheelEvent(QWheelEvent *e) {
	e->accept();
}

void Panel::leaveEventHook(QEvent *e) {
	_cursor = QPoint(-1, -1);
	update();
}

// The screen outlives the panel: only a game that goes on is reopened.
void DropStaleScreen() {
	auto &game = Game();
	if (game.screen == Screen::Look) {
		game.screen = std::exchange(game.back, Screen::Lobby);
	}
	const auto state = game.solo
		? game.solo->state()
		: Mines::State::Lost;
	const auto going = (state == Mines::State::Ready)
		|| (state == Mines::State::Playing);
	const auto solo = (game.screen == Screen::SoloMines) && going;
	const auto online = (game.screen == Screen::Online)
		&& game.room.valid()
		&& !game.room.over();
	if (!solo && !online) {
		game.screen = Screen::Lobby;
	}
}

void PrepareGame(not_null<Window::SessionController*> controller) {
	auto &game = Game();
	const auto session = &controller->session();
	if (game.screen != Screen::Online) {
		return;
	} else if (game.session.get() != session) {
		// The game belongs to another account.
		game.pollerLifetime.destroy();
		game.poller = nullptr;
		game.room = Room();
		game.screen = Screen::Lobby;
	} else if (!game.poller) {
		OpenRoom(session, game.room);
	}
}

} // namespace

void Show(not_null<Window::SessionController*> controller) {
	DropStaleScreen();
	PrepareGame(controller);
	ResumeRoom();
	// The panel lives in the chats area: any layer would cover it.
	controller->window().hideSettingsAndLayer(anim::type::normal);
	const auto content = controller->content();
	auto panel = PanelFor(content);
	if (!panel) {
		panel = Ui::CreateChild<Panel>(content.get(), controller);
	}
	panel->appear();
	// A panel that was already open learns about the dropped screen.
	Game().changes.fire({});
}

void ShowInvite(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	auto &game = Game();
	game.targetPeer = peer->id;
	game.screen = Screen::Lobby;
	Show(controller);
	game.changes.fire({});
}

void ShowRoom(
		not_null<Window::SessionController*> controller,
		const Room &room) {
	OpenRoom(&controller->session(), room);
	Show(controller);
}

void ShowAppearance(not_null<Window::SessionController*> controller) {
	// The same screen as behind the gear of the panel, in a box.
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		const auto title = Tr("Оформление игр", "Games appearance");
		box->setTitle(rpl::single(title));
		box->setWidth(st::boxWideWidth);
		const auto look = box->addRow(
			object_ptr<LookWidget>(box, controller),
			style::margins());
		look->setSolid();
		look->resize(st::boxWideWidth, Scaled(kLookBoxHeight));
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

int DockWidth(not_null<QWidget*> content, int right, int available) {
	const auto panel = PanelFor(content);
	return panel ? panel->dock(right, available) : 0;
}

void Raise(not_null<QWidget*> content) {
	if (const auto panel = PanelFor(content)) {
		panel->raise();
	}
}

} // namespace WhiteFeatures::MiniGames
