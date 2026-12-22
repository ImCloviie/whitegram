/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/ui/components/karaoke_controls.h"

#include "base/algorithm.h"
#include "ui/painter.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/vertical_layout.h"

#include "styles/style_basic.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QRegularExpression>

#include <map>

namespace WhiteUi {
namespace {

using ::Whitegram::Music::KaraokeStyle;

constexpr auto kAnimation = crl::time(160);
constexpr auto kSide = 16;
constexpr auto kRowHeight = 36;
constexpr auto kCardRadius = 22;

[[nodiscard]] int S(int value) {
	return style::ConvertScale(value);
}

[[nodiscard]] QString Utf(const char *text) {
	return QString::fromUtf8(text);
}

// Style structures keep references to colours, so these live as long as the app.
[[nodiscard]] const style::color &Fixed(QColor color) {
	static auto Colors = std::map<QRgb, style::owned_color>();
	return Colors.try_emplace(color.rgba(), color).first->second.color();
}

[[nodiscard]] QColor WithOpacity(QColor color, double opacity) {
	color.setAlphaF(color.alphaF() * opacity);
	return color;
}

[[nodiscard]] style::margins RowPadding(int top, int bottom) {
	return style::margins(S(kSide), S(top), S(kSide), S(bottom));
}

[[nodiscard]] const style::FlatLabel &HintStyle() {
	static const auto result = [] {
		auto st = st::defaultSubTextLabel;
		// A label without a minimal width never wraps its text.
		st.minWidth = S(100);
		st.style.font = KaraokeSmallFont();
		st.style.lineHeight = S(17);
		st.textFg = Fixed(KaraokeSubFg());
		return st;
	}();
	return result;
}

[[nodiscard]] const style::MediaSlider &SliderStyle() {
	static const auto result = [] {
		auto st = st::settingsScale;
		st.width = S(4);
		st.seekSize = QSize(S(14), S(14));
		st.activeFg = st.activeFgOver = Fixed(KaraokeFg());
		st.inactiveFg = st.inactiveFgOver = Fixed(QColor(255, 255, 255, 46));
		return st;
	}();
	return result;
}

void PaintSwitch(QPainter &p, const QRectF &rect, double on) {
	const auto radius = rect.height() / 2.;
	p.setPen(Qt::NoPen);
	p.setBrush(anim::color(
		WithOpacity(KaraokeSubFg(), 0.45),
		KaraokeAccent(),
		on));
	p.drawRoundedRect(rect, radius, radius);
	const auto skip = double(S(2));
	const auto side = rect.height() - 2. * skip;
	p.setBrush(anim::color(QColor(255, 255, 255), KaraokeOnAccent(), on));
	p.drawEllipse(QRectF(
		rect.x() + skip + (rect.width() - rect.height()) * on,
		rect.y() + skip,
		side,
		side));
}

} // namespace

QColor KaraokeFg() {
	return QColor(255, 255, 255, 240);
}

QColor KaraokeSubFg() {
	return QColor(255, 255, 255, 150);
}

QColor KaraokeFieldBg() {
	return QColor(255, 255, 255, 22);
}

QColor KaraokeFieldBgOver() {
	return QColor(255, 255, 255, 40);
}

QColor KaraokeAccent(double opacity) {
	return WithOpacity(QColor(236, 236, 240), opacity);
}

QColor KaraokeAccentOver() {
	return QColor(255, 255, 255);
}

QColor KaraokeOnAccent() {
	return QColor(18, 18, 21);
}

void PaintKaraokeCard(QPainter &p, const QRectF &rect, bool dense) {
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = std::min(double(S(kCardRadius)), rect.height() / 2.);
	const auto box = rect.adjusted(0.5, 0.5, -0.5, -0.5);
	if (dense) {
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(22, 22, 25, 214));
		p.drawRoundedRect(box, radius, radius);
	}
	auto veil = QLinearGradient(box.topLeft(), box.bottomLeft());
	veil.setColorAt(0., QColor(255, 255, 255, 34));
	veil.setColorAt(1., QColor(255, 255, 255, 16));
	auto rim = QLinearGradient(box.topLeft(), box.bottomLeft());
	rim.setColorAt(0., QColor(255, 255, 255, 84));
	rim.setColorAt(0.4, QColor(255, 255, 255, 26));
	rim.setColorAt(1., QColor(255, 255, 255, 40));
	p.setPen(QPen(rim, 1.));
	p.setBrush(veil);
	p.drawRoundedRect(box, radius, radius);
}

