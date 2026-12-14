// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/chat_wrapped/chat_wrapped_panel.h"

#include "base/unique_qptr.h"
#include "core/file_utilities.h"
#include "lang/lang_keys.h"
#include "ui/effects/animations.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/color_editor.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/wrap/vertical_layout_reorder.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/vertical_list.h"

#include "styles/style_layers.h"
#include "styles/style_widgets.h"

#include <QtGui/QCursor>
#include <QtGui/QMouseEvent>

namespace WhiteFeatures::ChatWrapped {
namespace {

constexpr auto kThemes = std::array{
	Theme::Violet,
	Theme::Crimson,
	Theme::Light,
	Theme::Mono,
	Theme::Avatar,
	Theme::Custom,
};
constexpr auto kSwatch = 30;
constexpr auto kSwatchesHeight = 46;
constexpr auto kHandleWidth = 32;
constexpr auto kIndent = 28;
constexpr auto kRing = crl::time(180);
constexpr auto kSnapshotHeight = 220;

enum class Digits {
	Mono,
	Sans,
};

struct Shared {
	QPointer<Ui::Checkbox> words;
	base::unique_qptr<Ui::PopupMenu> menu;
	rpl::event_stream<> updates;
};

struct BlockEntry {
	Block block;
	QString text;
};

[[nodiscard]] QColor Rgb(uint32 rgb) {
	return QColor(QRgb(rgb | 0xFF000000U));
}

[[nodiscard]] style::margins Row(int indent = 0) {
	return st::boxRowPadding
		+ style::margins(indent, st::boxLittleSkip, 0, 0);
}

[[nodiscard]] QString ThemeName(Theme theme) {
	switch (theme) {
	case Theme::Violet: return tr::white_ChatWrappedThemeViolet(tr::now);
	case Theme::Crimson:
		return tr::white_ChatWrappedThemeCrimson(tr::now);
	case Theme::Light: return tr::white_ChatWrappedThemeLight(tr::now);
	case Theme::Mono: return tr::white_ChatWrappedThemeMono(tr::now);
	case Theme::Avatar: return tr::white_ChatWrappedThemeAvatar(tr::now);
	case Theme::Custom: return tr::white_ChatWrappedThemeCustom(tr::now);
	}
	return QString();
}

[[nodiscard]] QString SlideName(Slide slide) {
	switch (slide) {
	case Slide::Cover: return tr::white_ChatWrappedSlideCover(tr::now);
	case Slide::Talk: return tr::white_ChatWrappedTalkTitle(tr::now);
	case Slide::Rhythm: return tr::white_ChatWrappedRhythmTitle(tr::now);
	case Slide::Speed: return tr::white_ChatWrappedSpeedTitle(tr::now);
	case Slide::Words: return tr::white_ChatWrappedWordsTitle(tr::now);
	case Slide::Media: return tr::white_ChatWrappedMediaTitle(tr::now);
	}
	return QString();
}

[[nodiscard]] std::vector<BlockEntry> Blocks(Slide slide) {
	switch (slide) {
	case Slide::Cover: return {
		{
			Block::CoverNames,
			tr::white_ChatWrappedBlockNames(tr::now),
		},
		{
			Block::CoverMessages,
			tr::white_ChatWrappedBlockCount(tr::now),
		},
	};
	case Slide::Talk: return {
		{
			Block::TalkFirst,
			tr::white_ChatWrappedBlockFirst(tr::now),
		},
		{
			Block::TalkPerDay,
			tr::white_ChatWrappedBlockPerDay(tr::now),
		},
	};
	case Slide::Rhythm: return {
		{
			Block::RhythmPeak,
			tr::white_ChatWrappedBlockPeak(tr::now),
		},
		{
			Block::RhythmDay,
			tr::white_ChatWrappedBlockDay(tr::now),
		},
		{
			Block::RhythmStreak,
			tr::white_ChatWrappedBlockStreak(tr::now),
		},
	};
	case Slide::Speed: return {
		{
			Block::SpeedReplies,
			tr::white_ChatWrappedBlockReplies(tr::now),
		},
		{
			Block::SpeedLongest,
			tr::white_ChatWrappedBlockLongest(tr::now),
		},
		{
			Block::SpeedNight,
			tr::white_ChatWrappedBlockNight(tr::now),
		},
	};
	case Slide::Words: return {
		{ Block::Words, tr::white_ChatWrappedWords(tr::now) },
		{ Block::Emoji, tr::white_ChatWrappedBlockEmoji(tr::now) },
		{ Block::Laughs, tr::white_ChatWrappedBlockLaughs(tr::now) },
	};
	case Slide::Media: return {
		{
			Block::MediaSticker,
			tr::white_ChatWrappedBlockSticker(tr::now),
		},
	};
	}
	return {};
}

[[nodiscard]] int Closest(const std::vector<int> &values, int value) {
	auto result = 0;
	for (auto i = 1; i != int(values.size()); ++i) {
		const auto distance = std::abs(values[i] - value);
		if (distance < std::abs(values[result] - value)) {
			result = i;
		}
	}
	return result;
}

void AddChoice(
		not_null<Ui::VerticalLayout*> page,
		const QString &title,
		const std::vector<QString> &labels,
		int active,
		Fn<void(int)> chosen) {
	Ui::AddSubsectionTitle(page, rpl::single(title));
	const auto slider = page->add(
		object_ptr<Ui::SettingsSlider>(
			page,
			st::defaultSettingsSlider),
		st::boxRowPadding);
	for (const auto &label : labels) {
		slider->addSection(label);
	}
	slider->setActiveSectionFast(active);
	slider->sectionActivated(
	) | rpl::on_next(std::move(chosen), slider->lifetime());
}

[[nodiscard]] not_null<Ui::SlideWrap<Ui::VerticalLayout>*> AddWrap(
		not_null<Ui::VerticalLayout*> page) {
	return page->add(object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
		page,
		object_ptr<Ui::VerticalLayout>(page)));
}

void AddNote(not_null<Ui::VerticalLayout*> page, const QString &text) {
	const auto label = page->add(
		object_ptr<Ui::FlatLabel>(page, text, st::boxDividerLabel),
		Row());
	label->setTextColorOverride(st::windowSubTextFg->c);
}

// A circle for every theme, the chosen one ringed.
class Swatches final : public Ui::RpWidget {
public:
	Swatches(
		QWidget *parent,
		not_null<Style*> style,
		Fn<uint32()> avatar,
		Fn<void()> chosen);

protected:
	int resizeGetHeight(int newWidth) override;
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;

private:
	[[nodiscard]] QRect circle(int index) const;

