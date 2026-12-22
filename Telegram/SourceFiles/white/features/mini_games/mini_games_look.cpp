// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_look.h"

#include "lang/lang_keys.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/color_editor.h"
#include "ui/painter.h"
#include "white/features/glass_effect/glass_effect.h"
#include "white/features/mini_games/mini_games_state.h"
#include "window/window_session_controller.h"

#include "styles/style_basic.h"

#include <QtGui/QWheelEvent>

namespace WhiteFeatures::MiniGames {
namespace {

constexpr auto kGlassStep = 5;

[[nodiscard]] Look &Now() {
	return PrefsRef().look;
}

} // namespace

LookWidget::LookWidget(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: BodyWidget(parent, controller) {
}

void LookWidget::setSolid() {
	_solid = true;
	update();
}

QRect LookWidget::column() const {
	const auto pad = Scaled(14);
	const auto wide = std::min(width() - 2 * pad, Scaled(440));
	return QRect((width() - wide) / 2, 0, std::max(wide, 1), height());
}

void LookWidget::addTitle(int &top, const QString &text) {
	const auto area = column();
	const auto tall = Scaled(20);
	_labels.push_back({ QRect(area.x(), top, area.width(), tall), text });
	top += tall + Scaled(4);
}

void LookWidget::addRow(int &top, const std::vector<Chip> &chips) {
	const auto area = column();
	const auto tall = Scaled(30);
	const auto skip = Scaled(6);
	const auto dot = Scaled(14);
	auto left = area.x();
	for (const auto &chip : chips) {
		const auto sample = chip.swatch.isValid();
		const auto wide = st::semiboldFont->width(chip.text)
			+ 2 * Scaled(12)
			+ (sample ? (dot + Scaled(6)) : 0);
		const auto right = area.x() + area.width();
		if (left > area.x() && left + wide > right) {
			left = area.x();
			top += tall + skip;
		}
		// The sample sits where the leading spaces of the text are.
		buttons().add({
			.rect = QRect(left, top, wide, tall),
			.text = chip.text,
			.click = chip.click,
			.selected = chip.selected,
			.disabled = chip.disabled,
		});
		if (sample) {
			_swatches.push_back({
				QRect(
					left + Scaled(6),
					top + (tall - dot) / 2,
					dot,
					dot),
				chip.swatch,
			});
		}
		left += wide + skip;
	}
	top += tall + Scaled(12);
}

void LookWidget::pickColor(
		const QString &title,
		QColor current,
		Fn<void(QColor)> done) {
	const auto apply = crl::guard(this, done);
	controller()->show(Box([=](not_null<Ui::GenericBox*> box) {
		const auto editor = box->addRow(object_ptr<ColorEditor>(
			box,
			ColorEditor::Mode::HSL,
			current));
		const auto save = [=] {
			auto color = editor->color();
			color.setAlpha(255);
			apply(color);
			box->closeBox();
		};
		editor->submitRequests(
		) | rpl::on_next(save, editor->lifetime());
		box->setFocusCallback([=] { editor->setInnerFocus(); });
		box->addButton(tr::lng_settings_save(), save);
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
		box->setTitle(rpl::single(title));
		box->setWidth(editor->width());
	}));
}

void LookWidget::addBackdrop(int &top) {
	const auto &look = Now();
	const auto set = [](Backdrop backdrop) {
		Now().backdrop = backdrop;
		LookChanged();
	};
	const auto own = [=] {
		const auto title = Tr("Фон панели", "Panel background");
		const auto done = [=](QColor color) {
			Now().bg = color;
			set(Backdrop::Custom);
		};
		pickColor(title, Colors().bg, done);
	};
	addTitle(top, Tr("Фон панели", "Panel background"));
	const auto row1 = std::vector<Chip>{
		{
			.text = Tr("Как в теме", "From the theme"),
			.selected = (look.backdrop == Backdrop::Theme),
			.click = [=] { set(Backdrop::Theme); },
		},
		{
			.text = Tr("Стекло", "Glass"),
			.selected = (look.backdrop == Backdrop::Glass),
			.click = [=] { set(Backdrop::Glass); },
		},
		{
			.text = Tr("Свой цвет", "Own color"),
			.selected = (look.backdrop == Backdrop::Custom),
			.click = [=] {
				const auto kind = Now().backdrop;
				const auto ready = Now().bg.isValid();
				if (ready && kind != Backdrop::Custom) {
					set(Backdrop::Custom);
				} else {
					own();
				}
			},
			.swatch = look.bg,
		},
	};
	addRow(top, row1);
	if (look.backdrop != Backdrop::Glass) {
		return;
	}
	const auto change = [](int delta) {
		auto &glass = Now().glass;
		glass = std::clamp(glass + delta, kGlassMin, kGlassMax);
		LookChanged();
	};
	const auto density = Tr("Плотность %1 %", "Density %1%");
	if (GlassEffect::BackgroundOpacity() >= 1.) {
		const auto off = Tr(
			"Эффект стекла Whitegram выключен: фон как в теме.",
			"The Whitegram glass effect is off: theme colors.");
		addTitle(top, off);
	}
	const auto row2 = std::vector<Chip>{
		{
			.text = u"−"_q,
			.click = [=] { change(-kGlassStep); },
			.disabled = (look.glass <= kGlassMin),
		},
		{
			.text = density.arg(look.glass),
			.disabled = true,
		},
		{
			.text = u"+"_q,
			.click = [=] { change(kGlassStep); },
			.disabled = (look.glass >= kGlassMax),
		},
	};
	addRow(top, row2);
}

void LookWidget::addAccent(int &top) {
	const auto &look = Now();
	const auto title = Tr("Акцентный цвет", "Accent color");
	addTitle(top, title);
	const auto row3 = std::vector<Chip>{
		{
			.text = Tr("Из темы", "From the theme"),
			.selected = !look.accent.isValid(),
			.click = [] {
				Now().accent = QColor();
				LookChanged();
			},
		},
		{
			.text = Tr("Свой цвет", "Own color"),
			.selected = look.accent.isValid(),
			.click = [=] {
				const auto done = [](QColor color) {
					Now().accent = color;
					LookChanged();
				};
				pickColor(title, Colors().accent, done);
			},
			.swatch = look.accent,
		},
	};
	addRow(top, row3);
}

void LookWidget::addBoard(int &top) {
	const auto &look = Now();
	const auto names = {
		Tr("Тема", "Theme"),
		Tr("Дерево", "Wood"),
		Tr("Зелёная", "Green"),
		Tr("Синяя", "Blue"),
		Tr("Серая", "Gray"),
	};
	auto chips = std::vector<Chip>();
	auto index = 0;
	for (const auto &name : names) {
		chips.push_back({
			.text = name,
			.selected = (look.board == index),
			.click = [=] {
				Now().board = index;
				LookChanged();
			},
			.swatch = BoardPreset(index).dark,
		});
		++index;
	}
	chips.push_back({
		.text = Tr("Свои цвета", "Own colors"),
		.selected = (look.board < 0),
		.click = [] {
			// The own board starts from the colors shown now.
			const auto palette = Colors();
			auto &look = Now();
			if (!look.light.isValid() || !look.dark.isValid()) {
				look.light = palette.lightSquare;
				look.dark = palette.darkSquare;
			}
			look.board = -1;
			LookChanged();
		},
	});
	addTitle(top, Tr("Шахматная доска", "Chess board"));
	addRow(top, chips);
	if (look.board < 0) {
		const auto pick = [=](bool light) {
			const auto title = light
				? Tr("Светлые клетки", "Light squares")
				: Tr("Тёмные клетки", "Dark squares");
			const auto now = light ? Now().light : Now().dark;
			const auto done = [=](QColor color) {
				(light ? Now().light : Now().dark) = color;
				LookChanged();
			};
			pickColor(title, now, done);
		};
		const auto row4 = std::vector<Chip>{
			{
				.text = Tr("Светлые клетки", "Light squares"),
				.click = [=] { pick(true); },
				.swatch = look.light,
			},
			{
				.text = Tr("Тёмные клетки", "Dark squares"),
				.click = [=] { pick(false); },
				.swatch = look.dark,
			},
		};
		addRow(top, row4);
	}
	const auto flat = [](bool value) {
		Now().flat = value;
		LookChanged();
	};
	addTitle(top, Tr("Фигуры", "Pieces"));
	const auto row5 = std::vector<Chip>{
		{
			.text = Tr("С контуром", "Outlined"),
			.selected = !look.flat,
			.click = [=] { flat(false); },
		},
		{
			.text = Tr("Без контура", "Flat"),
			.selected = look.flat,
			.click = [=] { flat(true); },
		},
	};
	addRow(top, row5);
}

void LookWidget::addField(int &top) {
	const auto &look = Now();
	const auto fields = {
		Tr("Тема", "Theme"),
		Tr("Классика", "Classic"),
		Tr("Контраст", "Contrast"),
	};
	auto chips = std::vector<Chip>();
	auto index = 0;
	for (const auto &name : fields) {
		chips.push_back({
			.text = name,
			.selected = (look.mines == index),
			.click = [=] {
				Now().mines = index;
				LookChanged();
			},
			.swatch = MinesPreset(index).tile,
		});
		++index;
	}
	addTitle(top, Tr("Сапёр: клетки и цифры", "Minesweeper cells"));
	addRow(top, chips);

	const auto corners = {
		Tr("Нет", "None"),
		Tr("Малое", "Small"),
		Tr("Среднее", "Medium"),
		Tr("Большое", "Large"),
	};
	chips.clear();
	index = 0;
	for (const auto &name : corners) {
		chips.push_back({
			.text = name,
			.selected = (look.radius == index),
			.click = [=] {
				Now().radius = index;
				LookChanged();
			},
		});
		++index;
	}
	addTitle(top, Tr("Скругление", "Rounding"));
	addRow(top, chips);
}

void LookWidget::addChess(int &top) {
	const auto &look = Now();
	const auto side = [](bool left) {
		return [=] {
			Now().columnLeft = left;
			LookChanged();
		};
	};
	const auto premove = [](bool enabled) {
		return [=] {
			Now().premove = enabled;
			LookChanged();
		};
	};
	addTitle(top, Tr("Колонка ходов в шахматах", "Chess moves column"));
	const auto sides = std::vector<Chip>{
		{
			.text = Tr("Справа", "Right"),
			.selected = !look.columnLeft,
			.click = side(false),
		},
		{
			.text = Tr("Слева", "Left"),
			.selected = look.columnLeft,
			.click = side(true),
		},
	};
	addRow(top, sides);
	addTitle(top, Tr("Ход наперёд (предход)", "Premove"));
	const auto premoves = std::vector<Chip>{
		{
			.text = Tr("Включён", "On"),
			.selected = look.premove,
			.click = premove(true),
		},
		{
			.text = Tr("Выключен", "Off"),
			.selected = !look.premove,
			.click = premove(false),
		},
	};
	addRow(top, premoves);
	const auto analysis = [](bool enabled) {
		return [=] {
			Now().analysis = enabled;
			LookChanged();
		};
	};
	addTitle(
		top,
		Tr(
			"Оценки ходов и подсказки (после партии)",
			"Move grades and hints (after a game)"));
	const auto reviews = std::vector<Chip>{
		{
			.text = Tr("Включены", "On"),
			.selected = look.analysis,
			.click = analysis(true),
		},
		{
			.text = Tr("Выключены", "Off"),
			.selected = !look.analysis,
			.click = analysis(false),
		},
	};
	addRow(top, reviews);
}

void LookWidget::addLeaders(int &top) {
	const auto shown = PrefsRef().leaderboard;
	const auto session = &controller()->session();
	const auto set = [=](bool visible) {
		return [=] {
			SetLeaderVisible(session, visible);
			Game().changes.fire({});
		};
	};
	addTitle(top, Tr("Таблица лидеров", "Leaderboard"));
	const auto chips = std::vector<Chip>{
		{
			.text = Tr("Показывать меня", "Show me"),
			.selected = shown,
			.click = set(true),
		},
		{
			.text = Tr("Скрывать меня", "Hide me"),
			.selected = !shown,
			.click = set(false),
		},
	};
	addRow(top, chips);
}

void LookWidget::relayout() {
	_labels.clear();
	_swatches.clear();
	const auto area = column();
	_scroll = std::clamp(_scroll, 0, std::max(_full - height(), 0));
	auto top = Scaled(12) - _scroll;
	_preview = QRect(area.x(), top, area.width(), Scaled(44));
	top += _preview.height() + Scaled(14);
	addBackdrop(top);
	addAccent(top);
	addBoard(top);
	addField(top);
	addChess(top);
	addLeaders(top);
	buttons().add({
		.rect = QRect(area.x(), top, area.width(), Scaled(36)),
		.text = Tr("Сбросить оформление", "Reset the appearance"),
		.click = [] {
			Now() = Look();
			LookChanged();
		},
		.danger = true,
	});
	top += Scaled(36) + Scaled(12);
	_full = top + _scroll;
}

void LookWidget::paintContent(QPainter &p, const Palette &palette) {
	auto hq = PainterHighQualityEnabler(p);
	if (_solid) {
		p.fillRect(rect(), palette.bg);
	}
	const auto side = _preview.height();
	const auto pieces = {
		std::pair(Chess::Piece::King, Chess::Color::White),
		std::pair(Chess::Piece::Queen, Chess::Color::Black),
		std::pair(Chess::Piece::Knight, Chess::Color::Black),
		std::pair(Chess::Piece::Pawn, Chess::Color::White),
	};
	auto left = _preview.x();
	auto dark = false;
	for (const auto &[piece, color] : pieces) {
		const auto square = QRect(left, _preview.y(), side, side);
		p.fillRect(
			square,
			dark ? palette.darkSquare : palette.lightSquare);
		PaintPiece(p, square, piece, color, palette);
		dark = !dark;
		left += side;
	}
	left += Scaled(12);
	const auto radius = Rounding(palette, side);
	for (const auto kind : { '#', 'F', '1', '3' }) {
		const auto cell = QRect(left, _preview.y(), side, side);
		const auto inner = cell.marginsRemoved({ 1, 1, 1, 1 });
		const auto closed = (kind == '#') || (kind == 'F');
		p.setPen(Qt::NoPen);
		p.setBrush(closed ? palette.tile : palette.open);
		p.drawRoundedRect(inner, radius, radius);
		if (kind == 'F') {
			PaintFlag(p, inner, palette);
		} else if (!closed) {
			p.setPen(palette.numbers[kind - '1']);
			p.setFont(Font(side * 6 / 10, true));
			const auto digit = QString(QChar(kind));
			p.drawText(inner, Qt::AlignCenter, digit);
		}
		left += side;
	}
}

void LookWidget::paintOver(QPainter &p, const Palette &palette) {
	p.setFont(Font(Scaled(13)));
	p.setPen(palette.subFg);
	for (const auto &label : _labels) {
		const auto wide = label.rect.width();
		p.drawText(
			label.rect,
			Qt::AlignLeft | Qt::AlignVCenter,
			st::normalFont->elided(label.text, wide));
	}
	auto hq = PainterHighQualityEnabler(p);
	auto border = palette.fg;
	border.setAlpha(90);
	p.setPen(QPen(border, 1.));
	for (const auto &swatch : _swatches) {
		p.setBrush(swatch.color);
		p.drawEllipse(swatch.rect);
	}
}

void LookWidget::wheelEvent(QWheelEvent *e) {
	e->accept();
	const auto delta = e->angleDelta().y() * Scaled(40) / 120;
	const auto now = std::clamp(
		_scroll - delta,
		0,
		std::max(_full - height(), 0));
	if (now != _scroll) {
		_scroll = now;
		refresh();
	}
}

} // namespace WhiteFeatures::MiniGames
