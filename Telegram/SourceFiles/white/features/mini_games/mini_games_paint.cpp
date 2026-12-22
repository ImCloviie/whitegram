// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/mini_games_paint.h"

#include "styles/palette.h"
#include "ui/effects/animation_value.h"
#include "ui/painter.h"
#include "white/features/mini_games/chess_pieces.h"
#include "white/features/mini_games/mini_games_state.h"

#include "styles/style_basic.h"

#include <QtGui/QPainterPath>

namespace WhiteFeatures::MiniGames {
namespace {

// Pieces up to this size stand in a list, not on a board.
constexpr auto kIconSize = 20;

[[nodiscard]] float64 Luminance(const QColor &color) {
	return 0.299 * color.redF()
		+ 0.587 * color.greenF()
		+ 0.114 * color.blueF();
}

} // namespace

Palette Colors() {
	auto result = Palette();
	result.bg = st::windowBg->c;
	result.bgOver = st::windowBgOver->c;
	// The glass effect makes these two translucent: games need solid.
	result.bg.setAlpha(255);
	result.bgOver.setAlpha(255);
	result.fg = st::windowFg->c;
	result.subFg = st::windowSubTextFg->c;
	result.accent = st::activeButtonBg->c;
	result.accentFg = st::activeButtonFg->c;
	result.danger = st::attentionButtonFg->c;
	result.good = st::boxTextFgGood->c;
	const auto &look = PrefsRef().look;
	if (look.backdrop == Backdrop::Custom && look.bg.isValid()) {
		// Text follows the brightness of the own background.
		result.bg = look.bg;
		result.fg = ReadableOn(result.bg);
		result.subFg = anim::color(result.bg, result.fg, 0.62);
		result.bgOver = anim::color(result.bg, result.fg, 0.09);
		result.danger = Legible(result.danger, result.bg);
		result.good = Legible(result.good, result.bg);
	}
	if (look.accent.isValid()) {
		result.accent = look.accent;
		result.accentFg = ReadableOn(result.accent);
	}
	result.radius = look.radius;
	result.flatPieces = look.flat;
	const auto dark = Luminance(result.bg) < Luminance(result.fg);
	result.pieceLight = dark ? result.fg : result.bg;
	result.pieceDark = dark ? result.bg : result.fg;
	const auto middle = anim::color(result.bg, result.fg, 0.5);
	result.lightSquare = anim::color(
		anim::color(result.pieceLight, middle, 0.45),
		result.accent,
		0.12);
	result.darkSquare = anim::color(
		anim::color(result.pieceDark, middle, 0.65),
		result.accent,
		0.30);
	const auto ready = BoardPreset(look.board);
	const auto own = (look.board < 0)
		&& look.light.isValid()
		&& look.dark.isValid();
	if (own || ready.light.isValid()) {
		result.lightSquare = own ? look.light : ready.light;
		result.darkSquare = own ? look.dark : ready.dark;
		result.pieceLight = QColor(0xF7, 0xF7, 0xF7);
		result.pieceDark = QColor(0x26, 0x26, 0x26);
	}
	result.tile = anim::color(result.bgOver, result.fg, 0.10);
	result.open = anim::color(result.bg, result.fg, 0.03);
	result.ink = result.fg;
	result.numbers[0] = st::historyPeer4NameFg->c;
	result.numbers[1] = st::historyPeer2NameFg->c;
	result.numbers[2] = st::historyPeer1NameFg->c;
	result.numbers[3] = st::historyPeer5NameFg->c;
	result.numbers[4] = st::historyPeer8NameFg->c;
	result.numbers[5] = st::historyPeer7NameFg->c;
	result.numbers[6] = st::historyPeer6NameFg->c;
	result.numbers[7] = st::historyPeer3NameFg->c;
	const auto field = MinesPreset(look.mines);
	if (field.tile.isValid()) {
		result.tile = field.tile;
		result.open = field.open;
		result.ink = field.ink;
		for (auto i = 0; i != 8; ++i) {
			result.numbers[i] = field.numbers[i];
		}
	} else {
		for (auto &number : result.numbers) {
			number = Legible(number, result.open);
		}
	}
	return result;
}

QFont Font(int pixelSize, bool semibold) {
	auto result = semibold ? st::semiboldFont->f : st::normalFont->f;
	result.setPixelSize(std::max(pixelSize, 1));
	return result;
}

int Rounding(const Palette &palette, int side) {
	return side * std::clamp(palette.radius, 0, kRadiusMax) / 14;
}

int Scaled(int value) {
	return style::ConvertScale(value);
}

void PaintPiece(
		QPainter &p,
		QRectF rect,
		Chess::Piece piece,
		Chess::Color color,
		const Palette &palette) {
	const auto outline = palette.flatPieces
		? Chess::Outline::None
		: (rect.width() <= Scaled(kIconSize))
		? Chess::Outline::Icon
		: Chess::Outline::Board;
	Chess::PaintFigure(p, rect, piece, color, outline);
}

void PaintFlag(QPainter &p, QRectF rect, const Palette &palette) {
	auto hq = PainterHighQualityEnabler(p);
	p.save();
	p.translate(rect.topLeft());
	p.scale(rect.width(), rect.height());
	p.setPen(Qt::NoPen);
	p.setBrush(palette.ink);
	p.drawRect(QRectF(0.44, 0.22, 0.06, 0.56));
	p.drawRoundedRect(QRectF(0.30, 0.74, 0.34, 0.07), 0.03, 0.03);
	p.setBrush(palette.danger);
	auto flag = QPolygonF();
	flag.push_back({ 0.50, 0.22 });
	flag.push_back({ 0.76, 0.35 });
	flag.push_back({ 0.50, 0.48 });
	p.drawPolygon(flag);
	p.restore();
}

void PaintMine(QPainter &p, QRectF rect, const Palette &palette) {
	auto hq = PainterHighQualityEnabler(p);
	p.save();
	p.translate(rect.center());
	p.scale(rect.width(), rect.height());
	auto pen = QPen(palette.ink, 0.07);
	pen.setCapStyle(Qt::RoundCap);
	p.setPen(pen);
	for (auto i = 0; i != 4; ++i) {
		p.drawLine(QPointF(-0.32, 0.), QPointF(0.32, 0.));
		p.rotate(45.);
	}
	p.setPen(Qt::NoPen);
	p.setBrush(palette.ink);
	p.drawEllipse(QPointF(0., 0.), 0.22, 0.22);
	p.setBrush(palette.open);
	p.drawEllipse(QPointF(-0.07, -0.07), 0.05, 0.05);
	p.restore();
}

void PaintGlyph(QPainter &p, QRectF rect, Glyph glyph, QColor color) {
	if (glyph == Glyph::None) {
		return;
	}
	auto hq = PainterHighQualityEnabler(p);
	p.save();
	p.translate(rect.topLeft());
	p.scale(rect.width(), rect.height());
	auto pen = QPen(color, 0.09);
	pen.setCapStyle(Qt::RoundCap);
	pen.setJoinStyle(Qt::RoundJoin);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);
	const auto frame = QRectF(0.22, 0.26, 0.56, 0.48);
	switch (glyph) {
	case Glyph::Back:
		p.drawLine(QPointF(0.58, 0.26), QPointF(0.36, 0.50));
		p.drawLine(QPointF(0.36, 0.50), QPointF(0.58, 0.74));
		break;
	case Glyph::Close:
		p.drawLine(QPointF(0.30, 0.30), QPointF(0.70, 0.70));
		p.drawLine(QPointF(0.70, 0.30), QPointF(0.30, 0.70));
		break;
	case Glyph::Full:
		p.drawRoundedRect(frame, 0.06, 0.06);
		break;
	case Glyph::Side:
		p.drawRoundedRect(frame, 0.06, 0.06);
		p.fillRect(QRectF(0.56, 0.26, 0.22, 0.48), color);
		break;
	case Glyph::Float:
		p.drawRoundedRect(frame, 0.06, 0.06);
		p.fillRect(QRectF(0.50, 0.50, 0.22, 0.18), color);
		break;
	case Glyph::Gear:
		p.drawEllipse(QPointF(0.5, 0.5), 0.13, 0.13);
		p.translate(0.5, 0.5);
		for (auto i = 0; i != 6; ++i) {
			p.drawLine(QPointF(0., 0.22), QPointF(0., 0.30));
			p.rotate(60.);
		}
		break;
	case Glyph::None:
		break;
	}
	p.restore();
}