	const not_null<Style*> _style;
	const Fn<uint32()> _avatar;
	const Fn<void()> _chosen;
	Ui::Animations::Simple _ring;
	Theme _was = Theme::Violet;

};

Swatches::Swatches(
	QWidget *parent,
	not_null<Style*> style,
	Fn<uint32()> avatar,
	Fn<void()> chosen)
: RpWidget(parent)
, _style(style)
, _avatar(std::move(avatar))
, _chosen(std::move(chosen))
, _was(style->theme) {
	setCursor(style::cur_pointer);
}

int Swatches::resizeGetHeight(int newWidth) {
	return style::ConvertScale(kSwatchesHeight);
}

QRect Swatches::circle(int index) const {
	const auto size = style::ConvertScale(kSwatch);
	const auto step = width() / int(kThemes.size());
	return QRect(
		step * index + (step - size) / 2,
		(height() - size) / 2,
		size,
		size);
}

void Swatches::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto ring = style::ConvertScale(4);
	const auto shown = _ring.value(1.);
	for (auto i = 0; i != int(kThemes.size()); ++i) {
		auto themed = *_style;
		themed.theme = kThemes[i];
		const auto palette = MakePalette(themed, _avatar());
		const auto rect = circle(i);
		p.setPen(QPen(st::windowSubTextFg->c, 1));
		p.setBrush(Rgb(palette.ink));
		p.drawEllipse(rect);
		const auto inset = rect.width() / 4;
		p.setPen(Qt::NoPen);
		p.setBrush(Rgb(palette.accent));
		p.drawEllipse(
			rect.marginsRemoved({ inset, inset, inset, inset }));
		const auto now = (kThemes[i] == _style->theme);
		const auto was = (kThemes[i] == _was) && !now;
		const auto opacity = now ? shown : was ? (1. - shown) : 0.;
		if (opacity > 0.) {
			p.setOpacity(opacity);
			p.setPen(QPen(
				st::activeLineFg->c,
				style::ConvertScale(2)));
			p.setBrush(Qt::NoBrush);
			p.drawEllipse(rect.marginsAdded(
				{ ring, ring, ring, ring }));
			p.setOpacity(1.);
		}
	}
}