void PaintKaraokeIcon(
		QPainter &p,
		const QRectF &rect,
		const style::icon &icon) {
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(KaraokeFieldBgOver());
	p.drawRoundedRect(rect, rect.width() * 0.28, rect.width() * 0.28);
	p.save();
	p.translate(rect.center());
	const auto scale = rect.width() * 0.72 / icon.width();
	p.scale(scale, scale);
	icon.paint(
		p,
		QPoint(-icon.width() / 2, -icon.height() / 2),
		icon.width(),
		QColor(255, 255, 255));
	p.restore();
}

const style::font &KaraokeSmallFont() {
	static const auto result = style::font(S(12), 0, st::normalFont->family());
	return result;
}

const style::InputField &KaraokeFieldStyle() {
	static const auto result = [] {
		auto st = st::defaultMultiSelectSearchField;
		st.textMargins = style::margins(S(10), S(8), S(10), 0);
		st.placeholderMargins = style::margins(S(0), 0, S(0), 0);
		st.heightMin = S(34);
		st.textBg = st.textBgActive = st::transparent;
		st.textFg = Fixed(KaraokeFg());
		st.placeholderFg = st.placeholderFgActive = Fixed(QColor(255, 255, 255, 96));
		return st;
	}();
	return result;
}

const style::ScrollArea &KaraokeScrollStyle() {
	static const auto result = [] {
		auto st = st::boxScroll;
		st.bg = st.bgOver = st::transparent;
		st.barBg = Fixed(QColor(255, 255, 255, 60));
		st.barBgOver = Fixed(QColor(255, 255, 255, 110));
		return st;
	}();
	return result;
}

PaintedButton::PaintedButton(QWidget *parent, const QString &name, Paint paint)
: AbstractButton(parent)
, _paint(std::move(paint)) {
	setAccessibleName(name);
	show();
}

void PaintedButton::setOn(bool on, anim::type animated) {
	if (_on == on) {
		return;
	}
	_on = on;
	if (animated == anim::type::instant) {
		_onAnimation.stop();
		update();
		return;
	}
	_onAnimation.start(
		[=] { update(); },
		on ? 0. : 1.,
		on ? 1. : 0.,
		kAnimation,
		anim::easeOutCubic);
}

void PaintedButton::onStateChanged(State was, StateChangeSource source) {
	const auto dim = isDisabled();
	if (_dim != dim) {
		_dim = dim;
		setPointerCursor(!dim);
		_dimAnimation.start(
			[=] { update(); },
			dim ? 0. : 1.,
			dim ? 1. : 0.,
			kAnimation,
			anim::easeOutCubic);
	}
	const auto over = !dim && (isOver() || isDown());
	if (_over != over) {
		_over = over;
		_overAnimation.start(
			[=] { update(); },
			over ? 0. : 1.,
			over ? 1. : 0.,
			kAnimation,
			anim::easeOutCubic);
	}
	update();
}

void PaintedButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	p.setOpacity(1. - 0.65 * _dimAnimation.value(_dim ? 1. : 0.));
	_paint(p, {
		.rect = QRectF(rect()),
		.over = _overAnimation.value(_over ? 1. : 0.),
		.on = _onAnimation.value(_on ? 1. : 0.),
	});
}

KaraokeForm::KaraokeForm(
	not_null<Ui::VerticalLayout*> container,
	not_null<KaraokeEdits*> edits,
	not_null<Menu*> menu)
: _container(container)
, _edits(edits)
, _menu(menu) {
}

void KaraokeForm::title(const QString &text) {
	const auto row = _container->add(
		object_ptr<Ui::RpWidget>(_container),
		RowPadding(16, 4));
	row->resize(row->width(), S(20));
	row->paintOn([=](QPainter &p) {
		p.setPen(KaraokeSubFg());
		p.setFont(st::semiboldFont);
		p.drawText(row->rect(), Qt::AlignLeft | Qt::AlignVCenter, text);
	});
}

void KaraokeForm::hint(const QString &text) {
	_container->add(
		object_ptr<Ui::FlatLabel>(
			_container,
			text,
			HintStyle()),
		RowPadding(6, 8));
}

