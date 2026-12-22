/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/ui/components/karaoke_editor.h"

#include "base/invoke_queued.h"
#include "core/file_utilities.h"
#include "mainwindow.h"
#include "ui/painter.h"
#include "ui/toast/toast.h"
#include "ui/ui_utility.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "white/ui/components/karaoke_girl.h"
#include "white/ui/components/karaoke_scene.h"
#include "white/ui/components/lyrics_window.h"
#include "white/white_settings.h"
#include "window/window_session_controller.h"

#include "styles/style_basic.h"
#include "styles/style_iv.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"

#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtGui/QFontDatabase>
#include <QtGui/QPainterPath>
#include <QtGui/QScreen>

#include <array>

namespace WhiteUi {
namespace {

using namespace ::Whitegram::Music;

constexpr auto kGap = 14;
constexpr auto kTopHeight = 58;
constexpr auto kBottomHeight = 68;
constexpr auto kLibraryWidth = 308;
constexpr auto kPropertiesWidth = 320;
constexpr auto kNameLimit = 64;
constexpr auto kFadeMs = crl::time(200);
constexpr auto kTickMs = crl::time(33);
constexpr auto kInterludeMs = 3000;
constexpr auto kPreviewMs = crl::time(260);
constexpr auto kSavedMs = crl::time(1300);
constexpr auto kNoticeShowMs = crl::time(320);
constexpr auto kNoticeHideMs = crl::time(180);
constexpr auto kNoticeMarkMs = crl::time(520);
constexpr auto kNoticeStayMs = crl::time(2300);

struct EffectInfo {
	KaraokeEffect effect = KaraokeEffect::Particles;
	const char *name = nullptr;
	int max = 200;
};
constexpr auto kEffects = std::array<EffectInfo, kKaraokeEffectCount>{ {
	{ KaraokeEffect::Particles, "Частицы в воздухе" },
	{ KaraokeEffect::Glow, "Свечение фона в такт" },
	{ KaraokeEffect::Light, "Лучи в энергичных местах" },
	{ KaraokeEffect::MoodTint, "Оттенок дождя и мрака" },
	{ KaraokeEffect::Arches, "Арки в мрачных песнях" },
	{ KaraokeEffect::WordEffects, "Цвет и значки слов", 100 },
	{ KaraokeEffect::WordGlow, "Свечение слов" },
	{ KaraokeEffect::WordPop, "Движение слов" },
	{ KaraokeEffect::GlassBeat, "Стекло и обложка в такт" },
	{ KaraokeEffect::CardMotion, "Движение обложки и пыль" },
	{ KaraokeEffect::SoftFocus, "Размытие соседних строк" },
	{ KaraokeEffect::Interlude, "Точки в проигрыше", 100 },
	{ KaraokeEffect::Petals, "Летящие лепестки" },
	{ KaraokeEffect::Rays, "Лучи скорости из центра" },
	{ KaraokeEffect::SpeedLines, "Линии ветра" },
	{ KaraokeEffect::Sparks, "Искры-звёздочки" },
	{ KaraokeEffect::Cracks, "Трещины по краям" },
	{ KaraokeEffect::Film, "Видеофон по словам песни", 150 },
} };

constexpr auto kWidgetGroups = std::array{
	"Здоровье",
	"Время",
	"Люди",
	"Места",
	"Музыка",
	"Вещи",
};

rpl::event_stream<> PresetsChanged;

[[nodiscard]] int S(int value) {
	return style::ConvertScale(value);
}

[[nodiscard]] QString Utf(const char *text) {
	return QString::fromUtf8(text);
}

[[nodiscard]] const style::icon &IconFor(KaraokeElement part) {
	switch (part) {
	case KaraokeElement::NowCard:
		return st::menuIconPhoto;
	case KaraokeElement::PlayerCard:
		return st::menuIconSoundOn;
	case KaraokeElement::LeftWidget:
		return st::menuIconStats;
	case KaraokeElement::RightWidget:
		return st::menuIconStats;
	case KaraokeElement::Lyrics:
		return st::menuIconFont;
	case KaraokeElement::Island:
		return st::menuIconDockBounce;
	case KaraokeElement::StatusBar:
		return st::menuIconInfo;
	case KaraokeElement::Toast:
		return st::menuIconNotifications;
	case KaraokeElement::Weather:
		return st::menuIconNightMode;
	case KaraokeElement::Flower:
		return st::menuIconStar;
	case KaraokeElement::PulseStrip:
		return st::menuIconReactions;
	case KaraokeElement::FactCard:
		return st::menuIconInfo;
	case KaraokeElement::TrackBar:
		return st::menuIconSoundOn;
	case KaraokeElement::Heartline:
		return st::menuIconReactions;
	case KaraokeElement::ProgressLine:
		return st::menuIconStats;
	}
	return st::menuIconCustomize;
}

[[nodiscard]] const style::icon &BackgroundIcon() {
	return st::menuIconPalette;
}

void AddHeader(
		not_null<Ui::VerticalLayout*> container,
		const style::icon &icon,
		const QString &name) {
	const auto header = container->add(
		object_ptr<Ui::RpWidget>(container),
		style::margins(S(16), S(10), S(16), S(6)));
	header->resize(header->width(), S(36));
	header->paintOn([=, &icon](QPainter &p) {
		const auto side = header->height();
		PaintKaraokeIcon(p, QRectF(0., 0., side, side), icon);
		p.setPen(KaraokeFg());
		p.setFont(st::boxTitleFont);
		p.drawText(
			QRect(side + S(12), 0, header->width() - side - S(12), side),
			Qt::AlignLeft | Qt::AlignVCenter,
			name);
	});
}

// The parts drawn on a glass plate; the island and the weather chip are small capsules without frost.
void AddGlassSliders(KaraokeForm &form, not_null<KaraokeEdits*> edits, KaraokeElement part) {
	const auto index = int(part);
	switch (part) {
	case KaraokeElement::NowCard:
	case KaraokeElement::PlayerCard:
	case KaraokeElement::LeftWidget:
	case KaraokeElement::RightWidget:
	case KaraokeElement::Island:
	case KaraokeElement::Toast:
	case KaraokeElement::Weather:
	case KaraokeElement::PulseStrip:
	case KaraokeElement::FactCard:
	case KaraokeElement::TrackBar:
		break;
	default:
		return;
	}
	form.title(Utf("Стекло"));
	form.slider(
		Utf("Прозрачность"),
		0,
		5,
		21,
		u"%"_q,
		[=](const KaraokeStyle &look) { return look.elements[index].transparency; },
		[=](KaraokeStyle &look, int value) { look.elements[index].transparency = value; });
	if (part != KaraokeElement::Island && part != KaraokeElement::Weather) {
		form.slider(
			Utf("Размытие"),
			0,
			10,
			11,
			u"%"_q,
			[=](const KaraokeStyle &look) { return look.elements[index].frost; },
			[=](KaraokeStyle &look, int value) { look.elements[index].frost = value; });
	}
	form.slider(
		Utf("Рамка"),
		0,
		5,
		21,
		u"%"_q,
		[=](const KaraokeStyle &look) { return look.elements[index].edge; },
		[=](KaraokeStyle &look, int value) { look.elements[index].edge = value; });
	form.edit(Utf("Такое стекло всем частям"), [=](KaraokeStyle &look) {
		const auto from = look.elements[index];
		for (auto &element : look.elements) {
			element.transparency = from.transparency;
			element.frost = from.frost;
			element.edge = from.edge;
		}
	});
}

// WordEffects and SoftFocus also obey older switches of the music settings.
[[nodiscard]] bool EffectShown(const KaraokeStyle &style, KaraokeEffect effect) {
	const auto &settings = WhiteSettings::getInstance();
	return EffectOn(style, effect)
		&& (effect != KaraokeEffect::WordEffects || settings.musicLyricsKeyword())
		&& (effect != KaraokeEffect::SoftFocus || settings.musicLyricsBlur());
}

void SetEffectShown(KaraokeStyle &style, KaraokeEffect effect, bool shown) {
	auto &settings = WhiteSettings::getInstance();
	SetEffectOn(style, effect, shown);
	if (shown && effect == KaraokeEffect::WordEffects) {
		settings.setMusicLyricsKeyword(true);
	} else if (shown && effect == KaraokeEffect::SoftFocus) {
		settings.setMusicLyricsBlur(true);
	}
}

[[nodiscard]] QPen RoundPen(QColor color, double width) {
	return QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
}

void PaintEye(QPainter &p, QPointF center, double width, QColor color, double open) {
	const auto half = width / 2.;
	auto path = QPainterPath(center - QPointF(half, 0.));
	path.quadTo(center - QPointF(0., half * 1.15), center + QPointF(half, 0.));
	path.quadTo(center + QPointF(0., half * 1.15), center - QPointF(half, 0.));
	p.setBrush(Qt::NoBrush);
	p.setPen(RoundPen(color, width * 0.085));
	p.drawPath(path);
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	p.drawEllipse(center, half * 0.3, half * 0.3);
	if (open < 1.) {
		const auto from = center + QPointF(-half * 0.75, half * 0.75);
		p.setPen(RoundPen(color, width * 0.085));
		p.drawLine(from, from + QPointF(half, -half) * 1.5 * (1. - open));
	}
}

void PaintCross(QPainter &p, QPointF center, double half, QColor color, double line) {
	p.setPen(RoundPen(color, line));
	p.drawLine(center - QPointF(half, half), center + QPointF(half, half));
	p.drawLine(center - QPointF(half, -half), center + QPointF(half, -half));
}

void PaintHover(QPainter &p, const QRectF &rect, double over, double radius) {
	if (over > 0.) {
		auto color = KaraokeFieldBg();
		color.setAlphaF(color.alphaF() * over);
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawRoundedRect(rect, radius, radius);
	}
}

[[nodiscard]] QColor DoneColor() {
	return QColor(92, 204, 134);
}

// How far a part of an animation went: 0 before from, 1 after till.
[[nodiscard]] double Phase(double value, double from, double till) {
	return std::clamp((value - from) / (till - from), 0., 1.);
}

// The tick is drawn by a pen: progress tells how much of it is already there.
void PaintTick(QPainter &p, QPointF center, double half, QColor color, double line, double progress) {
	const auto from = center + QPointF(-half, half * 0.05);
	const auto turn = center + QPointF(-half * 0.3, half * 0.7);
	const auto till = center + QPointF(half, -half * 0.65);
	const auto first = Phase(progress, 0., 0.35);
	const auto second = Phase(progress, 0.35, 1.);
	if (first <= 0.) {
		return;
	}
	auto path = QPainterPath(from);
	path.lineTo(from + (turn - from) * first);
	if (second > 0.) {
		path.lineTo(turn + (till - turn) * second);
	}
	p.setBrush(Qt::NoBrush);
	p.setPen(RoundPen(color, line));
	p.drawPath(path);
}

[[nodiscard]] QString FormatTime(std::int64_t ms) {
	const auto seconds = ms / 1000;
	return u"%1:%2"_q.arg(seconds / 60).arg(seconds % 60, 2, 10, QChar('0'));
}

[[nodiscard]] bool SameLook(const KaraokeStyle &current, const KaraokeStyle &preset) {
	return (AppliedKaraokePreset(current, preset) == current);
}

[[nodiscard]] std::vector<KaraokePresetFile> BuiltinFiles() {
	auto result = std::vector<KaraokePresetFile>();
	for (auto &preset : BuiltinKaraokePresets()) {
		result.push_back({ QString(), std::move(preset) });
	}
	return result;
}

// The previous content fades over the new one, so a page never jumps.
void FadeFrom(not_null<Ui::RpWidget*> parent, QRect geometry, QPixmap was) {
	const auto fade = Ui::CreateChild<Ui::RpWidget>(parent.get());
	const auto animation = fade->lifetime().make_state<Ui::Animations::Simple>();
	fade->setAttribute(Qt::WA_TransparentForMouseEvents);
	fade->setGeometry(geometry);
	fade->paintOn([=](QPainter &p) {
		const auto progress = animation->value(1.);
		p.setOpacity(std::max(1. - 2.5 * progress, 0.));
		p.drawPixmap(0, 0, was);
	});
	fade->show();
	animation->start([=] {
		fade->update();
		if (!animation->animating()) {
			fade->deleteLater();
		}
	}, 0., 1., kFadeMs, anim::easeOutCubic);
}

} // namespace

QString KaraokePresetsFolder() {
	return cWorkingDir() + u"tdata/whitegram/karaoke_presets/"_q;
}

rpl::producer<> KaraokePresetsChanges() {
	return PresetsChanged.events();
}

void ShowKaraokeNotice(
		not_null<QWidget*> parent,
		KaraokeNotice type,
		const QString &title,
		const QString &text,
		const KaraokePreset *preset) {
	static auto Shown = QPointer<Ui::RpWidget>();
	if (const auto old = Shown.data()) {
		old->hide();
		old->deleteLater();
	}
	struct State {
		QPixmap picture;
		QString title;
		Ui::Animations::Simple shown;
		Ui::Animations::Simple mark;
		base::Timer hide;
		bool hiding = false;
	};
	const auto notice = Ui::CreateChild<Ui::RpWidget>(parent.get());
	const auto state = notice->lifetime().make_state<State>();
	Shown = notice;
	notice->setAttribute(Qt::WA_TransparentForMouseEvents);
	notice->setAccessibleName(text.isEmpty() ? title : (title + u". "_q + text));

	const auto &font = st::semiboldFont;
	const auto &small = KaraokeSmallFont();
	const auto margin = S(16);
	const auto pad = S(12);
	const auto art = preset ? QSize(S(80), S(45)) : QSize(S(32), S(32));
	const auto limit = std::max(parent->width() - 2 * (margin + pad) - art.width() - 2 * pad, S(60));
	state->title = font->elided(title, std::min(limit, S(420)));
	const auto width = std::max(font->width(state->title), small->width(text));
	const auto plate = QSize(
		pad + art.width() + pad + width + 2 * pad,
		art.height() + 2 * pad);
	notice->resize(plate.width() + 2 * margin, plate.height() + 2 * margin);
	if (preset) {
		const auto ratio = style::DevicePixelRatio();
		state->picture = QPixmap(art * ratio);
		state->picture.setDevicePixelRatio(ratio);
		state->picture.fill(Qt::transparent);
		auto p = QPainter(&state->picture);
		auto hq = PainterHighQualityEnabler(p);
		PaintKaraokePreview(p, preset->style, QRectF(QPointF(), QSizeF(art)), S(8));
	}
	notice->paintOn([=](QPainter &p) {
		auto hq = PainterHighQualityEnabler(p);
		const auto shown = state->shown.value(state->hiding ? 0. : 1.);
		const auto mark = state->mark.value(1.);
		const auto rect = QRectF(QPointF(margin, margin), QSizeF(plate));
		const auto scale = 0.9 + 0.1 * shown;
		p.setOpacity(std::clamp(shown, 0., 1.));
		p.translate(rect.center());
		p.scale(scale, scale);
		p.translate(-rect.center());
		PaintKaraokeCard(p, rect, true);

		const auto image = QRectF(rect.topLeft() + QPointF(pad, pad), QSizeF(art));
		if (!state->picture.isNull()) {
			p.drawPixmap(image.topLeft(), state->picture);
		}
		const auto done = (type == KaraokeNotice::Done);
		const auto color = done ? DoneColor() : QColor(240, 104, 104);
		const auto radius = double(state->picture.isNull() ? S(14) : S(10));
		const auto center = state->picture.isNull()
			? image.center()
			: (image.bottomRight() - QPointF(S(3), S(3)));
		const auto grown = anim::easeOutBack(1., Phase(mark, 0., 0.5));
		const auto wave = Phase(mark, 0.25, 1.);
		const auto opacity = p.opacity();
		if (wave > 0. && wave < 1.) {
			p.setOpacity(opacity * 0.6 * (1. - wave));
			p.setPen(QPen(color, S(2)));
			p.setBrush(Qt::NoBrush);
			p.drawEllipse(center, radius * (1. + 0.7 * wave), radius * (1. + 0.7 * wave));
			p.setOpacity(opacity);
		}
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawEllipse(center, radius * grown, radius * grown);
		const auto drawn = Phase(mark, 0.35, 1.);
		if (done) {
			PaintTick(p, center, radius * 0.45, QColor(16, 32, 22), radius * 0.2, drawn);
		} else if (drawn > 0.) {
			PaintCross(p, center, radius * 0.36 * drawn, QColor(48, 12, 12), radius * 0.2);
		}

		const auto left = image.right() + pad;
		const auto lines = text.isEmpty() ? font->height : (font->height + S(3) + small->height);
		const auto top = rect.center().y() - lines / 2.;
		p.setPen(KaraokeFg());
		p.setFont(font);
		p.drawText(QRectF(left, top, width + pad, font->height), Qt::AlignLeft | Qt::AlignVCenter, state->title);
		if (!text.isEmpty()) {
			p.setPen(KaraokeSubFg());
			p.setFont(small);
			p.drawText(QRectF(left, top + font->height + S(3), width + pad, small->height), Qt::AlignLeft | Qt::AlignVCenter, text);
		}
	});
	const auto place = [=] {
		const auto shown = state->shown.value(state->hiding ? 0. : 1.);
		const auto top = S(kTopHeight + 2 * kGap) - margin;
		notice->move(
			(parent->width() - notice->width()) / 2,
			top - int(base::SafeRound((1. - shown) * S(26))));
		notice->update();
	};
	state->hide.setCallback([=] {
		state->hiding = true;
		state->shown.start([=] {
			place();
			if (!state->shown.animating()) {
				notice->deleteLater();
			}
		}, 1., 0., kNoticeHideMs, anim::easeInCubic);
	});
	state->hide.callOnce(kNoticeStayMs);
	state->shown.start(place, 0., 1., kNoticeShowMs, anim::easeOutBack);
	state->mark.start([=] { notice->update(); }, 0., 1., kNoticeMarkMs, anim::linear);
	place();
	notice->show();
	notice->raise();
}

void ImportKaraokePreset(
		not_null<QWidget*> parent,
		Fn<void(KaraokePresetFile)> done) {
	FileDialog::GetOpenPath(
		parent.get(),
		Utf("Импорт пресета караоке"),
		Utf("Пресет караоке (*.json)"),
		crl::guard(parent, [=](FileDialog::OpenResult &&result) {
			if (result.paths.isEmpty()) {
				return;
			}
			auto error = QString();
			auto preset = LoadKaraokePreset(result.paths.front(), &error);
			if (!preset) {
				ShowKaraokeNotice(parent, KaraokeNotice::Failed, error);
				return;
			}
			const auto path = SaveKaraokePreset(KaraokePresetsFolder(), *preset);
			if (path.isEmpty()) {
				ShowKaraokeNotice(parent, KaraokeNotice::Failed, Utf("Не удалось записать пресет"));
				return;
			}
			done({ path, std::move(*preset) });
			PresetsChanged.fire({});
		}));
}

void ExportKaraokePreset(not_null<QWidget*> parent, const KaraokePreset &preset) {
	auto name = preset.name;
	name.replace(QRegularExpression(u"[\\\\/:*?\"<>|]"_q), u"_"_q);
	FileDialog::GetWritePath(
		parent.get(),
		Utf("Экспорт пресета караоке"),
		Utf("Пресет караоке (*.json)"),
		name + u".json"_q,
		crl::guard(parent, [=](QString &&path) {
			if (path.isEmpty()) {
				return;
			}
			if (SaveKaraokePreset(QString(), preset, path).isEmpty()) {
				ShowKaraokeNotice(parent, KaraokeNotice::Failed, Utf("Не удалось записать файл"));
			} else {
				ShowKaraokeNotice(parent, KaraokeNotice::Done, preset.name, Utf("Сохранён в файл"), &preset);
			}
		}));
}

void PaintKaraokePreview(
		QPainter &p,
		const KaraokeStyle &look,
		const QRectF &rect,
		double radius) {
	const auto paper = (look.theme == kKaraokePaperTheme);
	const auto white = [=](int alpha) {
		return paper ? QColor(16, 16, 18, alpha) : QColor(255, 255, 255, alpha);
	};
	const auto back = paper
		? QColor(236, 235, 234)
		: (look.theme == 3)
		? look.color
		: QColor(92, 94, 108);
	auto gradient = QLinearGradient(rect.topLeft(), rect.bottomRight());
	const auto faded = [&](QColor color) {
		return QColor::fromHsv(
			std::max(color.hue(), 0),
			std::min(color.saturation() * look.saturation / 100, 255),
			color.value());
	};
	gradient.setColorAt(0., faded(back.lighter(120)));
	gradient.setColorAt(1., faded(back.darker(paper ? 115 : 220)));
	p.save();
	p.setPen(Qt::NoPen);
	p.setBrush(gradient);
	p.drawRoundedRect(rect, radius, radius);
	p.setBrush(QColor(0, 0, 0, look.dim * 255 / 100));
	p.drawRoundedRect(rect, radius, radius);

	// A part stands at its own place, or where the automatic 1920x1080 layout puts it.
	const auto place = [&](KaraokeElement element, QRectF automatic) {
		const auto &own = ElementLook(look, element).rect;
		const auto part = own.isEmpty()
			? QRectF(
				automatic.x() / 1920.,
				automatic.y() / 1080.,
				automatic.width() / 1920.,
				automatic.height() / 1080.)
			: own;
		return QRectF(
			rect.x() + part.x() * rect.width(),
			rect.y() + part.y() * rect.height(),
			part.width() * rect.width(),
			part.height() * rect.height());
	};
	const auto block = [&](KaraokeElement element, QRectF automatic, int alpha) {
		if (ElementShown(look, element) && !automatic.isEmpty()) {
			const auto box = place(element, automatic);
			const auto round = std::min(radius / 3., box.height() / 2.);
			p.setBrush(white(alpha * ElementLook(look, element).opacity / 100));
			p.drawRoundedRect(box, round, round);
		}
	};
	const auto cards = KaraokeCardPlaces(look);
	for (auto i = 0; i != int(cards.size()); ++i) {
		block(KaraokeElement(i), cards[i], i ? 50 : 90);
	}
	block(KaraokeElement::Island, QRectF(798., 18., 324., 58.), 110);
	block(KaraokeElement::StatusBar, QRectF(70., 30., 260., 22.), 60);
	block(KaraokeElement::PulseStrip, QRectF(60., 52., 470., 150.), 60);
	block(KaraokeElement::FactCard, QRectF(1430., 52., 430., 262.), 60);
	block(KaraokeElement::TrackBar, QRectF(60., 902., 660., 126.), 70);
	const auto girl = (ElementLook(look, KaraokeElement::Flower).kind == kKaraokeGirlKind);
	if (girl && ElementShown(look, KaraokeElement::Flower)) {
		const auto box = place(KaraokeElement::Flower, QRectF(1265., 340., 470., 740.));
		const auto ratio = style::DevicePixelRatio();
		auto image = KaraokeGirl(
			int(box.height() * ratio),
			look.theme != ::Whitegram::Music::kKaraokePaperTheme);
		image.setDevicePixelRatio(ratio);
		p.drawImage(QPointF(box.center().x() - image.width() / 2. / ratio, box.y()), image);
	} else if (ElementShown(look, KaraokeElement::Flower)) {
		KaraokeScene().paintFlower(
			p,
			place(KaraokeElement::Flower, QRectF(1265., 340., 470., 740.)),
			KaraokeFlower(),
			ElementLook(look, KaraokeElement::Flower).color,
			rect.height() / 1080.,
			0.);
		p.setPen(Qt::NoPen);
	}
	if (ElementShown(look, KaraokeElement::Lyrics)) {
		const auto stacked = (look.layout != 2)
			&& ranges::any_of(cards, [](const QRectF &card) {
				return !card.isEmpty();
			});
		const auto box = place(KaraokeElement::Lyrics, !stacked
			? QRectF(410., 168., 1100., 912.)
			: (look.layout == 1)
			? QRectF(100., 168., 640., 912.)
			: QRectF(895., 168., 640., 912.));
		const auto words = (look.lyricsMode == 1);
		const auto line = rect.height() * (words ? 0.1 : 0.05) * look.lyricsScale / 100.;
		const auto widths = words
			? std::vector<double>{ 0.8 }
			: std::vector<double>{ 0.7, 0.95, 0.6, 0.8 };
		auto color = look.lyricsColor.isValid() ? look.lyricsColor : white(255);
		for (auto i = 0; i != int(widths.size()); ++i) {
			const auto width = box.width() * widths[i];
			const auto y = words
				? (box.center().y() - line / 2.)
				: (box.y() + box.height() * 0.2 + i * line * 2.2);
			if (y + line > std::min(box.bottom(), rect.bottom())) {
				break;
			}
			color.setAlpha((words || i == 1) ? 240 : 90);
			p.setBrush(color);
			p.drawRoundedRect(
				QRectF(
					look.centered ? (box.center().x() - width / 2.) : box.x(),
					y,
					width,
					line),
				line / 2.,
				line / 2.);
		}
	}
	p.restore();
}

QWidget *OpenKaraokeEditorWindow(not_null<QScreen*> screen) {
	const auto closing = std::make_shared<QPointer<QWidget>>();
	const auto window = new KaraokeEditor(nullptr, [=] {
		if (const auto strong = closing->data()) {
			strong->close();
		}
	});
	*closing = window;
	window->setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
	window->setAttribute(Qt::WA_DeleteOnClose);
	window->setWindowTitle(Utf("Редактор караоке"));
	window->setGeometry(screen->geometry());
	window->show();
	window->activateWindow();
	window->setFocus();
	return window;
}

void ShowKaraokeEditor(not_null<Window::SessionController*> controller) {
	static auto Opened = QPointer<QWidget>();
	if (const auto already = Opened.data()) {
		if (already->isMinimized()) {
			already->showNormal();
		}
		already->raise();
		already->activateWindow();
		return;
	}
	const auto window = OpenKaraokeEditorWindow(controller->widget()->screen());
	Opened = window;
	controller->lifetime().make_state<base::unique_qptr<QWidget>>(window);
}

KaraokeEditor::KaraokeEditor(QWidget *parent, Fn<void()> close)
: RpWidget(parent)
, _close(std::move(close))
, _tick([=] { tick(); }) {
	setFocusPolicy(Qt::StrongFocus);
	loadPresets();
	const auto &look = ::Whitegram::Music::Style();
	auto known = _own;
	for (auto &file : BuiltinFiles()) {
		known.push_back(std::move(file));
	}
	const auto i = ranges::find_if(known, [&](const PresetFile &file) {
		return SameLook(look, file.preset.style);
	});
	_opened = (i != end(known))
		? *i
		: PresetFile{ QString(), { Utf("Мой вид"), look } };

	_stage = Ui::CreateChild<KaraokeStage>(this, &_edits);
	_stage->show();
	_library = makePanel();
	_properties = makePanel();
	setupTopBar();
	setupTabs();
	setupBottomBar();
	setupPreviewHint();

	_stage->selectedValue() | rpl::on_next([=] {
		refreshProperties();
	}, lifetime());
	KaraokeLive<int>([](const Style &look) {
		auto result = 0;
		for (auto i = 0; i != kKaraokeElementCount; ++i) {
			result |= ElementShown(look, Part(i)) ? (1 << i) : 0;
		}
		return result;
	}) | rpl::on_next([=] {
		if (_tab == Tab::Layers) {
			refreshLibrary(true);
		}
	}, lifetime());
	KaraokePresetsChanges() | rpl::on_next([=] {
		loadPresets();
		if (_tab == Tab::Presets) {
			refreshLibrary(true);
		}
	}, lifetime());
	refreshLibrary(false);
	_tick.callEach(kTickMs);
}

void KaraokeEditor::loadPresets() {
	_own = LoadKaraokePresets(KaraokePresetsFolder());
}

bool KaraokeEditor::changed() const {
	return !SameLook(::Whitegram::Music::Style(), _opened.preset.style);
}

void KaraokeEditor::openPreset(const PresetFile &file) {
	_opened = file;
	_name->setText(file.preset.name);
	_edits.commit([&](Style &look) {
		look = AppliedKaraokePreset(look, file.preset.style);
	});
	refreshSave();
}

bool KaraokeEditor::canSave() const {
	const auto name = _name->getLastText().simplified();
	if (name.isEmpty()) {
		return false;
	} else if (changed() || name != _opened.preset.name) {
		return true;
	}
	return _opened.path.isEmpty()
		&& !ranges::any_of(BuiltinFiles(), [&](const PresetFile &file) {
			return (file.preset.name == name);
		});
}

void KaraokeEditor::refreshSave() {
	_canSave = canSave();
	if (_canSave.current()) {
		_savedAnimation.stop();
	}
	// The button stays bright until its tick is drawn.
	_save->setDisabled(!_canSave.current() && !_savedAnimation.animating());
	_save->setOn(_canSave.current());
	_save->update();
	_reset->setDisabled(!changed());
	_top->update();
}

void KaraokeEditor::save(bool asNew) {
	auto name = _name->getLastText().simplified();
	if (name.isEmpty()) {
		_name->showError();
		ShowKaraokeNotice(this, KaraokeNotice::Failed, Utf("Введите название пресета"));
		return;
	} else if (!canSave()) {
		return;
	}
	const auto path = asNew ? QString() : _opened.path;
	const auto taken = [&](const QString &name) {
		const auto same = [&](const PresetFile &file) {
			return (file.preset.name == name);
		};
		return ranges::any_of(_own, same) || ranges::any_of(BuiltinFiles(), same);
	};
	if (path.isEmpty()) {
		const auto base = name;
		for (auto i = 2; taken(name); ++i) {
			name = base + ' ' + QString::number(i);
		}
	}
	const auto preset = KaraokePreset{ name, ::Whitegram::Music::Style() };
	const auto saved = SaveKaraokePreset(KaraokePresetsFolder(), preset, path);
	if (saved.isEmpty()) {
		ShowKaraokeNotice(this, KaraokeNotice::Failed, Utf("Не удалось записать пресет"));
		return;
	}
	_opened = { saved, preset };
	_name->setText(name);
	_savedAnimation.start([=] {
		if (_savedAnimation.animating()) {
			_save->update();
		} else {
			refreshSave();
		}
	}, 0., 1., kSavedMs, anim::linear);
	PresetsChanged.fire({});
	refreshSave();
	setFocus();
	ShowKaraokeNotice(
		this,
		KaraokeNotice::Done,
		name,
		path.isEmpty() ? Utf("Новый пресет сохранён") : Utf("Изменения сохранены"),
		&preset);
}

KaraokeEditor::Panel KaraokeEditor::makePanel() {
	const auto card = Ui::CreateChild<Ui::RpWidget>(this);
	card->paintOn([=](QPainter &p) {
		PaintKaraokeCard(p, card->rect());
	});
	const auto scroll = Ui::CreateChild<Ui::ScrollArea>(card, KaraokeScrollStyle());
	scroll->show();
	card->show();
	return { card, scroll };
}

void KaraokeEditor::fillPanel(
		const Panel &panel,
		Fn<void(not_null<Ui::VerticalLayout*>)> fill,
		bool keepScroll) {
	const auto scroll = panel.scroll;
	const auto top = keepScroll ? scroll->scrollTop() : 0;
	const auto was = (!keepScroll && scroll->isVisible())
		? Ui::GrabWidget(scroll)
		: QPixmap();
	auto content = object_ptr<Ui::VerticalLayout>(scroll);
	const auto raw = content.data();
	fill(raw);
	raw->add(object_ptr<Ui::FixedHeightWidget>(raw, S(kGap)));
	raw->resizeToWidth(scroll->width());
	scroll->setOwnedWidget(std::move(content));
	raw->show();
	scroll->scrollToY(top);
	if (!was.isNull()) {
		FadeFrom(panel.card, scroll->geometry(), was);
	}
}

void KaraokeEditor::refreshLibrary(bool keepScroll) {
	// WHY: rebuilt from clicks on its own rows, which must outlive their handlers.
	InvokeQueued(this, [=] {
		fillPanel(_library, [=](not_null<Ui::VerticalLayout*> container) {
			switch (_tab) {
			case Tab::Layers: fillLayers(container); break;
			case Tab::Effects: fillEffects(container); break;
			case Tab::Presets: fillPresets(container); break;
			}
		}, keepScroll);
	});
}

void KaraokeEditor::refreshProperties() {
	const auto part = _stage->selected();
	fillPanel(_properties, [=](not_null<Ui::VerticalLayout*> container) {
		if (part) {
			fillPart(container, *part);
		} else {
			fillBackground(container);
		}
	}, false);
}

void KaraokeEditor::tick() {
	const auto part = _stage->selected();
	_place = part ? _stage->place(*part) : QRectF();
	if (_stage->playing()) {
		_bottom->update();
	}
}

void KaraokeEditor::setupTopBar() {
	_top = Ui::CreateChild<Ui::RpWidget>(this);
	_top->show();
	_name = Ui::CreateChild<Ui::InputField>(
		_top,
		KaraokeFieldStyle(),
		rpl::single(Utf("Название пресета")),
		_opened.preset.name);
	_name->setMaxLength(kNameLimit);
	_name->setAccessibleName(Utf("Название пресета"));
	const auto leave = [=] { setFocus(); };
	_name->submits() | rpl::on_next(leave, _name->lifetime());
	_name->cancelled() | rpl::on_next(leave, _name->lifetime());
	_top->paintOn([=](QPainter &p) {
		PaintKaraokeCard(p, _top->rect());
		auto hq = PainterHighQualityEnabler(p);
		const auto plate = QRectF(_name->geometry()).adjusted(0.5, -1.5, -0.5, 1.5);
		p.setPen(Qt::NoPen);
		p.setBrush(KaraokeFieldBg());
		p.drawRoundedRect(plate, S(10), S(10));
		if (changed()) {
			const auto x = plate.right() + S(14);
			const auto size = double(S(7));
			p.setPen(Qt::NoPen);
			p.setBrush(KaraokeAccent());
			p.drawEllipse(QRectF(x, (_top->height() - size) / 2., size, size));
			p.setPen(KaraokeSubFg());
			p.setFont(st::normalFont);
			p.drawText(
				QRectF(x + size + S(7), 0., S(140), _top->height()),
				Qt::AlignLeft | Qt::AlignVCenter,
				Utf("есть правки"));
		}
	});

	const auto icon = [&](
			const QString &name,
			Fn<void(QPainter&, QRectF, QColor)> paint,
			Fn<void()> callback) {
		const auto button = Ui::CreateChild<PaintedButton>(_top, name, [=](
				QPainter &p,
				const PaintedButton::Look &look) {
			auto bg = KaraokeFieldBgOver();
			bg.setAlphaF(bg.alphaF() * look.over);
			p.setPen(Qt::NoPen);
			p.setBrush(bg);
			p.drawRoundedRect(look.rect, S(10), S(10));
			paint(p, look.rect, anim::color(
				KaraokeSubFg(),
				KaraokeFg(),
				look.over));
		});
		button->setToolTip(name);
		button->setClickedCallback(std::move(callback));
		button->resize(S(38), S(38));
		return button;
	};
	const auto text = [&](
			const QString &text,
			Fn<void()> callback) {
		const auto button = Ui::CreateChild<PaintedButton>(_top, text, [=](
				QPainter &p,
				const PaintedButton::Look &look) {
			p.setPen(Qt::NoPen);
			p.setBrush(anim::color(KaraokeFieldBg(), KaraokeFieldBgOver(), look.over));
			p.drawRoundedRect(look.rect, S(10), S(10));
			p.setPen(KaraokeFg());
			p.setFont(st::semiboldFont);
			p.drawText(look.rect, Qt::AlignCenter, text);
		});
		button->setClickedCallback(std::move(callback));
		button->resize(st::semiboldFont->width(text) + S(36), S(38));
		return button;
	};
	const auto themed = [](const style::icon &icon) {
		return [&icon](QPainter &p, QRectF rect, QColor color) {
			icon.paintInCenter(p, rect, color);
		};
	};
	const auto undo = icon(
		Utf("Отменить (Ctrl+Z)"),
		themed(st::ivEditorToolbarUndoIcon),
		[=] { _edits.undo(); });
	const auto redo = icon(
		Utf("Повторить (Ctrl+Y)"),
		themed(st::ivEditorToolbarRedoIcon),
		[=] { _edits.redo(); });
	const auto close = icon(
		Utf("Закрыть редактор"),
		[](QPainter &p, QRectF rect, QColor color) {
			PaintCross(p, rect.center(), S(6), color, S(2) * 0.8);
		},
		[=] { _close(); });
	_reset = text(Utf("Сбросить"), [=] {
		_edits.commit([=](Style &look) {
			look = AppliedKaraokePreset(look, _opened.preset.style);
		});
	});
	_reset->setToolTip(Utf("Вернуть пресет таким, каким он сохранён"));
	const auto preview = text(Utf("Просмотр"), [=] { setPreview(true); });
	preview->setToolTip(Utf("Во весь экран без панелей (F11)"));
	_save = Ui::CreateChild<PaintedButton>(_top, Utf("Сохранить"), [=](
			QPainter &p,
			const PaintedButton::Look &look) {
		paintSave(p, look.rect, look.over, look.on);
	});
	_save->setClickedCallback([=] { save(false); });
	_save->resize(
		st::semiboldFont->width(Utf("Сохранено")) + S(16 + 8 + 36),
		S(38));
	_save->setToolTip(Utf("Записать вид в пресет (Ctrl+S)"));
	_name->changes() | rpl::on_next([=] { refreshSave(); }, _name->lifetime());

	rpl::single(rpl::empty) | rpl::then(
		rpl::merge(StyleChanges(), _edits.historyChanges())
	) | rpl::on_next([=] {
		undo->setDisabled(!_edits.canUndo());
		redo->setDisabled(!_edits.canRedo());
		undo->update();
		redo->update();
		refreshSave();
	}, _top->lifetime());

	_top->sizeValue() | rpl::on_next([=](QSize size) {
		_name->resize(S(kLibraryWidth), S(34));
		_name->moveToLeft(S(12), (size.height() - _name->height()) / 2, size.width());
		auto right = size.width() - S(10);
		const auto place = [&](not_null<PaintedButton*> button, int skip) {
			right -= button->width();
			button->move(right, (size.height() - button->height()) / 2);
			right -= skip;
		};
		place(close, S(8));
		place(_save, S(8));
		place(preview, S(8));
		place(_reset, S(18));
		place(redo, S(2));
		place(undo, 0);
	}, _top->lifetime());
}

void KaraokeEditor::paintSave(QPainter &p, const QRectF &rect, double over, double active) {
	const auto radius = double(S(10));
	const auto opacity = p.opacity();
	const auto celebrating = _savedAnimation.animating();
	const auto time = _savedAnimation.value(1.);
	// A green drop spreads over the button, the tick is drawn on it, then all of it calms down.
	const auto spread = celebrating ? anim::easeOutCubic(1., Phase(time, 0., 0.32)) : 1.;
	const auto calm = celebrating ? Phase(time, 0.72, 1.) : 1.;
	const auto accent = anim::color(KaraokeAccent(), KaraokeAccentOver(), over);
	p.setPen(Qt::NoPen);
	p.setBrush(anim::color(KaraokeFieldBg(), accent, celebrating ? (1. - spread) : active));
	p.drawRoundedRect(rect, radius, radius);
	if (celebrating && calm < 1.) {
		auto clip = QPainterPath();
		clip.addRoundedRect(rect, radius, radius);
		p.save();
		p.setClipPath(clip);
		p.setOpacity(opacity * (1. - calm));
		p.setBrush(DoneColor());
		p.drawEllipse(rect.center(), rect.width() * 0.6 * spread, rect.width() * 0.6 * spread);
		p.restore();
	}
	const auto &font = st::semiboldFont;
	p.setFont(font);
	const auto saved = celebrating
		? Phase(time, 0.14, 0.32)
		: _name->getLastText().simplified().isEmpty()
		? 0.
		: (1. - active);
	const auto shift = double(S(8));
	const auto gone = celebrating ? Phase(time, 0.04, 0.16) : saved;
	if (gone < 1.) {
		p.setOpacity(opacity * (1. - gone));
		p.setPen(anim::color(KaraokeFg(), KaraokeOnAccent(), celebrating ? 1. : active));
		p.drawText(rect.translated(0., -shift * gone), Qt::AlignCenter, Utf("Сохранить"));
	}
	if (saved > 0.) {
		const auto text = Utf("Сохранено");
		const auto tick = double(S(16));
		const auto skip = double(S(8));
		const auto left = rect.center().x() - (tick + skip + font->width(text)) / 2.;
		const auto color = anim::color(QColor(16, 32, 22), KaraokeFg(), calm);
		const auto y = shift * (1. - saved);
		p.setOpacity(opacity * saved);
		PaintTick(
			p,
			QPointF(left + tick / 2., rect.center().y()),
			tick * 0.42,
			color,
			S(2),
			celebrating ? Phase(time, 0.2, 0.5) : 1.);
		p.setPen(color);
		p.drawText(
			QRectF(left + tick + skip, rect.y() + y, rect.width(), rect.height()),
			Qt::AlignLeft | Qt::AlignVCenter,
			text);
	}
	p.setOpacity(opacity);
}

void KaraokeEditor::setupTabs() {
	_tabs = Ui::CreateChild<Ui::RpWidget>(_library.card);
	_tabs->show();
	const auto slide = _tabs->lifetime().make_state<Ui::Animations::Simple>();
	const auto width = [=] { return _tabs->width() / 3.; };
	_tabs->paintOn([=](QPainter &p) {
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(KaraokeFieldBg());
		p.drawRoundedRect(_tabs->rect(), S(11), S(11));
		const auto skip = double(S(3));
		const auto index = slide->value(int(_tab));
		p.setBrush(KaraokeAccent());
		p.drawRoundedRect(
			QRectF(index * width(), 0., width(), _tabs->height()).adjusted(
				skip,
				skip,
				-skip,
				-skip),
			S(9),
			S(9));
	});
	const auto names = std::array{ "Готовые", "Части", "Эффекты" };
	auto buttons = std::vector<PaintedButton*>();
	for (auto i = 0; i != int(names.size()); ++i) {
		const auto name = Utf(names[i]);
		const auto button = Ui::CreateChild<PaintedButton>(_tabs, name, [=](
				QPainter &p,
				const PaintedButton::Look &look) {
			p.setPen(anim::color(
				anim::color(KaraokeSubFg(), KaraokeFg(), look.over),
				KaraokeOnAccent(),
				look.on));
			p.setFont(st::semiboldFont);
			p.drawText(look.rect, Qt::AlignCenter, name);
		});
		button->setOn(!i, anim::type::instant);
		buttons.push_back(button);
	}
	for (auto i = 0; i != int(buttons.size()); ++i) {
		buttons[i]->setClickedCallback([=] {
			if (_tab == Tab(i)) {
				return;
			}
			const auto was = slide->value(int(_tab));
			_tab = Tab(i);
			for (auto j = 0; j != int(buttons.size()); ++j) {
				buttons[j]->setOn(i == j);
			}
			slide->start(
				[=] { _tabs->update(); },
				was,
				i,
				kFadeMs,
				anim::easeOutCubic);
			refreshLibrary(false);
		});
	}
	_tabs->sizeValue() | rpl::on_next([=](QSize size) {
		for (auto i = 0; i != int(buttons.size()); ++i) {
			buttons[i]->setGeometry(
				int(i * width()),
				0,
				int(width()),
				size.height());
		}
	}, _tabs->lifetime());
}

void KaraokeEditor::setupBottomBar() {
	_bottom = Ui::CreateChild<Ui::RpWidget>(this);
	_bottom->show();
	const auto play = Ui::CreateChild<PaintedButton>(
		_bottom,
		Utf("Играть или остановить пример"),
		[=](QPainter &p, const PaintedButton::Look &look) {
			p.setPen(Qt::NoPen);
			p.setBrush(anim::color(
				KaraokeAccent(),
				KaraokeAccentOver(),
				look.over));
			p.drawEllipse(look.rect);
			p.setBrush(KaraokeOnAccent());
			const auto center = look.rect.center();
			const auto size = look.rect.width() * 0.17;
			if (look.on > 0.5) {
				const auto bar = QSizeF(size * 0.7, size * 2.);
				for (const auto shift : { -1., 1. }) {
					p.drawRoundedRect(
						QRectF(
							center.x() + shift * size * 0.62 - bar.width() / 2.,
							center.y() - size,
							bar.width(),
							bar.height()),
						size * 0.2,
						size * 0.2);
				}
			} else {
				p.setPen(RoundPen(KaraokeOnAccent(), size * 0.3));
				p.drawPolygon(QPolygonF({
					center + QPointF(-size * 0.65, -size),
					center + QPointF(size * 1.05, 0.),
					center + QPointF(-size * 0.65, size),
				}));
			}
		});
	play->setToolTip(Utf("Пробел"));
	play->setOn(true, anim::type::instant);
	play->setClickedCallback([=] {
		_stage->setPlaying(!_stage->playing());
		play->setOn(_stage->playing());
	});

	const auto timeline = Ui::CreateChild<Ui::RpWidget>(_bottom);
	timeline->show();
	timeline->setCursor(style::cur_pointer);
	timeline->paintOn([=](QPainter &p) {
		play->setOn(_stage->playing());
		auto hq = PainterHighQualityEnabler(p);
		const auto &demo = _stage->demo();
		const auto position = _stage->position();
		const auto scale = timeline->width() / double(demo.duration);
		const auto line = double(S(2));
		const auto &lines = demo.lyrics.lines;
		const auto &font = KaraokeSmallFont();
		p.setFont(font);
		auto till = std::int64_t();
		for (const auto &one : lines) {
			if (one.ms - till > kInterludeMs) {
				p.setPen(KaraokeSubFg());
				p.drawText(
					QRectF(till * scale, 0., (one.ms - till) * scale, timeline->height()),
					Qt::AlignCenter,
					Utf("проигрыш"));
			}
			till = one.endMs;
			const auto now = (position >= one.ms) && (position < one.endMs);
			const auto rect = QRectF(
				one.ms * scale + line / 2.,
				0.,
				(one.endMs - one.ms) * scale - line,
				timeline->height());
			p.setPen(Qt::NoPen);
			p.setBrush(now ? KaraokeAccent(0.28) : KaraokeFieldBg());
			p.drawRoundedRect(rect, S(7), S(7));
			const auto skip = S(8);
			const auto width = int(rect.width()) - 2 * skip;
			if (width > S(24)) {
				p.setPen(now ? KaraokeFg() : KaraokeSubFg());
				p.drawText(
					rect.adjusted(skip, 0., -skip, 0.),
					Qt::AlignLeft | Qt::AlignVCenter,
					font->elided(one.text, width));
			}
		}
		const auto x = std::clamp(position * scale, line, timeline->width() - line);
		p.setPen(RoundPen(KaraokeAccent(), line));
		p.drawLine(QPointF(x, line), QPointF(x, timeline->height() - line));
		p.setPen(Qt::NoPen);
		p.setBrush(KaraokeAccent());
		p.drawEllipse(QPointF(x, 2. * line), 2. * line, 2. * line);
	});
	timeline->events() | rpl::on_next([=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type != QEvent::MouseButtonPress && type != QEvent::MouseMove) {
			return;
		}
		const auto mouse = static_cast<QMouseEvent*>(e.get());
		if (mouse->buttons() & Qt::LeftButton) {
			const auto part = mouse->position().x() / timeline->width();
			_stage->seek(std::int64_t(part * _stage->demo().duration));
			timeline->update();
			_bottom->update();
		}
	}, timeline->lifetime());