void Swatches::mousePressEvent(QMouseEvent *e) {
	for (auto i = 0; i != int(kThemes.size()); ++i) {
		const auto area = circle(i).marginsAdded({ 6, 6, 6, 6 });
		if (!area.contains(e->pos())) {
			continue;
		} else if (kThemes[i] == _style->theme) {
			return;
		}
		_was = _style->theme;
		_style->theme = kThemes[i];
		_ring.start([=] { update(); }, 0., 1., kRing);
		_chosen();
		return;
	}
}

// A color of the custom theme: its name and a circle of it.
class ColorRow final : public Ui::AbstractButton {
public:
	ColorRow(QWidget *parent, const QString &text, Fn<uint32()> color);

protected:
	int resizeGetHeight(int newWidth) override;
	void paintEvent(QPaintEvent *e) override;

private:
	const QString _text;
	const Fn<uint32()> _color;

};

ColorRow::ColorRow(QWidget *parent, const QString &text, Fn<uint32()> color)
: AbstractButton(parent)
, _text(text)
, _color(std::move(color)) {
}

int ColorRow::resizeGetHeight(int newWidth) {
	return st::normalFont->height + 2 * st::boxLittleSkip;
}

void ColorRow::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.setFont(st::normalFont);
	p.setPen(st::windowFg);
	p.drawText(rect(), _text, style::al_left);
	const auto size = st::normalFont->height + st::boxLittleSkip;
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(QPen(st::windowSubTextFg->c, 1));
	p.setBrush(Rgb(_color()));
	p.drawEllipse(QRect(
		width() - size,
		(height() - size) / 2,
		size,
		size));
}

// The editor box covers the panel, so it shows the card itself.
void EditColor(
		const PanelArgs &args,
		const QString &title,
		uint32 Colors::*field) {
	const auto style = args.style;
	const auto initial = style->custom.*field;
	const auto changed = args.changed;
	const auto set = crl::guard(args.box.get(), [=](uint32 color) {
		style->custom.*field = color;
		changed();
	});
	const auto snapshot = args.snapshot;
	args.box->uiShow()->showBox(Box([=](not_null<Ui::GenericBox*> box) {
		const auto preview = box->addRow(
			object_ptr<Ui::RpWidget>(box),
			style::margins());
		preview->resize(
			preview->width(),
			style::ConvertScale(kSnapshotHeight));
		preview->paintRequest() | rpl::on_next([=] {
			const auto ratio = style::DevicePixelRatio();
			auto image = snapshot(preview->height() * ratio);
			image.setDevicePixelRatio(ratio);
			auto p = QPainter(preview);
			const auto shown = image.width() / ratio;
			p.drawImage((preview->width() - shown) / 2, 0, image);
		}, preview->lifetime());
		const auto editor = box->addRow(
			object_ptr<ColorEditor>(
				box,
				ColorEditor::Mode::HSL,
				Rgb(initial)),
			style::margins());
		const auto saved = std::make_shared<bool>(false);
		editor->colorValue() | rpl::on_next([=](QColor color) {
			set(color.rgb() & 0xFFFFFFU);
			preview->update();
		}, editor->lifetime());
		const auto save = [=] {
			*saved = true;
			box->closeBox();
		};
		editor->submitRequests(
		) | rpl::on_next(save, editor->lifetime());
		box->boxClosing() | rpl::on_next([=] {
			if (!*saved) {
				set(initial);
			}
		}, box->lifetime());
		box->setFocusCallback([=] { editor->setInnerFocus(); });
		box->addButton(tr::lng_settings_save(), save);
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
		box->setTitle(rpl::single(title));
		box->setWidth(editor->width());
	}));
}