void Buttons::clear() {
	_list.clear();
}

void Buttons::add(Button button) {
	_list.push_back(std::move(button));
}

const Button *Buttons::find(QPoint point) const {
	for (const auto &button : _list) {
		if (!button.disabled && button.rect.contains(point)) {
			return &button;
		}
	}
	return nullptr;
}

bool Buttons::has(QPoint point) const {
	return find(point) != nullptr;
}

bool Buttons::click(QPoint point) const {
	const auto button = find(point);
	if (!button || !button->click) {
		return false;
	}
	// The handler may rebuild the list, so it runs from a copy.
	const auto handler = button->click;
	handler();
	return true;
}

void Buttons::paint(
		QPainter &p,
		QPoint cursor,
		const Palette &palette) const {
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = Rounding(palette, Scaled(42));
	const auto &font = st::semiboldFont;
	for (const auto &button : _list) {
		const auto over = !button.disabled
			&& button.rect.contains(cursor);
		const auto icon = (button.glyph != Glyph::None);
		auto fill = button.primary
			? palette.accent
			: button.selected
			? anim::color(palette.bgOver, palette.accent, 0.28)
			: icon
			? QColor(0, 0, 0, 0)
			: palette.bgOver;
		if (over) {
			fill = icon && !button.selected
				? palette.bgOver
				: anim::color(fill, palette.fg, 0.10);
		}
		auto text = button.primary
			? palette.accentFg
			: button.danger
			? palette.danger
			: palette.fg;
		if (button.disabled) {
			text = palette.subFg;
			fill = palette.bgOver;
		}
		p.setPen(Qt::NoPen);
		p.setBrush(fill);
		p.drawRoundedRect(button.rect, radius, radius);
		if (icon) {
			const auto side = std::min(
				button.rect.width(),
				button.rect.height());
			const auto &rect = button.rect;
			const auto box = QRectF(
				rect.x() + (rect.width() - side) / 2.,
				rect.y() + (rect.height() - side) / 2.,
				side,
				side);
			PaintGlyph(p, box, button.glyph, text);
			continue;
		}
		p.setPen(text);
		p.setFont(font);
		const auto available = button.rect.width() - 2 * Scaled(8);
		p.drawText(
			button.rect,
			Qt::AlignCenter,
			font->elided(button.text, std::max(available, 1)));
	}
}

} // namespace WhiteFeatures::MiniGames