	const auto timeWidth = st::normalFont->width(u"0:00 / 0:00"_q) + S(8);
	_bottom->paintOn([=](QPainter &p) {
		PaintKaraokeCard(p, _bottom->rect());
		p.setPen(KaraokeSubFg());
		p.setFont(st::normalFont);
		p.drawText(
			QRect(
				play->x() + play->width() + S(12),
				0,
				timeWidth,
				_bottom->height()),
			Qt::AlignLeft | Qt::AlignVCenter,
			FormatTime(_stage->position())
				+ u" / "_q
				+ FormatTime(_stage->demo().duration));
	});
	_bottom->sizeValue() | rpl::on_next([=](QSize size) {
		const auto side = S(40);
		play->setGeometry(S(16), (size.height() - side) / 2, side, side);
		const auto left = play->x() + side + S(12) + timeWidth + S(8);
		const auto height = S(38);
		timeline->setGeometry(
			left,
			(size.height() - height) / 2,
			std::max(size.width() - left - S(16), 1),
			height);
	}, _bottom->lifetime());
}

void KaraokeEditor::setupPreviewHint() {
	const auto text = Utf("Вернуться к редактору · F11");
	const auto hint = Ui::CreateChild<PaintedButton>(this, text, [=](
			QPainter &p,
			const PaintedButton::Look &look) {
		p.setOpacity(0.55 + 0.45 * look.over);
		PaintKaraokeCard(p, look.rect, true);
		p.setPen(KaraokeFg());
		p.setFont(st::normalFont);
		p.drawText(look.rect, Qt::AlignCenter, text);
	});
	hint->resize(st::normalFont->width(text) + S(36), S(36));
	hint->setClickedCallback([=] { setPreview(false); });
	hint->hide();
	_previewHint = hint;
}