void KaraokeForm::toggle(
		const QString &text,
		Fn<bool(const Style&)> get,
		Fn<void(Style&, bool)> set) {
	const auto edits = _edits;
	const auto button = _container->add(object_ptr<PaintedButton>(
		_container,
		text,
		[=](QPainter &p, const PaintedButton::Look &look) {
			const auto side = double(S(kSide));
			if (look.over > 0.) {
				const auto skip = double(S(6));
				p.setPen(Qt::NoPen);
				p.setBrush(WithOpacity(KaraokeFieldBg(), look.over));
				p.drawRoundedRect(
					look.rect.adjusted(skip, 0., -skip, 0.),
					S(10),
					S(10));
			}
			const auto area = QSizeF(S(36), S(20));
			const auto box = QRectF(
				look.rect.right() - side - area.width(),
				look.rect.center().y() - area.height() / 2.,
				area.width(),
				area.height());
			p.setPen(KaraokeFg());
			p.setFont(st::normalFont);
			const auto width = int(box.left() - 2. * side);
			p.drawText(
				QRectF(side, 0., width, look.rect.height()),
				Qt::AlignLeft | Qt::AlignVCenter,
				st::normalFont->elided(text, width));
			PaintSwitch(p, box, look.on);
		}));
	button->resize(button->width(), S(kRowHeight));
	button->setOn(get(::Whitegram::Music::Style()), anim::type::instant);
	KaraokeLive<bool>(get) | rpl::on_next([=](bool value) {
		button->setOn(value);
	}, button->lifetime());
	button->setClickedCallback([=] {
		const auto value = !get(::Whitegram::Music::Style());
		edits->commit([=](Style &look) { set(look, value); });
	});
}

void KaraokeForm::slider(
		const QString &text,
		int from,
		int step,
		int steps,
		const QString &suffix,
		Fn<int(const Style&)> get,
		Fn<void(Style&, int)> set) {
	const auto edits = _edits;
	const auto row = _container->add(
		object_ptr<Ui::RpWidget>(_container),
		RowPadding(4, 6));
	const auto shown = row->lifetime().make_state<int>(
		get(::Whitegram::Music::Style()));
	const auto label = text.isEmpty() ? 0 : S(22);
	const auto wide = text.isEmpty()
		? (st::normalFont->width(u"200%"_q) + S(10))
		: 0;
	const auto slider = Ui::CreateChild<Ui::MediaSliderWheelless>(
		row,
		SliderStyle());
	slider->setAccessibleName(text);
	row->paintOn([=](QPainter &p) {
		const auto value = QString::number(*shown) + suffix;
		p.setFont(st::normalFont);
		const auto area = QRect(0, 0, row->width(), label ? label : row->height());
		p.setPen(KaraokeFg());
		p.drawText(area, Qt::AlignLeft | Qt::AlignVCenter, text);
		p.setPen(KaraokeSubFg());
		p.drawText(area, Qt::AlignRight | Qt::AlignVCenter, value);
	});
	row->widthValue() | rpl::on_next([=](int width) {
		slider->setGeometry(0, label, width - wide, S(20));
	}, row->lifetime());
	row->resize(row->width(), label + S(20));
	const auto show = [=](int value) {
		*shown = value;
		row->update();
	};
	slider->setPseudoDiscrete(
		steps,
		[=](int index) { return from + index * step; },
		*shown,
		[=](int value) {
			show(value);
			edits->preview([=](Style &look) { set(look, value); });
		},
		[=](int value) {
			edits->commit([=](Style &look) { set(look, value); });
		});
	KaraokeLive<int>(get) | rpl::on_next([=](int value) {
		show(value);
		if (!slider->isChanging()) {
			const auto till = double(step * (steps - 1));
			slider->setValue(std::clamp((value - from) / till, 0., 1.));
		}
	}, slider->lifetime());
}