void FillTheme(
		not_null<Ui::VerticalLayout*> page,
		const PanelArgs &args,
		not_null<Shared*> shared) {
	const auto style = args.style;
	const auto name = page->add(
		object_ptr<Ui::FlatLabel>(
			page,
			ThemeName(style->theme),
			st::boxLabel),
		Row());
	const auto swatches = page->add(
		object_ptr<Swatches>(page, style, args.avatar, args.changed),
		Row());
	const auto custom = AddWrap(page);
	const auto colors = custom->entity();
	const auto addColor = [&](
			const QString &text,
			uint32 Colors::*field) {
		const auto row = colors->add(
			object_ptr<ColorRow>(
				colors,
				text,
				[=] { return style->custom.*field; }),
			Row());
		row->setClickedCallback([=] {
			EditColor(args, text, field);
		});
		shared->updates.events() | rpl::on_next([=] {
			row->update();
		}, row->lifetime());
	};
	addColor(
		tr::white_ChatWrappedColorBack(tr::now),
		&Colors::background);
	addColor(tr::white_ChatWrappedColorAccent(tr::now), &Colors::accent);
	addColor(tr::white_ChatWrappedColorText(tr::now), &Colors::text);
	const auto corrected = AddWrap(colors);
	AddNote(corrected->entity(), tr::white_ChatWrappedCorrected(tr::now));
	const auto update = [=](anim::type animated) {
		name->setText(ThemeName(style->theme));
		custom->toggle(style->theme == Theme::Custom, animated);
		auto changed = false;
		[[maybe_unused]] const auto palette = MakePalette(
			*style,
			0,
			&changed);
		corrected->toggle(changed, animated);
		swatches->update();
	};
	shared->updates.events() | rpl::on_next([=] {
		update(anim::type::normal);
	}, page->lifetime());
	update(anim::type::instant);

	Ui::AddSubsectionTitle(page, tr::white_ChatWrappedNumbers());
	const auto digits = std::make_shared<Ui::RadioenumGroup<Digits>>(
		style->sansNumbers ? Digits::Sans : Digits::Mono);
	const auto addDigits = [&](Digits value, const QString &text) {
		page->add(
			object_ptr<Ui::Radioenum<Digits>>(
				page,
				digits,
				value,
				text,
				st::defaultBoxCheckbox),
			Row());
	};
	addDigits(Digits::Mono, tr::white_ChatWrappedNumbersMono(tr::now));
	addDigits(Digits::Sans, tr::white_ChatWrappedNumbersSans(tr::now));
	digits->setChangedCallback([=](Digits value) {
		style->sansNumbers = (value == Digits::Sans);
		args.changed();
	});
	const auto scales = std::vector<int>{ kScaleMin, 100, kScaleMax };
	AddChoice(
		page,
		tr::white_ChatWrappedSize(tr::now),
		{
			tr::white_ChatWrappedSizeSmall(tr::now),
			tr::white_ChatWrappedSizeNormal(tr::now),
			tr::white_ChatWrappedSizeLarge(tr::now),
		},
		Closest(scales, style->scale),
		[=](int index) {
			style->scale = scales[index];
			args.changed();
		});
}

void FillBack(
		not_null<Ui::VerticalLayout*> page,
		const PanelArgs &args,
		not_null<Shared*> shared) {
	const auto style = args.style;
	const auto group = std::make_shared<Ui::RadioenumGroup<Backdrop>>(
		style->backdrop);
	const auto add = [&](Backdrop value, const QString &text) {
		page->add(
			object_ptr<Ui::Radioenum<Backdrop>>(
				page,
				group,
				value,
				text,
				st::defaultBoxCheckbox),
			Row());
	};
	add(Backdrop::Eye, tr::white_ChatWrappedBackEye(tr::now));
	add(Backdrop::Noise, tr::white_ChatWrappedBackNoise(tr::now));
	add(Backdrop::Solid, tr::white_ChatWrappedBackSolid(tr::now));
	add(Backdrop::Picture, tr::white_ChatWrappedBackPicture(tr::now));
	const auto picture = AddWrap(page);
	const auto inner = picture->entity();
	const auto choose = inner->add(
		object_ptr<Ui::LinkButton>(
			inner,
			tr::white_ChatWrappedChoosePicture(tr::now)),
		Row(kIndent));
	const auto box = args.box;
	const auto opened = [=](FileDialog::OpenResult &&result) {
		if (result.paths.isEmpty()) {
			return;
		} else if (!args.choosePicture(result.paths.front())) {
			box->showToast(
				tr::white_ChatWrappedPictureFailed(tr::now));
			return;
		}
		style->backdrop = Backdrop::Picture;
		group->setValue(Backdrop::Picture);
		args.changed();
	};
	const auto chosen = crl::guard(box.get(), std::move(opened));
	choose->setClickedCallback([=] {
		FileDialog::GetOpenPath(
			box.get(),
			tr::white_ChatWrappedChoosePicture(tr::now),
			FileDialog::ImagesFilter(),
			chosen);
	});
	const auto dims = std::vector<int>{ 40, 60, 80 };
	AddChoice(
		inner,
		tr::white_ChatWrappedDim(tr::now),
		{ u"40%"_q, u"60%"_q, u"80%"_q },
		Closest(dims, style->dim),
		[=](int index) {
			style->dim = dims[index];
			args.changed();
		});
	group->setChangedCallback([=](Backdrop value) {
		style->backdrop = value;
		picture->toggle(
			value == Backdrop::Picture,
			anim::type::normal);
		args.changed();
	});
	picture->toggle(
		style->backdrop == Backdrop::Picture,
		anim::type::instant);
}