void KaraokeEditor::setPreview(bool preview) {
	if (_preview == preview) {
		return;
	}
	_preview = preview;
	setFocus();
	_previewAnimation.start(
		[=] { updateLayout(); },
		preview ? 0. : 1.,
		preview ? 1. : 0.,
		kPreviewMs,
		preview ? anim::easeInCubic : anim::easeOutCubic);
	updateLayout();
}

void KaraokeEditor::validateBackdrop() {
	const auto ratio = style::DevicePixelRatio();
	if (_backdrop.size() == size() * ratio) {
		return;
	}
	// Neutral graphite: the only colours on the screen are those of the look being edited.
	_backdrop = QImage(size() * ratio, QImage::Format_RGB32);
	{
		auto p = QPainter(&_backdrop);
		auto gradient = QLinearGradient(0., 0., 0., _backdrop.height());
		gradient.setColorAt(0., QColor(32, 32, 35));
		gradient.setColorAt(1., QColor(15, 15, 17));
		p.fillRect(_backdrop.rect(), gradient);
	}
	_stage->setBackdrop(_backdrop);
}

void KaraokeEditor::resizeEvent(QResizeEvent *e) {
	updateLayout();
}

void KaraokeEditor::updateLayout() {
	validateBackdrop();
	const auto away = _previewAnimation.value(_preview ? 1. : 0.);
	const auto whole = (away >= 1.);
	const auto gap = S(kGap);
	const auto top = S(kTopHeight);
	const auto bottom = S(kBottomHeight);
	const auto library = S(kLibraryWidth);
	const auto properties = S(kPropertiesWidth);
	const auto shift = [&](int distance) {
		return int(base::SafeRound((distance + 2 * gap) * away));
	};
	const auto left = gap + library;
	const auto right = width() - gap - properties;
	const auto middleTop = top + 2 * gap;
	const auto middle = height() - middleTop - bottom - 2 * gap;
	_top->setGeometry(gap, gap - shift(top), width() - 2 * gap, top);
	_library.card->setGeometry(gap - shift(library), middleTop, library, middle);
	_properties.card->setGeometry(right + shift(properties), middleTop, properties, middle);
	_stage->setWhole(whole);
	_stage->setGeometry(whole
		? rect()
		: QRect(left, top + gap, std::max(right - left, 1), middle + 2 * gap));
	_bottom->setGeometry(gap, height() - gap - bottom + shift(bottom), width() - 2 * gap, bottom);
	_tabs->setGeometry(gap, gap, library - 2 * gap, S(36));
	for (const auto widget : { _top, _library.card, _properties.card, _bottom }) {
		widget->setVisible(!whole);
	}
	_previewHint->move((width() - _previewHint->width()) / 2, height() - _previewHint->height() - gap);
	_previewHint->setVisible(whole);
	_previewHint->raise();

	const auto place = [](const Panel &panel, int top) {
		const auto skip = S(8);
		const auto geometry = QRect(
			0,
			top,
			panel.card->width(),
			std::max(panel.card->height() - top - skip, 1));
		if (panel.scroll->geometry() == geometry) {
			return;
		}
		panel.scroll->setGeometry(geometry);
		if (const auto inner = static_cast<Ui::RpWidget*>(panel.scroll->widget())) {
			inner->resizeToWidth(panel.card->width());
		}
	};
	place(_library, _tabs->y() + _tabs->height() + S(6));
	place(_properties, S(8));
}

