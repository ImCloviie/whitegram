/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/unique_qptr.h"
#include "ui/abstract_button.h"
#include "ui/effects/animations.h"
#include "white/ui/components/karaoke_stage.h"

namespace style {
struct InputField;
struct ScrollArea;
} // namespace style

namespace Ui {
class PopupMenu;
class VerticalLayout;
} // namespace Ui

namespace WhiteUi {

// The editor is dark glass in every theme, like the karaoke itself; only the accent comes from the theme.
[[nodiscard]] QColor KaraokeFg();
[[nodiscard]] QColor KaraokeSubFg();
[[nodiscard]] QColor KaraokeFieldBg();
[[nodiscard]] QColor KaraokeFieldBgOver();
[[nodiscard]] QColor KaraokeAccent(double opacity = 1.);
// The accent as a text on the dark glass.
[[nodiscard]] QColor KaraokeAccentOver();
// Text and icons over the accent.
[[nodiscard]] QColor KaraokeOnAccent();
// A glass plate over the blurred backdrop; a dense one is readable over the canvas too.
void PaintKaraokeCard(QPainter &p, const QRectF &rect, bool dense = false);
void PaintKaraokeIcon(
	QPainter &p,
	const QRectF &rect,
	const style::icon &icon);

[[nodiscard]] const style::font &KaraokeSmallFont();
// A field without its own frame, it lies on a background drawn around it.
[[nodiscard]] const style::InputField &KaraokeFieldStyle();
[[nodiscard]] const style::ScrollArea &KaraokeScrollStyle();

// A button drawn by its owner: over and on are animated from 0 to 1.
class PaintedButton final : public Ui::AbstractButton {
public:
	struct Look {
		QRectF rect;
		double over = 0.;
		double on = 0.;
	};
	using Paint = Fn<void(QPainter&, const Look&)>;

	PaintedButton(QWidget *parent, const QString &name, Paint paint);

	void setOn(bool on, anim::type animated = anim::type::normal);

protected:
	void paintEvent(QPaintEvent *e) override;
	void onStateChanged(State was, StateChangeSource source) override;

private:
	const Paint _paint;
	bool _over = false;
	bool _on = false;
	bool _dim = false;
	Ui::Animations::Simple _dimAnimation;
	Ui::Animations::Simple _overAnimation;
	Ui::Animations::Simple _onAnimation;

};

// A row that places its children for a width and tells the height they took.
class KaraokeRow final : public Ui::RpWidget {
public:
	using Layout = Fn<int(int width)>;

	explicit KaraokeRow(QWidget *parent) : RpWidget(parent) {
	}

	void setLayout(Layout layout) {
		_layout = std::move(layout);
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return _layout ? _layout(newWidth) : 0;
	}

private:
	Layout _layout;

};

// Follows one value of the current look.
template <typename Value>
[[nodiscard]] rpl::producer<Value> KaraokeLive(
		Fn<Value(const ::Whitegram::Music::KaraokeStyle&)> get) {
	return rpl::single(
		rpl::empty
	) | rpl::then(
		::Whitegram::Music::StyleChanges()
	) | rpl::map([=] {
		return get(::Whitegram::Music::Style());
	}) | rpl::distinct_until_changed();
}

// Adds rows of properties to a panel; every row shows and edits the current look.
class KaraokeForm final {
public:
	using Style = ::Whitegram::Music::KaraokeStyle;
	using Menu = base::unique_qptr<Ui::PopupMenu>;

	KaraokeForm(
		not_null<Ui::VerticalLayout*> container,
		not_null<KaraokeEdits*> edits,
		not_null<Menu*> menu);

	void title(const QString &text);
	void hint(const QString &text);
	void toggle(
		const QString &text,
		Fn<bool(const Style&)> get,
		Fn<void(Style&, bool)> set);
	void slider(
		const QString &text,
		int from,
		int step,
		int steps,
		const QString &suffix,
		Fn<int(const Style&)> get,
		Fn<void(Style&, int)> set);
	// Options side by side in a grid.
	void chips(
		std::vector<QString> options,
		int columns,
		Fn<int(const Style&)> get,
		Fn<void(Style&, int)> set);
	// A row with the chosen value; the menu is filled when it opens.
	void choice(
		const QString &text,
		rpl::producer<QString> value,
		Fn<void(not_null<Ui::PopupMenu*>)> fill);
	void colors(
		std::vector<QColor> colors,
		Fn<QColor(const Style&)> get,
		Fn<void(Style&, QColor)> set);
	void button(
		const QString &text,
		Fn<void()> callback,
		rpl::producer<bool> enabled = rpl::single(true));
	// A button that changes the look; it is dim while a click would change nothing.
	void edit(
		const QString &text,
		Fn<void(Style&)> change,
		bool attention = false);

private:
	void addButton(
		const QString &text,
		Fn<void()> callback,
		rpl::producer<bool> enabled,
		bool attention);

	const not_null<Ui::VerticalLayout*> _container;
	const not_null<KaraokeEdits*> _edits;
	const not_null<Menu*> _menu;

};

} // namespace WhiteUi