[[nodiscard]] not_null<Ui::RpWidget*> AddHandle(
		not_null<Ui::RpWidget*> parent) {
	const auto handle = Ui::CreateChild<Ui::RpWidget>(parent.get());
	handle->setCursor(style::cur_sizeall);
	handle->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(handle);
		const auto line = style::ConvertScale(14);
		const auto left = (handle->width() - line) / 2;
		const auto middle = handle->height() / 2;
		const auto gap = style::ConvertScale(5);
		for (auto i = -1; i != 2; ++i) {
			p.fillRect(
				left,
				middle + i * gap,
				line,
				style::ConvertScale(2),
				st::windowSubTextFg);
		}
	}, handle->lifetime());
	return handle;
}

void FillSlides(
		not_null<Ui::VerticalLayout*> page,
		const PanelArgs &args,
		not_null<Shared*> shared) {
	const auto style = args.style;
	AddNote(page, tr::white_ChatWrappedSlidesHint(tr::now));
	const auto list = page->add(object_ptr<Ui::VerticalLayout>(page));
	const auto handles = std::make_shared<
		std::vector<not_null<Ui::RpWidget*>>>();
	for (const auto slide : style->order) {
		const auto item = list->add(
			object_ptr<Ui::VerticalLayout>(list));
		const auto header = item->add(
			object_ptr<Ui::RpWidget>(item),
			Row());
		const auto check = Ui::CreateChild<Ui::Checkbox>(
			header,
			SlideName(slide),
			SlideOn(*style, slide),
			st::defaultBoxCheckbox);
		const auto handle = AddHandle(header);
		handles->push_back(handle);
		header->widthValue() | rpl::on_next([=](int width) {
			const auto handleWidth = style::ConvertScale(
				kHandleWidth);
			check->resizeToWidth(width - handleWidth);
			check->moveToLeft(0, 0);
			const auto height = check->heightNoMargins();
			handle->setGeometry(
				width - handleWidth,
				0,
				handleWidth,
				height);
			header->resize(width, height);
		}, header->lifetime());
		check->checkedChanges() | rpl::on_next([=](bool checked) {
			SetSlideOn(*style, slide, checked);
			if (!checked && SlideOn(*style, slide)) {
				// The last slide on stays on.
				check->setChecked(true);
			}
			args.changed();
		}, check->lifetime());
		for (const auto &entry : Blocks(slide)) {
			const auto block = entry.block;
			const auto toggle = item->add(
				object_ptr<Ui::Checkbox>(
					item,
					entry.text,
					BlockOn(*style, block),
					st::defaultBoxCheckbox),
				Row(kIndent));
			if (block == Block::Words) {
				shared->words = toggle;
			}
			toggle->checkedChanges(
			) | rpl::on_next([=](bool checked) {
				SetBlockOn(*style, block, checked);
				args.changed();
			}, toggle->lifetime());
		}
	}
	const auto reorder = page->lifetime().make_state<
		Ui::VerticalLayoutReorder>(list);
	reorder->setMouseEventProxy([=](int index) {
		return (*handles)[index];
	});
	reorder->start();
	reorder->updates(
	) | rpl::on_next([=](Ui::VerticalLayoutReorder::Single data) {
		using State = Ui::VerticalLayoutReorder::State;
		if (data.state != State::Applied) {
			return;
		}
		const auto from = data.oldPosition;
		const auto till = data.newPosition;
		const auto slide = style->order[from];
		style->order.erase(style->order.begin() + from);
		style->order.insert(style->order.begin() + till, slide);
		const auto handle = (*handles)[from];
		handles->erase(handles->begin() + from);
		handles->insert(handles->begin() + till, handle);
		args.changed();
	}, page->lifetime());
}