void KaraokeEditor::paintEvent(QPaintEvent *e) {
	QPainter(this).drawImage(rect(), _backdrop);
}

void KaraokeEditor::keyPressEvent(QKeyEvent *e) {
	if (_stage->handleKey(e)) {
		_bottom->update();
	} else if (e->key() == Qt::Key_F11) {
		setPreview(!_preview);
	} else if (_preview && e->key() == Qt::Key_Escape) {
		setPreview(false);
	} else if (e->key() == Qt::Key_Escape) {
		_close();
	} else if (e->matches(QKeySequence::Save)) {
		save(false);
	} else {
		e->ignore();
	}
}

void KaraokeEditor::addLayer(not_null<Ui::VerticalLayout*> container, Part part) {
	const auto name = KaraokePartName(part);
	const auto shown = ElementShown(::Whitegram::Music::Style(), part);
	const auto row = container->add(object_ptr<PaintedButton>(
		container,
		name,
		[=](QPainter &p, const PaintedButton::Look &look) {
			const auto skip = double(S(8));
			const auto inner = look.rect.adjusted(skip, S(1), -skip, -S(1));
			PaintHover(p, inner, look.over * (1. - look.on), S(11));
			if (look.on > 0.) {
				p.setPen(Qt::NoPen);
				p.setBrush(KaraokeAccent(0.18 * look.on));
				p.drawRoundedRect(inner, S(11), S(11));
			}
			const auto side = double(S(28));
			const auto tile = QRectF(
				inner.x() + S(8),
				look.rect.center().y() - side / 2.,
				side,
				side);
			const auto &icon = IconFor(part);
			p.setOpacity(shown ? 1. : 0.55);
			PaintKaraokeIcon(p, tile, icon);
			p.setPen(KaraokeFg());
			p.setFont(st::normalFont);
			const auto left = tile.right() + S(11);
			const auto width = int(inner.right() - S(38) - left);
			p.drawText(
				QRectF(left, 0., width, look.rect.height()),
				Qt::AlignLeft | Qt::AlignVCenter,
				st::normalFont->elided(name, width));
		}));
	row->resize(row->width(), S(44));
	row->setClickedCallback([=] {
		if (!shown) {
			_edits.commit([=](Style &look) {
				SetKaraokePartShown(look, part, true);
			});
		}
		_stage->select(part);
		setFocus();
	});
	_stage->selectedValue() | rpl::on_next([=](std::optional<Part> selected) {
		row->setOn(selected == part);
	}, row->lifetime());

	const auto toggle = Ui::CreateChild<PaintedButton>(
		row,
		(shown ? Utf("Скрыть: ") : Utf("Добавить: ")) + name,
		[=](QPainter &p, const PaintedButton::Look &look) {
			const auto color = anim::color(
				KaraokeSubFg(),
				KaraokeFg(),
				look.over);
			const auto center = look.rect.center();
			if (shown) {
				PaintEye(p, center, S(18), color, 1. - look.over);
			} else {
				const auto half = double(S(6));
				p.setPen(RoundPen(color, S(2)));
				p.drawLine(center - QPointF(half, 0.), center + QPointF(half, 0.));
				p.drawLine(center - QPointF(0., half), center + QPointF(0., half));
			}
		});
	toggle->setToolTip(shown ? Utf("Скрыть") : Utf("Добавить на экран"));
	toggle->setClickedCallback([=] {
		_edits.commit([=](Style &look) {
			SetKaraokePartShown(look, part, !shown);
		});
		if (!shown) {
			_stage->select(part);
		} else if (_stage->selected() == part) {
			_stage->select(std::nullopt);
		}
	});
	row->sizeValue() | rpl::on_next([=](QSize size) {
		const auto width = S(40);
		toggle->setGeometry(size.width() - width - S(10), 0, width, size.height());
	}, toggle->lifetime());
}

