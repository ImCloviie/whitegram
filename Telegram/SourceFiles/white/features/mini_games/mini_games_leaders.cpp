// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_leaders.h"

#include "data/data_session.h"
#include "data/data_user.h"
#include "main/main_session.h"
#include "ui/empty_userpic.h"
#include "ui/painter.h"
#include "white/features/mini_games/mini_games_state.h"
#include "window/window_session_controller.h"

#include "styles/style_basic.h"

#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QWheelEvent>

namespace WhiteFeatures::MiniGames {
namespace {

constexpr auto kTop = 100;
constexpr auto kShort = 10;
constexpr auto kPodiumPlaces = 3;
constexpr auto kPodium = 138;
constexpr auto kRow = 40;
constexpr auto kExpandDuration = crl::time(220);

[[nodiscard]] QColor WithAlpha(QColor color, int alpha) {
	color.setAlpha(alpha);
	return color;
}

// Gold, silver and bronze are the same in every theme.
[[nodiscard]] QColor Medal(int rank) {
	return (rank == 1)
		? QColor(0xF2, 0xB9, 0x33)
		: (rank == 2)
		? QColor(0xA9, 0xB4, 0xC2)
		: QColor(0xCD, 0x7F, 0x4B);
}

[[nodiscard]] QString TimeText(int seconds) {
	const auto rest = seconds % 60;
	return u"%1:%2"_q.arg(seconds / 60).arg(rest, 2, 10, QChar('0'));
}

} // namespace

LeadersWidget::LeadersWidget(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: BodyWidget(parent, controller) {
	const auto session = &controller->session();
	session->downloaderTaskFinished(
	) | rpl::on_next([=] { update(); }, lifetime());
	// The server learns the choice of this computer, then the table.
	_loading = true;
	SyncLeaderProfile(session, crl::guard(this, [=] { load(); }));
}

QString LeadersWidget::boardKey() const {
	return (_game == 0)
		? u"chess"_q
		: (_game == 2)
		? u"mines_online"_q
		: (u"mines_"_q + _level);
}

bool LeadersWidget::timed() const {
	return (_game == 1);
}

QString LeadersWidget::scoreText(const LeaderRow &row) const {
	return timed()
		? TimeText(row.score)
		: u"%1 : %2"_q.arg(row.score).arg(row.losses);
}

void LeadersWidget::load() {
	const auto board = boardKey();
	const auto done = [=](Leaders data, Error error) {
		if (board != boardKey()) {
			return;
		}
		_loading = false;
		_error = error;
		_data = error ? Leaders() : std::move(data);
		refresh();
	};
	_loading = true;
	_error = Error();
	FetchLeaders(
		&controller()->session(),
		board,
		kTop,
		crl::guard(this, done));
	refresh();
}

void LeadersWidget::choose(int game, const QString &level) {
	if (_game == game && _level == level) {
		return;
	}
	_game = game;
	_level = level;
	_data = Leaders();
	_scroll = 0;
	_expanded = false;
	_expand.stop();
	load();
}

void LeadersWidget::toggle() {
	_expanded = !_expanded;
	if (!_expanded) {
		_scroll = 0;
	}
	_expand.start(
		[=] { update(); },
		_expanded ? 0. : 1.,
		_expanded ? 1. : 0.,
		anim::Disabled() ? 0 : kExpandDuration,
		anim::easeOutCirc);
	refresh();
}

int LeadersWidget::contentHeight() const {
	const auto count = int(_data.rows.size());
	const auto rows = [&](int shown) {
		return std::max(std::min(count, shown) - kPodiumPlaces, 0);
	};
	const auto opened = _expand.value(_expanded ? 1. : 0.);
	const auto extra = (rows(kTop) - rows(kShort)) * opened;
	return Scaled(kPodium)
		+ Scaled(kRow) * rows(kShort)
		+ int(base::SafeRound(Scaled(kRow) * extra));
}

int LeadersWidget::maxScroll() const {
	return std::max(contentHeight() - _list.height(), 0);
}

bool LeadersWidget::pinned() const {
	const auto shown = _expanded ? kTop : kShort;
	return (_data.me.rank > shown)
		|| (_data.me.rank > int(_data.rows.size()));
}

void LeadersWidget::addChips(int &top) {
	const auto tall = Scaled(30);
	const auto skip = Scaled(6);
	auto left = _column.x();
	const auto add = [&](QString text, bool selected, Fn<void()> go) {
		const auto inner = st::semiboldFont->width(text);
		const auto wide = inner + 2 * Scaled(12);
		if (left > _column.x() && left + wide > _column.right() + 1) {
			left = _column.x();
			top += tall + skip;
		}
		buttons().add({
			.rect = QRect(left, top, wide, tall),
			.text = text,
			.click = std::move(go),
			.selected = selected,
		});
		left += wide + skip;
	};
	const auto game = [=](int index) {
		return [=] { choose(index, _level); };
	};
	const auto level = [=](const QString &name) {
		return [=] { choose(1, name); };
	};
	add(Tr("Шахматы", "Chess"), _game == 0, game(0));
	add(Tr("Сапёр", "Minesweeper"), _game == 1, game(1));
	add(Tr("Сапёр онлайн", "Minesweeper online"), _game == 2, game(2));
	top += tall + skip;
	if (!timed()) {
		return;
	}
	left = _column.x();
	const auto easy = u"easy"_q;
	const auto medium = u"medium"_q;
	const auto hard = u"hard"_q;
	add(Tr("Лёгкий", "Easy"), _level == easy, level(easy));
	add(Tr("Средний", "Medium"), _level == medium, level(medium));
	add(Tr("Сложный", "Hard"), _level == hard, level(hard));
	top += tall + skip;
}

void LeadersWidget::relayout() {
	const auto pad = Scaled(12);
	const auto wide = std::min(width() - 2 * pad, Scaled(440));
	_column = QRect((width() - wide) / 2, 0, std::max(wide, 1), height());
	auto top = pad;
	addChips(top);
	top += Scaled(22);

	auto bottom = height() - pad;
	const auto x = _column.x();
	const auto full = _column.width();
	const auto session = &controller()->session();
	const auto loaded = !_loading && !_error;
	_own = QRect();
	_note = QString();
	if (loaded && !_data.visible) {
		const auto tall = Scaled(32);
		bottom -= tall;
		buttons().add({
			.rect = QRect(x, bottom, full, tall),
			.text = Tr(
				"Показывать меня в таблице",
				"Show me in the leaderboard"),
			.click = [=] {
				SetLeaderVisible(
					session,
					true,
					crl::guard(this, [=] { load(); }));
			},
			.primary = true,
		});
		bottom -= Scaled(26);
		_noteRect = QRect(x, bottom, full, Scaled(26));
		_note = Tr(
			"Вы скрыты: другие не видят ваше имя и место",
			"You are hidden: others do not see your name");
	} else if (loaded) {
		bottom -= Scaled(32);
		_noteRect = QRect(x, bottom, full, Scaled(32));
		_note = Tr(
			"Ваше имя видно другим игрокам. "
			"Скрыть: шестерёнка вверху, «Таблица лидеров»",
			"Others see your name. "
			"To hide: the gear above, \"Leaderboard\"");
		if (pinned()) {
			bottom -= Scaled(kRow);
			_own = QRect(x, bottom, full, Scaled(kRow));
			bottom -= Scaled(6);
		}
	}
	if (loaded && int(_data.rows.size()) > kShort) {
		const auto tall = Scaled(32);
		bottom -= tall;
		buttons().add({
			.rect = QRect(x, bottom, full, tall),
			.text = _expanded
				? Tr("Свернуть до топ-10", "Back to top 10")
				: Tr("Показать топ-100", "Show the top 100"),
			.click = [=] { toggle(); },
		});
		bottom -= Scaled(8);
	}
	if (_error) {
		const auto tall = Scaled(32);
		const auto half = std::min(_column.width(), Scaled(200));
		buttons().add({
			.rect = QRect(
				_column.x() + (_column.width() - half) / 2,
				top + Scaled(70),
				half,
				tall),
			.text = Tr("Повторить", "Retry"),
			.click = [=] { load(); },
			.primary = true,
		});
	}
	_list = QRect(
		_column.x(),
		top,
		_column.width(),
		std::max(bottom - top, 0));
	_scroll = std::clamp(_scroll, 0, maxScroll());
}

void LeadersWidget::paintPhoto(
		QPainter &p,
		const LeaderRow &row,
		QRect rect) {
	const auto &owner = controller()->session().data();
	if (const auto user = owner.userLoaded(UserId(row.userId))) {
		user->paintUserpic(
			p,
			_userpics[row.userId],
			rect.x(),
			rect.y(),
			rect.width(),
			true);
		return;
	}
	// A stranger to this account: the initials on the color of the id.
	const auto index = Ui::EmptyUserpic::ColorIndex(row.userId);
	const auto empty = Ui::EmptyUserpic(
		Ui::EmptyUserpic::UserpicColor(index),
		row.name);
	empty.paintCircle(p, rect.x(), rect.y(), width(), rect.width());
}

void LeadersWidget::paintPodium(
		QPainter &p,
		const Palette &palette,
		int top) {
	const auto gap = Scaled(8);
	const auto cell = (_list.width() - 2 * gap) / kPodiumPlaces;
	const auto count = std::min(int(_data.rows.size()), kPodiumPlaces);
	const auto self = selfId();
	// The first place stands in the middle and above the other two.
	const auto slots = { 1, 0, 2 };
	const auto drops = { 0, 14, 24 };
	auto left = _list.x();
	for (const auto index : slots) {
		const auto x = left;
		left += cell + gap;
		if (index >= count) {
			continue;
		}
		const auto &row = _data.rows[index];
		const auto drop = Scaled(*(begin(drops) + index));
		const auto card = QRect(
			x,
			top + drop,
			cell,
			Scaled(kPodium) - Scaled(8) - drop);
		const auto medal = Medal(index + 1);
		const auto radius = Rounding(palette, Scaled(kPodium));
		const auto own = (row.userId == self);
		p.setPen(QPen(medal, own ? Scaled(3) : Scaled(2)));
		p.setBrush(own
			? WithAlpha(palette.accent, 60)
			: WithAlpha(medal, 34));
		const auto inner = card.adjusted(1, 1, -1, -1);
		p.drawRoundedRect(inner, radius, radius);

		const auto side = Scaled(index ? 40 : 52);
		const auto photo = QRect(
			card.x() + (card.width() - side) / 2,
			card.y() + Scaled(10),
			side,
			side);
		paintPhoto(p, row, photo);
		const auto badge = Scaled(20);
		const auto place = QRect(
			photo.right() - badge * 2 / 3,
			photo.bottom() - badge * 2 / 3,
			badge,
			badge);
		p.setPen(Qt::NoPen);
		p.setBrush(medal);
		p.drawEllipse(place);
		p.setPen(QColor(0x1B, 0x1B, 0x1B));
		p.setFont(Font(Scaled(12), true));
		const auto digit = QString::number(index + 1);
		p.drawText(place, Qt::AlignCenter, digit);

		const auto text = card.adjusted(Scaled(6), 0, -Scaled(6), 0);
		const auto font = Font(Scaled(13), true);
		const auto name = QRect(
			text.x(),
			photo.bottom() + Scaled(8),
			text.width(),
			Scaled(18));
		p.setPen(palette.fg);
		p.setFont(font);
		p.drawText(
			name,
			Qt::AlignCenter,
			QFontMetrics(font).elidedText(
				row.name,
				Qt::ElideRight,
				name.width()));
		p.setPen(palette.subFg);
		p.setFont(Font(Scaled(12)));
		p.drawText(
			name.translated(0, Scaled(18)),
			Qt::AlignCenter,
			scoreText(row));
	}
}

void LeadersWidget::paintRow(
		QPainter &p,
		const Palette &palette,
		const LeaderRow &row,
		QRect rect) {
	const auto pad = Scaled(8);
	if (row.userId == selfId()) {
		const auto radius = Rounding(palette, rect.height());
		p.setPen(Qt::NoPen);
		p.setBrush(WithAlpha(palette.accent, 60));
		p.drawRoundedRect(rect.adjusted(0, 1, 0, -1), radius, radius);
	}
	const auto number = Scaled(34);
	p.setPen(palette.subFg);
	p.setFont(Font(Scaled(13), true));
	p.drawText(
		QRect(rect.x(), rect.y(), number, rect.height()),
		Qt::AlignCenter,
		QString::number(row.rank));
	const auto side = Scaled(28);
	const auto photo = QRect(
		rect.x() + number + Scaled(2),
		rect.y() + (rect.height() - side) / 2,
		side,
		side);
	paintPhoto(p, row, photo);
	const auto score = scoreText(row);
	const auto bold = Font(Scaled(13), true);
	const auto scoreWidth = QFontMetrics(bold).horizontalAdvance(score);
	const auto right = rect.right() + 1 - pad;
	p.setPen(palette.fg);
	p.setFont(bold);
	const auto tall = rect.height();
	p.drawText(
		QRect(right - scoreWidth, rect.y(), scoreWidth, tall),
		Qt::AlignRight | Qt::AlignVCenter,
		score);
	const auto font = Font(Scaled(14));
	const auto left = photo.right() + 1 + pad;
	const auto name = QRect(
		left,
		rect.y(),
		std::max(right - scoreWidth - pad - left, 0),
		rect.height());
	p.setFont(font);
	p.drawText(
		name,
		Qt::AlignLeft | Qt::AlignVCenter,
		QFontMetrics(font).elidedText(
			row.name,
			Qt::ElideRight,
			name.width()));
}

void LeadersWidget::paintNote(QPainter &p, const Palette &palette) {
	const auto text = _loading
		? Tr("Загрузка…", "Loading…")
		: _error
		? ErrorText(_error)
		: Tr("Пока никто не сыграл", "Nobody has played yet");
	const auto box = QRect(
		_list.x(),
		_list.y(),
		_list.width(),
		std::min(_list.height(), Scaled(60)));
	p.setPen(palette.subFg);
	p.setFont(Font(Scaled(14)));
	p.drawText(box, Qt::AlignCenter | Qt::TextWordWrap, text);
}

void LeadersWidget::paintContent(QPainter &p, const Palette &palette) {
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(palette.subFg);
	p.setFont(Font(Scaled(12)));
	const auto caption = QRect(
		_list.x(),
		_list.y() - Scaled(22),
		_list.width(),
		Scaled(18));
	p.drawText(
		caption,
		Qt::AlignLeft | Qt::AlignVCenter,
		timed()
			? Tr("Лучшее время игры", "The best time of a game")
			: Tr("Победы : поражения", "Wins : losses"));
	if (_loading || _error || _data.rows.empty()) {
		paintNote(p, palette);
	} else {
		_scroll = std::clamp(_scroll, 0, maxScroll());
		const auto top = _list.y() - _scroll;
		const auto row = Scaled(kRow);
		p.save();
		p.setClipRect(_list);
		paintPodium(p, palette, top);
		const auto count = int(_data.rows.size());
		const auto opened = _expand.value(_expanded ? 1. : 0.);
		for (auto i = kPodiumPlaces; i < count; ++i) {
			const auto y = top
				+ Scaled(kPodium)
				+ (i - kPodiumPlaces) * row;
			const auto closed = (i >= kShort) && (opened <= 0.);
			if (y >= _list.bottom() || closed) {
				break;
			} else if (y + row < _list.y()) {
				continue;
			}
			// The places below the tenth fade in with the list.
			p.setOpacity((i < kShort) ? 1. : opened);
			paintRow(
				p,
				palette,
				_data.rows[i],
				QRect(_list.x(), y, _list.width(), row));
		}
		p.restore();
		const auto most = maxScroll();
		if (most > 0) {
			// A thin bar shows where the list is.
			const auto full = contentHeight();
			const auto tall = std::max(
				_list.height() * _list.height() / full,
				Scaled(18));
			const auto way = _list.height() - tall;
			p.setPen(Qt::NoPen);
			p.setBrush(WithAlpha(palette.subFg, 110));
			p.drawRoundedRect(
				QRect(
					_list.right() + Scaled(3),
					_list.y() + way * _scroll / most,
					Scaled(3),
					tall),
				Scaled(2),
				Scaled(2));
		}
	}
	if (!_own.isNull()) {
		paintRow(p, palette, _data.me, _own);
	}
	if (!_note.isEmpty()) {
		p.setPen(palette.subFg);
		p.setFont(Font(Scaled(12)));
		p.drawText(
			_noteRect,
			Qt::AlignCenter | Qt::TextWordWrap,
			_note);
	}
}

void LeadersWidget::wheelEvent(QWheelEvent *e) {
	e->accept();
	const auto delta = e->pixelDelta().isNull()
		? (e->angleDelta().y() * Scaled(kRow) / 60)
		: e->pixelDelta().y();
	const auto now = std::clamp(_scroll - delta, 0, maxScroll());
	if (now != _scroll) {
		_scroll = now;
		update();
	}
}

} // namespace WhiteFeatures::MiniGames