void AddField(
		not_null<Ui::VerticalLayout*> page,
		const QString &placeholder,
		QString *value,
		int limit,
		Fn<void()> changed) {
	const auto field = page->add(
		object_ptr<Ui::InputField>(
			page,
			st::defaultInputField,
			rpl::single(placeholder),
			*value),
		Row());
	field->setMaxLength(limit);
	field->changes() | rpl::on_next([=] {
		*value = field->getLastText().simplified().left(limit);
		changed();
	}, field->lifetime());
}

void FillText(
		not_null<Ui::VerticalLayout*> page,
		const PanelArgs &args,
		not_null<Shared*> shared) {
	const auto style = args.style;
	Ui::AddSubsectionTitle(page, tr::white_ChatWrappedTitleField());
	AddField(
		page,
		args.defaultTitle,
		&style->title,
		kTitleLimit,
		args.changed);
	Ui::AddSubsectionTitle(page, tr::white_ChatWrappedCaptionField());
	AddField(
		page,
		args.defaultCaption,
		&style->caption,
		kCaptionLimit,
		args.changed);

	Ui::AddSubsectionTitle(page, tr::white_ChatWrappedNames());
	const auto names = std::make_shared<Ui::RadioenumGroup<Names>>(
		style->names);
	const auto add = [&](Names value, const QString &text) {
		page->add(
			object_ptr<Ui::Radioenum<Names>>(
				page,
				names,
				value,
				text,
				st::defaultBoxCheckbox),
			Row());
	};
	add(Names::Real, tr::white_ChatWrappedNamesReal(tr::now));
	add(Names::Hidden, tr::white_ChatWrappedHide(tr::now));
	if (!args.group) {
		add(Names::Custom, tr::white_ChatWrappedNamesCustom(tr::now));
	}
	const auto labels = AddWrap(page);
	AddField(
		labels->entity(),
		tr::white_ChatWrappedMyLabel(tr::now),
		&style->myLabel,
		kLabelLimit,
		args.changed);
	AddField(
		labels->entity(),
		tr::white_ChatWrappedTheirLabel(tr::now),
		&style->theirLabel,
		kLabelLimit,
		args.changed);
	const auto warning = AddWrap(page);
	AddNote(
		warning->entity(),
		tr::white_ChatWrappedGroupWarning(tr::now));
	const auto update = [=](anim::type animated) {
		labels->toggle(style->names == Names::Custom, animated);
		warning->toggle(
			args.group && style->names != Names::Hidden,
			animated);
	};
	names->setChangedCallback([=](Names value) {
		style->names = value;
		// Words are all that is left of the talk, so they go too.
		if (value == Names::Hidden && shared->words) {
			shared->words->setChecked(false);
		}
		update(anim::type::normal);
		args.changed();
	});
	update(anim::type::instant);

	const auto places = std::vector<Align>{
		Align::Left,
		Align::Center,
		Align::Right,
	};
	const auto place = int(
		std::find(places.begin(), places.end(), style->mark)
		- places.begin());
	AddChoice(
		page,
		tr::white_ChatWrappedMark(tr::now),
		{
			tr::white_ChatWrappedMarkLeft(tr::now),
			tr::white_ChatWrappedMarkCenter(tr::now),
			tr::white_ChatWrappedMarkRight(tr::now),
		},
		place,
		[=](int index) {
			style->mark = places[index];
			args.changed();
		});
	const auto sizes = std::vector<int>{
		kMarkScaleMin,
		100,
		kMarkScaleMax,
	};
	AddChoice(
		page,
		tr::white_ChatWrappedMarkSize(tr::now),
		{ u"90%"_q, u"100%"_q, u"120%"_q },
		Closest(sizes, style->markScale),
		[=](int index) {
			style->markScale = sizes[index];
			args.changed();
		});
}