void KaraokeEditor::fillLayers(not_null<Ui::VerticalLayout*> container) {
	const auto &look = ::Whitegram::Music::Style();
	auto form = KaraokeForm(container, &_edits, &_menu);
	const auto add = [&](bool shown) {
		for (auto i = 0; i != kKaraokeElementCount; ++i) {
			if (ElementShown(look, Part(i)) == shown) {
				addLayer(container, Part(i));
			}
		}
	};
	form.title(Utf("На экране"));
	add(true);

	const auto name = Utf("Фон и стекло");
	const auto background = container->add(object_ptr<PaintedButton>(
		container,
		name,
		[=](QPainter &p, const PaintedButton::Look &look) {
			const auto skip = double(S(8));
			const auto inner = look.rect.adjusted(skip, S(1), -skip, -S(1));
			PaintHover(p, inner, look.over * (1. - look.on), S(11));
			p.setPen(Qt::NoPen);
			p.setBrush(KaraokeAccent(0.18 * look.on));
			p.drawRoundedRect(inner, S(11), S(11));
			const auto side = double(S(28));
			const auto tile = QRectF(
				inner.x() + S(8),
				look.rect.center().y() - side / 2.,
				side,
				side);
			const auto &icon = BackgroundIcon();
			PaintKaraokeIcon(p, tile, icon);
			p.setPen(KaraokeFg());
			p.setFont(st::normalFont);
			p.drawText(
				QRectF(tile.right() + S(11), 0., inner.width(), look.rect.height()),
				Qt::AlignLeft | Qt::AlignVCenter,
				name);
		}));
	background->resize(background->width(), S(44));
	background->setClickedCallback([=] { _stage->select(std::nullopt); });
	_stage->selectedValue() | rpl::on_next([=](std::optional<Part> selected) {
		background->setOn(!selected);
	}, background->lifetime());

	if (ranges::any_of(ranges::views::ints(0, kKaraokeElementCount), [&](int i) {
		return !ElementShown(look, Part(i));
	})) {
		form.title(Utf("Добавить"));
		add(false);
	}
	form.hint(Utf(
		"Щёлкните по части на экране и тяните. Колесо или углы меняют "
		"размер, стрелки двигают на точку, Delete прячет, Ctrl отключает "
		"прилипание."));
}