void KaraokeForm::chips(
		std::vector<QString> options,
		int columns,
		Fn<int(const Style&)> get,
		Fn<void(Style&, int)> set) {
	const auto edits = _edits;
	const auto row = _container->add(
		object_ptr<KaraokeRow>(_container),
		RowPadding(4, 8));
	auto buttons = std::vector<PaintedButton*>();
	for (auto i = 0; i != int(options.size()); ++i) {
		const auto text = options[i];
		const auto button = Ui::CreateChild<PaintedButton>(row, text, [=](
				QPainter &p,
				const PaintedButton::Look &look) {
			p.setPen(Qt::NoPen);
			p.setBrush(anim::color(
				anim::color(
					KaraokeFieldBg(),
					KaraokeFieldBgOver(),
					look.over),
				KaraokeAccent(),
				look.on));
			p.drawRoundedRect(look.rect, S(9), S(9));
			p.setPen(anim::color(KaraokeFg(), KaraokeOnAccent(), look.on));
			p.setFont(st::normalFont);
			p.drawText(
				look.rect,
				Qt::AlignCenter,
				st::normalFont->elided(text, int(look.rect.width()) - S(8)));
		});
		button->setClickedCallback([=] {
			edits->commit([=](Style &look) { set(look, i); });
		});
		buttons.push_back(button);
	}
	row->setLayout([=](int width) {
		const auto skip = S(6);
		const auto height = S(32);
		const auto each = (width - skip * (columns - 1)) / columns;
		for (auto i = 0; i != int(buttons.size()); ++i) {
			buttons[i]->setGeometry(
				(i % columns) * (each + skip),
				(i / columns) * (height + skip),
				each,
				height);
		}
		const auto rows = (int(buttons.size()) + columns - 1) / columns;
		return rows * (height + skip) - skip;
	});
	KaraokeLive<int>(get) | rpl::on_next([=](int value) {
		for (auto i = 0; i != int(buttons.size()); ++i) {
			buttons[i]->setOn(i == value);
		}
	}, row->lifetime());
}

void KaraokeForm::choice(
		const QString &text,
		rpl::producer<QString> value,
		Fn<void(not_null<Ui::PopupMenu*>)> fill) {
	const auto shown = std::make_shared<QString>();
	const auto button = _container->add(
		object_ptr<PaintedButton>(_container, text, [=](
				QPainter &p,
				const PaintedButton::Look &look) {
			p.setPen(Qt::NoPen);
			p.setBrush(anim::color(
				KaraokeFieldBg(),
				KaraokeFieldBgOver(),
				look.over));
			p.drawRoundedRect(look.rect, S(9), S(9));
			const auto side = S(12);
			const auto arrow = QPointF(
				look.rect.right() - side - S(4),
				look.rect.center().y());
			const auto size = double(S(4));
			p.setPen(QPen(
				KaraokeSubFg(),
				S(3) / 2.,
				Qt::SolidLine,
				Qt::RoundCap,
				Qt::RoundJoin));
			p.drawPolyline(QPolygonF({
				arrow + QPointF(-size, -size / 2.),
				arrow + QPointF(0., size / 2.),
				arrow + QPointF(size, -size / 2.),
			}));
			p.setFont(st::normalFont);
			p.setPen(KaraokeFg());
			const auto area = look.rect.adjusted(side, 0., -side - S(16), 0.);
			p.drawText(area, Qt::AlignLeft | Qt::AlignVCenter, text);
			const auto left = int(area.width())
				- st::normalFont->width(text)
				- side;
			p.setPen(KaraokeSubFg());
			p.drawText(
				area,
				Qt::AlignRight | Qt::AlignVCenter,
				st::normalFont->elided(*shown, left));
		}),
		RowPadding(4, 6));
	button->resize(button->width(), S(34));
	std::move(value) | rpl::on_next([=](const QString &text) {
		*shown = text;
		button->update();
	}, button->lifetime());
	const auto menu = _menu;
	button->setClickedCallback([=] {
		*menu = base::make_unique_q<Ui::PopupMenu>(
			button,
			st::popupMenuWithIcons);
		fill(menu->get());
		(*menu)->popup(QCursor::pos());
	});
}