void SavePreset(const PanelArgs &args) {
	const auto parent = args.box;
	const auto style = args.style;
	const auto presets = args.presets;
	const auto stored = args.store;
	const auto store = crl::guard(parent.get(), [=](const QString &name) {
		auto &list = *presets;
		const auto same = [&](const Preset &preset) {
			return preset.name == name;
		};
		const auto i = std::find_if(list.begin(), list.end(), same);
		if (i != list.end()) {
			i->style = *style;
		} else {
			list.push_back({ .name = name, .style = *style });
			if (int(list.size()) > kPresetsLimit) {
				list.erase(list.begin());
			}
		}
		stored();
		parent->showToast(tr::white_ChatWrappedPresetSaved(tr::now));
	});
	parent->uiShow()->showBox(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(tr::white_ChatWrappedPresetName());
		const auto field = box->addRow(object_ptr<Ui::InputField>(
			box,
			st::defaultInputField,
			tr::white_ChatWrappedPresetName(),
			QString()));
		field->setMaxLength(kPresetNameLimit);
		box->setFocusCallback([=] { field->setFocusFast(); });
		const auto save = [=] {
			const auto text = field->getLastText().simplified();
			const auto name = text.left(kPresetNameLimit);
			if (name.isEmpty()) {
				field->showError();
				return;
			}
			store(name);
			box->closeBox();
		};
		field->submits() | rpl::on_next(save, field->lifetime());
		box->addButton(tr::lng_settings_save(), save);
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

void AddPresets(
		not_null<Ui::VerticalLayout*> container,
		const PanelArgs &args,
		not_null<Shared*> shared) {
	const auto button = container->add(
		object_ptr<Ui::LinkButton>(
			container,
			tr::white_ChatWrappedPresets(tr::now)),
		Row(),
		style::al_right);
	const auto box = args.box;
	const auto target = args.style;
	const auto replaced = args.replaced;
	// The menu goes away with the panel, so replace the style after it.
	const auto apply = [=](Style style) {
		crl::on_main(box.get(), [=] {
			*target = style;
			replaced();
		});
	};
	const auto fresh = [group = args.group] {
		auto style = Style();
		if (group) {
			style.names = Names::Hidden;
			SetBlockOn(style, Block::Words, false);
		}
		return style;
	};
	button->setClickedCallback([=] {
		auto menu = base::make_unique_q<Ui::PopupMenu>(
			box.get(),
			st::popupMenuWithIcons);
		for (const auto &preset : *args.presets) {
			auto style = preset.style;
			if (args.group && style.names == Names::Custom) {
				style.names = Names::Hidden;
			}
			menu->addAction(preset.name, [=] { apply(style); });
		}
		if (!args.presets->empty()) {
			menu->addSeparator();
		}
		menu->addAction(
			tr::white_ChatWrappedPresetSave(tr::now),
			[=] { SavePreset(args); });
		menu->addAction(
			tr::white_ChatWrappedPresetReset(tr::now),
			[=] { apply(fresh()); });
		menu->popup(QCursor::pos());
		shared->menu = std::move(menu);
	});
}

} // namespace

void AddPanel(not_null<Ui::VerticalLayout*> container, PanelArgs args) {
	// The box clears the container and fills it anew after a preset.
	const auto panel = container->add(
		object_ptr<Ui::VerticalLayout>(container));
	const auto shared = panel->lifetime().make_state<Shared>();
	const auto changed = args.changed;
	args.changed = [=] {
		changed();
		shared->updates.fire({});
	};
	AddPresets(panel, args, shared);
	const auto tabs = panel->add(
		object_ptr<Ui::SettingsSlider>(
			panel,
			st::defaultSettingsSlider),
		st::boxRowPadding);
	tabs->setSections({
		tr::white_ChatWrappedTabTheme(tr::now),
		tr::white_ChatWrappedTabBack(tr::now),
		tr::white_ChatWrappedTabSlides(tr::now),
		tr::white_ChatWrappedTabText(tr::now),
	});
	using Fill = void(*)(
		not_null<Ui::VerticalLayout*>,
		const PanelArgs&,
		not_null<Shared*>);
	const auto fills = std::array<Fill, 4>{
		FillTheme,
		FillBack,
		FillSlides,
		FillText,
	};
	auto pages = std::vector<
		not_null<Ui::SlideWrap<Ui::VerticalLayout>*>>();
	for (const auto fill : fills) {
		const auto page = AddWrap(panel);
		fill(page->entity(), args, shared);
		pages.push_back(page);
	}
	const auto tab = args.tab;
	const auto show = [=](int index, anim::type animated) {
		*tab = index;
		for (auto i = 0; i != int(pages.size()); ++i) {
			const auto now = (i == index);
			pages[i]->toggle(
				now,
				now ? animated : anim::type::instant);
		}
	};
	const auto active = std::clamp(*tab, 0, int(fills.size()) - 1);
	tabs->setActiveSectionFast(active);
	show(active, anim::type::instant);
	tabs->sectionActivated() | rpl::on_next([=](int index) {
		show(index, anim::type::normal);
	}, tabs->lifetime());
}

} // namespace WhiteFeatures::ChatWrapped