void KaraokeEditor::fillEffects(not_null<Ui::VerticalLayout*> container) {
	auto form = KaraokeForm(container, &_edits, &_menu);
	form.title(Utf("Фон и слова"));
	for (const auto &info : kEffects) {
		const auto effect = info.effect;
		if (effect == KaraokeEffect::Petals) {
			form.title(Utf("На весь экран"));
		}
		const auto shown = [=](const Style &look) {
			return EffectShown(look, effect);
		};
		form.toggle(Utf(info.name), shown, [=](Style &look, bool value) {
			SetEffectShown(look, effect, value);
		});
		const auto wrap = container->add(
			object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
				container,
				object_ptr<Ui::VerticalLayout>(container)));
		KaraokeForm(wrap->entity(), &_edits, &_menu).slider(
			QString(),
			10,
			10,
			info.max / 10,
			u"%"_q,
			[=](const Style &look) {
				return look.effects[int(effect)].strength;
			},
			[=](Style &look, int value) {
				look.effects[int(effect)].strength = value;
			});
		wrap->toggle(shown(::Whitegram::Music::Style()), anim::type::instant);
		KaraokeLive<bool>(shown) | rpl::on_next([=](bool value) {
			wrap->toggle(value, anim::type::normal);
		}, wrap->lifetime());
	}
	container->add(object_ptr<Ui::FixedHeightWidget>(container, S(8)));
	form.edit(Utf("Сбросить эффекты"), [](Style &look) {
		const auto designed = Style();
		look.effects = designed.effects;
		for (const auto &info : kEffects) {
			SetEffectShown(look, info.effect, EffectOn(designed, info.effect));
		}
	}, true);
}

void KaraokeEditor::addPresets(
		not_null<Ui::VerticalLayout*> container,
		const std::vector<PresetFile> &presets) {
	const auto grid = container->add(
		object_ptr<KaraokeRow>(container),
		style::margins(S(16), S(4), S(16), S(8)));
	auto cards = std::vector<PaintedButton*>();
	for (const auto &file : presets) {
		const auto &name = file.preset.name;
		const auto card = Ui::CreateChild<PaintedButton>(grid, name, [=](
				QPainter &p,
				const PaintedButton::Look &look) {
			const auto line = double(S(2));
			const auto width = look.rect.width() - 2. * line;
			const auto art = QRectF(line, line, width, width * 9. / 16.);
			PaintKaraokePreview(p, file.preset.style, art, S(9));
			p.setBrush(Qt::NoBrush);
			if (look.on > 0.) {
				p.setPen(QPen(KaraokeAccent(look.on), line));
				p.drawRoundedRect(art, S(9), S(9));
			} else if (look.over > 0.) {
				p.setPen(QPen(KaraokeAccent(0.5 * look.over), line));
				p.drawRoundedRect(art, S(9), S(9));
			}
			p.setPen(anim::color(KaraokeSubFg(), KaraokeFg(), look.on));
			p.setFont(KaraokeSmallFont());
			p.drawText(
				QRectF(line, art.bottom() + S(6), width, S(18)),
				Qt::AlignLeft | Qt::AlignVCenter,
				KaraokeSmallFont()->elided(name, int(width)));
		});
		card->setToolTip(name);
		card->setClickedCallback([=] { openPreset(file); });
		KaraokeLive<bool>([=](const Style &look) {
			return SameLook(look, file.preset.style);
		}) | rpl::on_next([=](bool current) {
			card->setOn(current);
		}, card->lifetime());
		if (!file.path.isEmpty()) {
			const auto more = Ui::CreateChild<PaintedButton>(
				card,
				Utf("Действия с пресетом ") + name,
				[=](QPainter &p, const PaintedButton::Look &look) {
					p.setPen(Qt::NoPen);
					p.setBrush(QColor(0, 0, 0, 110 + int(90 * look.over)));
					p.drawEllipse(look.rect);
					p.setBrush(QColor(255, 255, 255));
					const auto dot = look.rect.width() * 0.06;
					for (const auto shift : { -1., 0., 1. }) {
						p.drawEllipse(
							look.rect.center() + QPointF(shift * dot * 3.6, 0.),
							dot,
							dot);
					}
				});
			more->setClickedCallback([=] { showPresetMenu(file); });
			card->sizeValue() | rpl::on_next([=](QSize size) {
				const auto side = S(24);
				more->setGeometry(size.width() - side - S(7), S(7), side, side);
			}, more->lifetime());
		}
		cards.push_back(card);
	}
	grid->setLayout([=](int width) {
		const auto skip = S(8);
		const auto each = (width - skip) / 2;
		const auto height = each * 9 / 16 + S(30);
		for (auto i = 0; i != int(cards.size()); ++i) {
			cards[i]->setGeometry(
				(i % 2) * (each + skip),
				(i / 2) * (height + skip),
				each,
				height);
		}
		const auto rows = (int(cards.size()) + 1) / 2;
		return std::max(rows * (height + skip) - skip, 0);
	});
}

void KaraokeEditor::fillPresets(not_null<Ui::VerticalLayout*> container) {
	auto form = KaraokeForm(container, &_edits, &_menu);
	form.title(Utf("Выберите вид"));
	addPresets(container, BuiltinFiles());
	form.title(Utf("Мои"));
	if (_own.empty()) {
		form.hint(Utf(
			"Здесь появятся ваши пресеты. Измените вид, дайте ему название "
			"сверху и нажмите «Сохранить»."));
	} else {
		addPresets(container, _own);
	}
	form.button(Utf("Сохранить как новый"), [=] { save(true); }, _canSave.value());
	form.button(Utf("Импорт из файла…"), [=] {
		ImportKaraokePreset(this, crl::guard(this, [=](PresetFile file) {
			openPreset(file);
			ShowKaraokeNotice(
				this,
				KaraokeNotice::Done,
				file.preset.name,
				Utf("Пресет добавлен"),
				&file.preset);
		}));
	});
}