void KaraokeForm::colors(
		std::vector<QColor> colors,
		Fn<QColor(const Style&)> get,
		Fn<void(Style&, QColor)> set) {
	const auto edits = _edits;
	const auto row = _container->add(
		object_ptr<KaraokeRow>(_container),
		RowPadding(4, 8));
	auto buttons = std::vector<PaintedButton*>();
	for (const auto &color : colors) {
		const auto name = color.isValid() ? color.name() : Utf("Как задумано");
		const auto button = Ui::CreateChild<PaintedButton>(row, name, [=](
				QPainter &p,
				const PaintedButton::Look &look) {
			const auto line = double(S(2));
			if (look.on > 0.) {
				p.setPen(QPen(KaraokeAccent(look.on), line));
				p.setBrush(Qt::NoBrush);
				p.drawEllipse(look.rect.adjusted(
					line / 2.,
					line / 2.,
					-line / 2.,
					-line / 2.));
			}
			const auto skip = line + (line * 1.2) * look.on - look.over * line / 2.;
			const auto inner = look.rect.adjusted(skip, skip, -skip, -skip);
			p.setPen(QPen(WithOpacity(KaraokeFg(), 0.16), 1.));
			p.setBrush(color.isValid() ? color : QColor(255, 255, 255));
			p.drawEllipse(inner);
			if (!color.isValid()) {
				const auto half = inner.width() * 0.35;
				p.setPen(QPen(QColor(235, 70, 80), line * 0.8));
				p.drawLine(
					inner.center() + QPointF(-half, half),
					inner.center() + QPointF(half, -half));
			}
		});
		button->setToolTip(name);
		button->setClickedCallback([=] {
			edits->commit([=](Style &look) { set(look, color); });
		});
		buttons.push_back(button);
	}
	const auto field = Ui::CreateChild<Ui::InputField>(
		row,
		KaraokeFieldStyle(),
		rpl::single(u"#RRGGBB"_q));
	field->setMaxLength(7);
	field->setAccessibleName(Utf("Свой цвет"));
	row->paintOn([=](QPainter &p) {
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(KaraokeFieldBg());
		p.drawRoundedRect(field->geometry(), S(9), S(9));
		p.setPen(KaraokeSubFg());
		p.setFont(st::normalFont);
		p.drawText(
			QRect(0, field->y(), field->x(), field->height()),
			Qt::AlignLeft | Qt::AlignVCenter,
			Utf("Свой цвет"));
	});
	row->setLayout([=](int width) {
		const auto size = S(28);
		// Two even rows look better than a full one with a short tail.
		const auto columns = (int(buttons.size()) + 1) / 2;
		const auto step = (width - size) / double(std::max(columns - 1, 1));
		for (auto i = 0; i != int(buttons.size()); ++i) {
			buttons[i]->setGeometry(
				int(base::SafeRound((i % columns) * step)),
				(i / columns) * (size + S(8)),
				size,
				size);
		}
		const auto rows = (int(buttons.size()) + columns - 1) / columns;
		const auto top = rows * (size + S(8)) + S(4);
		field->resize(S(104), S(34));
		field->move(width - field->width(), top);
		return top + field->height();
	});

	KaraokeLive<QColor>(get) | rpl::on_next([=](QColor color) {
		for (auto i = 0; i != int(buttons.size()); ++i) {
			buttons[i]->setOn(colors[i] == color);
		}
		if (!field->hasFocus()) {
			field->setText(color.isValid() ? color.name().toUpper() : QString());
		}
	}, field->lifetime());
	field->changes() | rpl::on_next([=] {
		static const auto kHex = QRegularExpression(
			u"^#?([0-9a-fA-F]{6})$"_q);
		const auto match = kHex.match(field->getLastText().trimmed());
		if (!match.hasMatch() || !field->hasFocus()) {
			return;
		}
		const auto color = QColor(u"#"_q + match.captured(1));
		if (get(::Whitegram::Music::Style()) != color) {
			edits->commit([=](Style &look) { set(look, color); });
		}
	}, field->lifetime());
	const auto leave = [=] { row->setFocus(); };
	field->submits() | rpl::on_next(leave, field->lifetime());
	field->cancelled() | rpl::on_next(leave, field->lifetime());
}

void KaraokeForm::button(
		const QString &text,
		Fn<void()> callback,
		rpl::producer<bool> enabled) {
	addButton(text, std::move(callback), std::move(enabled), false);
}

void KaraokeForm::edit(
		const QString &text,
		Fn<void(Style&)> change,
		bool attention) {
	const auto edits = _edits;
	addButton(text, [=] {
		edits->commit(change);
	}, KaraokeLive<bool>([=](const Style &look) {
		auto changed = look;
		change(changed);
		return !(changed == look);
	}), attention);
}

void KaraokeForm::addButton(
		const QString &text,
		Fn<void()> callback,
		rpl::producer<bool> enabled,
		bool attention) {
	const auto button = _container->add(
		object_ptr<PaintedButton>(_container, text, [=](
				QPainter &p,
				const PaintedButton::Look &look) {
			const auto fg = attention ? QColor(255, 122, 122) : KaraokeFg();
			p.setPen(Qt::NoPen);
			p.setBrush(WithOpacity(fg, 0.1 + 0.08 * look.over));
			p.drawRoundedRect(look.rect, S(9), S(9));
			p.setPen(fg);
			p.setFont(st::semiboldFont);
			p.drawText(look.rect, Qt::AlignCenter, text);
		}),
		RowPadding(4, 4));
	button->resize(button->width(), S(34));
	button->setClickedCallback(std::move(callback));
	std::move(enabled) | rpl::on_next([=](bool value) {
		button->setDisabled(!value);
	}, button->lifetime());
}

} // namespace WhiteUi