void KaraokeEditor::showPresetMenu(const PresetFile &file) {
	_menu = base::make_unique_q<Ui::PopupMenu>(this, st::popupMenuWithIcons);
	_menu->addAction(Utf("Переименовать"), [=] {
		openPreset(file);
		_name->setFocusFast();
		_name->selectAll();
	}, &st::menuIconEdit);
	_menu->addAction(Utf("Экспорт в файл…"), [=] {
		ExportKaraokePreset(this, file.preset);
	}, &st::menuIconExport);
	auto confirm = std::make_unique<Ui::PopupMenu>(this, st::popupMenuWithIcons);
	confirm->addAction(Utf("Удалить «") + file.preset.name + Utf("»"), [=] {
		if (!QFile::remove(file.path)) {
			ShowKaraokeNotice(this, KaraokeNotice::Failed, Utf("Не удалось удалить файл пресета"));
			return;
		}
		if (_opened.path == file.path) {
			_opened.path = QString();
			refreshSave();
		}
		PresetsChanged.fire({});
		ShowKaraokeNotice(
			this,
			KaraokeNotice::Done,
			file.preset.name,
			Utf("Пресет удалён"));
	}, &st::menuIconDelete);
	_menu->addAction(Utf("Удалить"), std::move(confirm), &st::menuIconDelete);
	_menu->popup(QCursor::pos());
}

void KaraokeEditor::fillBackground(not_null<Ui::VerticalLayout*> container) {
	auto form = KaraokeForm(container, &_edits, &_menu);
	const auto number = [&](
			const char *text,
			int from,
			int step,
			int steps,
			const QString &suffix,
			int Style::*field) {
		form.slider(
			Utf(text),
			from,
			step,
			steps,
			suffix,
			[=](const Style &look) { return look.*field; },
			[=](Style &look, int value) { look.*field = value; });
	};
	const auto flag = [&](const char *text, bool Style::*field) {
		form.toggle(
			Utf(text),
			[=](const Style &look) { return look.*field; },
			[=](Style &look, bool value) { look.*field = value; });
	};
	AddHeader(container, BackgroundIcon(), Utf("Фон и стекло"));
	form.title(Utf("Цвета"));
	form.chips({
		Utf("Обложка и текст"),
		Utf("Обложка"),
		Utf("Настроение"),
		Utf("Свой цвет"),
		Utf("Белый экран"),
	}, 2, [](const Style &look) {
		return look.theme;
	}, [](Style &look, int value) {
		look.theme = value;
	});
	form.colors({
		QColor(110, 80, 220),
		QColor(60, 110, 235),
		QColor(40, 180, 170),
		QColor(70, 190, 100),
		QColor(235, 190, 50),
		QColor(240, 130, 50),
		QColor(225, 55, 70),
		QColor(240, 100, 170),
		QColor(120, 120, 130),
		QColor(30, 30, 36),
	}, [](const Style &look) {
		return (look.theme == 3) ? look.color : QColor();
	}, [](Style &look, QColor value) {
		look.color = value;
		look.theme = 3;
	});
	number("Затемнение", 0, 5, 17, u"%"_q, &Style::dim);
	number("Насыщенность", 0, 10, 17, u"%"_q, &Style::saturation);
	form.title(Utf("Карточки"));
	form.chips({
		Utf("Слева"),
		Utf("Справа"),
		Utf("Без них"),
	}, 3, [](const Style &look) {
		return look.layout;
	}, [](Style &look, int value) {
		look.layout = value;
	});
	form.title(Utf("Жидкое стекло"));
	flag("Преломление по краям", &Style::refraction);
	flag("Светящаяся кромка", &Style::rim);
	number("Плотность", 0, 2, 21, u"%"_q, &Style::glassTint);
	number("Размытие", 0, 1, 13, QString(), &Style::glassBlur);
	number("Скругление", 8, 2, 21, QString(), &Style::glassRadius);
	form.title(Utf("Чем рисовать"));
	form.chips({
		Utf("Авто"),
		Utf("Видеокарта"),
		Utf("Процессор"),
	}, 3, [](const Style &look) {
		return look.render;
	}, [](Style &look, int value) {
		look.render = value;
	});
}

void KaraokeEditor::addPlace(not_null<Ui::VerticalLayout*> container, Part part) {
	const auto free = (part == Part::NowCard)
		|| (part == Part::Lyrics)
		|| (part == Part::StatusBar);
	const auto commit = [=](QRectF place) {
		if (!place.isEmpty()) {
			_edits.commit([=](Style &look) {
				look.elements[int(part)].rect = place;
			});
		}
	};
	// The fields: left, top, width and height of a 1920x1080 screen.
	const auto unit = [](int index) {
		return (index % 2) ? 1080. : 1920.;
	};
	const auto value = [](const QRectF &place, int index) {
		const auto values = std::array{
			place.x(),
			place.y(),
			place.width(),
			place.height(),
		};
		return values[index];
	};
	const auto units = [=](const QRectF &place, int index) {
		return int(base::SafeRound(value(place, index) * unit(index)));
	};
	const auto shifted = [=](const QRectF &from, int index, double by) {
		if (index < 2) {
			const auto shift = index ? QPointF(0., by) : QPointF(by, 0.);
			return _stage->moved(part, from, 0, shift);
		} else if (free) {
			return (index == 2)
				? _stage->moved(part, from, kKaraokeEdgeRight, { by, 0. })
				: _stage->moved(part, from, kKaraokeEdgeBottom, { 0., by });
		}
		// The proportions stay, so both sides grow by the same part of their size.
		const auto scale = by / value(from, index);
		return _stage->moved(
			part,
			from,
			kKaraokeEdgeRight | kKaraokeEdgeBottom,
			{ from.width() * scale, from.height() * scale });
	};

	const auto grid = container->add(
		object_ptr<KaraokeRow>(container),
		style::margins(S(16), S(4), S(16), S(4)));
	const auto letters = std::array{ u"X"_q, u"Y"_q, u"Ш"_q, u"В"_q };
	const auto names = std::array{
		"Отступ слева",
		"Отступ сверху",
		"Ширина",
		"Высота",
	};
	auto boxes = std::vector<Ui::RpWidget*>();
	for (auto i = 0; i != int(letters.size()); ++i) {
		const auto box = Ui::CreateChild<Ui::RpWidget>(grid);
		box->show();
		box->setToolTip(Utf(names[i]) + Utf(": введите число или потяните за букву"));
		box->paintOn([=, letter = letters[i]](QPainter &p) {
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(KaraokeFieldBg());
			p.drawRoundedRect(box->rect(), S(9), S(9));
			p.setPen(KaraokeSubFg());
			p.setFont(st::normalFont);
			p.drawText(
				QRect(0, 0, S(32), box->height()),
				Qt::AlignCenter,
				letter);
		});
		box->setCursor(Qt::SizeHorCursor);
		const auto field = Ui::CreateChild<Ui::InputField>(
			box,
			KaraokeFieldStyle(),
			rpl::single(QString()));
		field->setMaxLength(5);
		field->setAccessibleName(Utf(names[i]));
		box->sizeValue() | rpl::on_next([=](QSize size) {
			field->resize(size.width() - S(28), size.height());
			field->move(S(28), 0);
		}, field->lifetime());
		_place.value() | rpl::on_next([=](const QRectF &place) {
			if (!field->hasFocus()) {
				field->setText(place.isEmpty()
					? QString()
					: QString::number(units(place, i)));
			}
		}, field->lifetime());
		const auto apply = [=] {
			auto ok = false;
			const auto typed = field->getLastText().trimmed().toInt(&ok);
			const auto place = _stage->place(part);
			const auto was = value(place, i);
			if (ok && !place.isEmpty() && typed != units(place, i)) {
				commit(shifted(place, i, typed / unit(i) - was));
			}
		};
		field->submits() | rpl::on_next([=] { setFocus(); }, field->lifetime());
		field->cancelled() | rpl::on_next([=] { setFocus(); }, field->lifetime());
		field->focusedChanges() | rpl::on_next([=](bool focused) {
			if (!focused) {
				apply();
			}
		}, field->lifetime());

		// Dragging the letter changes the number.
		struct Scrub {
			double from = 0.;
			QRectF place;
			QRectF now;
		};
		const auto scrub = box->lifetime().make_state<std::optional<Scrub>>();
		box->events() | rpl::on_next([=](not_null<QEvent*> e) {
			const auto type = e->type();
			if (type != QEvent::MouseButtonPress
				&& type != QEvent::MouseMove
				&& type != QEvent::MouseButtonRelease) {
				return;
			}
			const auto mouse = static_cast<QMouseEvent*>(e.get());
			const auto x = mouse->globalPosition().x();
			if (type == QEvent::MouseButtonPress) {
				setFocus();
				const auto place = _stage->place(part);
				if (!place.isEmpty()) {
					*scrub = Scrub{ x, place, place };
				}
			} else if (*scrub && type == QEvent::MouseMove) {
				const auto fast = (mouse->modifiers() & Qt::ShiftModifier) ? 10. : 1.;
				const auto now = shifted(
					(*scrub)->place,
					i,
					(x - (*scrub)->from) * fast / unit(i));
				(*scrub)->now = now;
				_edits.preview([=](Style &look) {
					look.elements[int(part)].rect = now;
				});
			} else if (*scrub) {
				if ((*scrub)->now != (*scrub)->place) {
					commit((*scrub)->now);
				}
				*scrub = std::nullopt;
			}
		}, box->lifetime());
		boxes.push_back(box);
	}
	grid->setLayout([=](int width) {
		const auto skip = S(8);
		const auto height = S(34);
		const auto each = (width - skip) / 2;
		for (auto i = 0; i != int(boxes.size()); ++i) {
			boxes[i]->setGeometry(
				(i % 2) * (each + skip),
				(i / 2) * (height + skip),
				each,
				height);
		}
		return 2 * height + skip;
	});

	const auto align = container->add(
		object_ptr<KaraokeRow>(container),
		style::margins(S(16), S(4), S(16), S(6)));
	const auto hints = std::array{
		"К левому краю",
		"По центру",
		"К правому краю",
		"К верхнему краю",
		"По середине",
		"К нижнему краю",
	};
	auto buttons = std::vector<PaintedButton*>();
	for (auto i = 0; i != int(hints.size()); ++i) {
		const auto vertical = (i > 2);
		const auto side = (i % 3) / 2.;
		const auto button = Ui::CreateChild<PaintedButton>(align, Utf(hints[i]), [=](
				QPainter &p,
				const PaintedButton::Look &look) {
			PaintHover(p, look.rect, 0.55 + 0.45 * look.over, S(9));
			const auto color = anim::color(
				KaraokeSubFg(),
				KaraokeFg(),
				look.over);
			const auto half = double(S(7));
			const auto line = S(2) * 0.8;
			p.save();
			p.translate(look.rect.center());
			if (vertical) {
				p.rotate(90.);
				p.scale(1., -1.);
			}
			const auto at = (side * 2. - 1.) * half;
			p.setPen(RoundPen(color, line));
			p.drawLine(QPointF(at, -half), QPointF(at, half));
			p.setPen(Qt::NoPen);
			p.setBrush(color);
			const auto bar = [&](double y, double width) {
				const auto room = 2. * half - width - 2. * line;
				p.drawRoundedRect(
					QRectF(
						-half + line + side * room,
						y - line * 1.1,
						width,
						line * 2.2),
					line * 0.6,
					line * 0.6);
			};
			bar(-half * 0.45, half * 1.5);
			bar(half * 0.45, half * 0.9);
			p.restore();
		});
		button->setToolTip(Utf(hints[i]));
		const auto aligned = [=](QRectF place) {
			if (vertical) {
				place.moveTop(side * (1. - place.height()));
			} else {
				place.moveLeft(side * (1. - place.width()));
			}
			return place;
		};
		button->setClickedCallback([=] {
			commit(aligned(_stage->place(part)));
		});
		_place.value() | rpl::on_next([=](const QRectF &place) {
			const auto away = aligned(place).topLeft() - place.topLeft();
			button->setDisabled(place.isEmpty() || away.manhattanLength() < 0.0005);
		}, button->lifetime());
		buttons.push_back(button);
	}
	align->setLayout([=](int width) {
		const auto skip = S(6);
		const auto count = int(buttons.size());
		const auto each = (width - skip * (count - 1)) / count;
		for (auto i = 0; i != count; ++i) {
			buttons[i]->setGeometry(i * (each + skip), 0, each, S(32));
		}
		return S(32);
	});
}

void KaraokeEditor::addWidgetChoice(KaraokeForm &form, int Style::*field) {
	const auto automatic = Utf("По тексту песни");
	form.choice(Utf("Виджет"), KaraokeLive<int>([=](const Style &look) {
		return look.*field;
	}) | rpl::map([=](int id) {
		for (const auto &widget : LyricsWindow::Widgets()) {
			if (widget.id == id) {
				return Utf(widget.ru);
			}
		}
		return automatic;
	}), [=](not_null<Ui::PopupMenu*> menu) {
		const auto chosen = ::Whitegram::Music::Style().*field;
		const auto add = [&](not_null<Ui::PopupMenu*> menu, const QString &text, int id) {
			menu->addAction(text, [=] {
				_edits.commit([=](Style &look) { look.*field = id; });
			}, (id == chosen) ? &st::menuIconSelect : nullptr);
		};
		add(menu, automatic, 0);
		for (auto i = 0; i != int(kWidgetGroups.size()); ++i) {
			auto submenu = std::make_unique<Ui::PopupMenu>(
				menu,
				st::popupMenuWithIcons);
			for (const auto &widget : LyricsWindow::Widgets()) {
				if (widget.group == i) {
					add(submenu.get(), Utf(widget.ru), widget.id);
				}
			}
			menu->addAction(Utf(kWidgetGroups[i]), std::move(submenu));
		}
	});
}

void KaraokeEditor::addFontChoice(KaraokeForm &form) {
	const auto automatic = Utf("Как задумано");
	form.choice(Utf("Шрифт"), KaraokeLive<QString>([](const Style &look) {
		return look.lyricsFont;
	}) | rpl::map([=](const QString &family) {
		return family.isEmpty() ? automatic : family;
	}), [=](not_null<Ui::PopupMenu*> menu) {
		const auto installed = QFontDatabase::families();
		const auto chosen = ::Whitegram::Music::Style().lyricsFont;
		auto families = std::vector<QString>{ QString() };
		for (const auto &family : {
			u"Arial"_q,
			u"Arial Black"_q,
			u"Bahnschrift"_q,
			u"Calibri"_q,
			u"Comic Sans MS"_q,
			u"Consolas"_q,
			u"Georgia"_q,
			u"Impact"_q,
			u"Segoe Print"_q,
			u"Segoe Script"_q,
			u"Segoe UI"_q,
			u"Times New Roman"_q,
			u"Trebuchet MS"_q,
			u"Verdana"_q,
		}) {
			if (installed.contains(family)) {
				families.push_back(family);
			}
		}
		if (!ranges::contains(families, chosen)) {
			families.push_back(chosen);
		}
		for (const auto &family : families) {
			menu->addAction(family.isEmpty() ? automatic : family, [=] {
				_edits.commit([=](Style &look) { look.lyricsFont = family; });
			}, (family == chosen) ? &st::menuIconSelect : nullptr);
		}
	});
}

void KaraokeEditor::fillPart(not_null<Ui::VerticalLayout*> container, Part part) {
	const auto index = int(part);
	auto form = KaraokeForm(container, &_edits, &_menu);
	AddHeader(container, IconFor(part), KaraokePartName(part));
	const auto shown = [=](const Style &look) { return ElementShown(look, part); };
	form.toggle(Utf("Показывать"), shown, [=](Style &look, bool value) {
		SetKaraokePartShown(look, part, value);
	});

	form.title(Utf("Место и размер"));
	addPlace(container, part);
	form.slider(
		Utf("Непрозрачность"),
		5,
		5,
		20,
		u"%"_q,
		[=](const Style &look) { return look.elements[index].opacity; },
		[=](Style &look, int value) { look.elements[index].opacity = value; });
	AddGlassSliders(form, &_edits, part);

	switch (part) {
	case Part::NowCard:
		form.title(Utf("Карточка"));
		form.toggle(
			Utf("Стекло вместо обложки"),
			[](const Style &look) { return look.coverGlass; },
			[](Style &look, bool value) { look.coverGlass = value; });
		break;
	case Part::LeftWidget:
	case Part::RightWidget:
		form.title(Utf("Что показывать"));
		addWidgetChoice(form, (part == Part::LeftWidget)
			? &Style::leftWidget
			: &Style::rightWidget);
		form.slider(
			Utf("Смена виджетов"),
			2,
			1,
			19,
			Utf(" с"),
			[](const Style &look) { return look.rotation; },
			[](Style &look, int value) { look.rotation = value; });
		form.title(Utf("Из каких групп выбирать"));
		for (auto i = 0; i != int(kWidgetGroups.size()); ++i) {
			form.toggle(
				Utf(kWidgetGroups[i]),
				[=](const Style &look) { return !(look.hiddenGroups & (1 << i)); },
				[=](Style &look, bool value) {
					look.hiddenGroups = value
						? (look.hiddenGroups & ~(1 << i))
						: (look.hiddenGroups | (1 << i));
				});
		}
		break;
	case Part::Lyrics:
		form.title(Utf("Как идёт текст"));
		form.chips({
			Utf("Строками"),
			Utf("По словам"),
		}, 2, [](const Style &look) {
			return look.lyricsMode;
		}, [](Style &look, int value) {
			look.lyricsMode = value;
		});
		form.title(Utf("Текст"));
		addFontChoice(form);
		form.slider(
			Utf("Размер текста"),
			50,
			5,
			31,
			u"%"_q,
			[](const Style &look) { return look.lyricsScale; },
			[](Style &look, int value) { look.lyricsScale = value; });
		form.toggle(
			Utf("По центру"),
			[](const Style &look) { return look.centered; },
			[](Style &look, bool value) { look.centered = value; });
		form.title(Utf("Цвет текста"));
		form.colors({
			QColor(),
			QColor(242, 230, 200),
			QColor(255, 214, 102),
			QColor(255, 150, 90),
			QColor(255, 110, 130),
			QColor(255, 140, 210),
			QColor(190, 150, 255),
			QColor(130, 170, 255),
			QColor(110, 225, 230),
			QColor(140, 235, 150),
		}, [](const Style &look) {
			return look.lyricsColor;
		}, [](Style &look, QColor value) {
			look.lyricsColor = value;
		});
		break;
	case Part::Flower:
		form.title(Utf("Что рисовать"));
		form.chips({
			Utf("Живой цветок"),
			Utf("Цветок"),
			Utf("Девочка"),
		}, 3, [=](const Style &look) {
			return look.elements[index].kind;
		}, [=](Style &look, int value) {
			look.elements[index].kind = value;
		});
		form.hint(Utf(
			"Живой цветок к середине трека теряет лепестки, закрывается "
			"и снова расцветает к концу. Цвет меняется только у цветка."));
		break;
	case Part::FactCard:
		form.title(Utf("Что показывать"));
		form.chips({
			Utf("По тексту"),
			Utf("Любовь"),
			Utf("Скорость"),
			Utf("Лепестки"),
			Utf("Расстояние"),
		}, 2, [=](const Style &look) {
			return look.elements[index].kind;
		}, [=](Style &look, int value) {
			look.elements[index].kind = value;
		});
		break;
	default:
		break;
	}
	if (part >= Part::Flower) {
		form.title(Utf("Цвет"));
		form.colors({
			QColor(),
			QColor(255, 120, 150),
			QColor(255, 80, 90),
			QColor(255, 160, 90),
			QColor(255, 214, 102),
			QColor(140, 235, 150),
			QColor(110, 225, 230),
			QColor(130, 170, 255),
			QColor(190, 150, 255),
			QColor(255, 140, 210),
		}, [=](const Style &look) {
			return look.elements[index].color;
		}, [=](Style &look, QColor value) {
			look.elements[index].color = value;
		});
	}

	container->add(object_ptr<Ui::FixedHeightWidget>(container, S(10)));
	form.edit(Utf("Вернуть на место"), [=](Style &look) {
		look.elements[index].rect = QRectF();
	});
	form.edit(Utf("Сбросить часть"), [=](Style &look) {
		const auto designed = Style();
		look.elements[index] = designed.elements[index];
		SetElementOn(look, part, true);
		if (part == Part::NowCard) {
			look.coverGlass = designed.coverGlass;
		} else if (part == Part::LeftWidget) {
			look.leftWidget = designed.leftWidget;
		} else if (part == Part::RightWidget) {
			look.rightWidget = designed.rightWidget;
		} else if (part == Part::Lyrics) {
			look.centered = designed.centered;
			look.lyricsColor = designed.lyricsColor;
			look.lyricsFont = designed.lyricsFont;
			look.lyricsScale = designed.lyricsScale;
			look.lyricsMode = designed.lyricsMode;
		}
	}, true);
}

} // namespace WhiteUi
