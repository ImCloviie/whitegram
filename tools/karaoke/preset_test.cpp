// Reads and writes karaoke presets with the client's own code; run preset_test.cmd.
#include "white/features/music/karaoke_preset.h"
#include "white/features/music/karaoke_effects.h"
#include "white/ui/components/karaoke_film.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QTemporaryDir>

#include <cmath>
#include <cstdio>
#include <random>

namespace {

using namespace Whitegram::Music;

int Failures = 0;

void Check(bool condition, const char *what) {
	if (!condition) {
		++Failures;
		std::printf("FAIL: %s\n", what);
	}
}

[[nodiscard]] KaraokeStyle RoundTrip(const KaraokeStyle &style) {
	const auto written = WriteKaraokePreset({ u"x"_q, style });
	auto error = QString();
	const auto read = ReadKaraokePreset(written, &error);
	Check(read.has_value(), "a written preset reads back");
	return read ? read->style : KaraokeStyle();
}

[[nodiscard]] KaraokeStyle RandomStyle(std::mt19937 &random) {
	const auto number = [&](int from, int till) {
		return std::uniform_int_distribution<int>(from, till)(random);
	};
	const auto flag = [&] { return number(0, 1) == 1; };
	const auto fraction = [&](double from, double till) {
		return std::uniform_real_distribution<double>(from, till)(random);
	};
	auto result = KaraokeStyle();
	result.theme = number(0, 4);
	result.color = QColor(number(0, 255), number(0, 255), number(0, 255));
	result.dim = number(0, 80);
	result.saturation = number(0, 160);
	result.layout = number(0, 2);
	result.cover = flag();
	result.coverGlass = flag();
	result.player = flag();
	result.widgets = flag();
	result.pill = flag();
	result.statusBar = flag();
	result.toasts = flag();
	result.particles = flag();
	result.centered = flag();
	result.render = number(0, 2);
	result.refraction = flag();
	result.rim = flag();
	result.glassTint = number(0, 40);
	result.glassBlur = number(0, 12);
	result.glassRadius = number(8, 48);
	result.hiddenGroups = number(0, 0xFFFF);
	result.leftWidget = number(0, 255);
	result.rightWidget = number(0, 255);
	result.rotation = number(2, 20);
	result.islandScale = number(80, 150);
	result.islandGlass = flag();
	result.islandGlassTint = number(0, 90);
	for (const auto element : {
			KaraokeElement::LeftWidget,
			KaraokeElement::RightWidget,
			KaraokeElement::Lyrics,
			KaraokeElement::Weather,
			KaraokeElement::Flower,
			KaraokeElement::PulseStrip,
			KaraokeElement::FactCard,
			KaraokeElement::TrackBar,
			KaraokeElement::Heartline,
			KaraokeElement::ProgressLine }) {
		result.elements[int(element)].on = flag();
	}
	for (auto i = int(KaraokeElement::Flower); i != kKaraokeElementCount; ++i) {
		result.elements[i].kind = number(0, 4);
		if (flag()) {
			result.elements[i].color = QColor(number(0, 255), number(0, 255), number(0, 255));
		}
	}
	for (auto &look : result.elements) {
		look.opacity = number(0, 100);
		look.transparency = number(0, 100);
		look.frost = number(0, 100);
		look.edge = number(0, 100);
		if (flag()) {
			const auto w = fraction(0.02, 1.);
			const auto h = fraction(0.02, 1.);
			look.rect = QRectF(fraction(0., 1. - w), fraction(0., 1. - h), w, h);
		}
	}
	for (auto i = 0; i != kKaraokeEffectCount; ++i) {
		result.effects[i].strength = number(0, 200);
		SetEffectOn(result, KaraokeEffect(i), flag());
	}
	if (flag()) {
		result.lyricsColor = QColor(number(0, 255), number(0, 255), number(0, 255));
	}
	result.lyricsFont = flag() ? u"Georgia"_q : QString();
	result.lyricsScale = number(50, 200);
	result.lyricsMode = number(0, 1);
	return result;
}

void TestRoundTrips() {
	Check(RoundTrip(KaraokeStyle()) == KaraokeStyle(), "default style survives a preset");
	auto random = std::mt19937(7);
	for (auto i = 0; i != 2000; ++i) {
		const auto style = RandomStyle(random);
		Check(RoundTrip(style) == style, "random style survives a preset");
		const auto stored = QJsonDocument(SerializeKaraokeStyle(style)).toJson(QJsonDocument::Compact);
		Check(ParseKaraokeStyle(QJsonDocument::fromJson(stored).object()) == style, "random style survives the settings");
	}
	for (const auto &preset : BuiltinKaraokePresets()) {
		Check(RoundTrip(preset.style) == preset.style, "built-in preset survives a file");
	}
}

void TestOldSettings() {
	// The settings value of 3.7 builds: no elements, no effects, the "gpu" flag nobody reads any more.
	const auto old = QByteArray(R"({"theme":2,"color":"#3c6eeb","cover":false,"widgets":false,)"
		R"("particles":false,"gpu":true,"glassRadius":20})");
	const auto style = ParseKaraokeStyle(QJsonDocument::fromJson(old).object());
	auto expected = KaraokeStyle();
	expected.theme = 2;
	expected.color = QColor(60, 110, 235);
	expected.cover = false;
	expected.widgets = false;
	expected.particles = false;
	expected.glassRadius = 20;
	Check(style == expected, "old settings read without loss");
	Check(!ElementShown(style, KaraokeElement::NowCard), "old cover switch hides the card");
	Check(!ElementShown(style, KaraokeElement::LeftWidget), "old widgets switch hides the left slot");
	Check(EffectFactor(style, KaraokeEffect::Particles) == 0., "old particles switch turns the effect off");
	Check(EffectFactor(style, KaraokeEffect::Glow) == 1., "new effects start at full strength");
	for (auto i = int(KaraokeElement::Flower); i != kKaraokeElementCount; ++i) {
		Check(!ElementShown(style, KaraokeElement(i)), "a later part stays off in old settings");
	}
	for (auto i = int(KaraokeEffect::Petals); i != kKaraokeEffectCount; ++i) {
		Check(EffectFactor(style, KaraokeEffect(i)) == 0., "a later effect stays off in old settings");
	}
}

void TestFirstEditorPresets() {
	// A preset of the first editor: nine parts, twelve effects, no keys of the later ones.
	auto style = KaraokeStyle();
	style.dim = 30;
	style.elements[int(KaraokeElement::Lyrics)].rect = QRectF(0.1, 0.2, 0.5, 0.5);
	SetEffectOn(style, KaraokeEffect::Arches, false);
	auto look = SerializeKaraokeStyle(style);
	auto elements = look.value(u"elements"_q).toObject();
	for (auto i = int(KaraokeElement::Flower); i != kKaraokeElementCount; ++i) {
		elements.remove(KaraokeElementKey(KaraokeElement(i)));
	}
	auto effects = look.value(u"effects"_q).toObject();
	for (auto i = int(KaraokeEffect::Petals); i != kKaraokeEffectCount; ++i) {
		effects.remove(KaraokeEffectKey(KaraokeEffect(i)));
	}
	Check(elements.size() == 9 && effects.size() == 12, "the first editor knew nine parts and twelve effects");
	look.insert(u"elements"_q, elements);
	look.insert(u"effects"_q, effects);
	look.remove(u"lyricsMode"_q);
	const auto read = ReadKaraokePreset(QJsonDocument(QJsonObject{
		{ u"format"_q, u"whitegram-karaoke-preset"_q },
		{ u"version"_q, 1 },
		{ u"name"_q, u"old"_q },
		{ u"look"_q, look },
	}).toJson());
	Check(read && read->style == style, "a preset of the first editor reads without loss");
}

void TestStrictReading() {
	auto error = QString();
	Check(!ReadKaraokePreset("not json at all", &error) && !error.isEmpty(), "garbage is refused");
	Check(!ReadKaraokePreset(R"({"format":"other","version":1,"look":{}})"), "another format is refused");
	Check(!ReadKaraokePreset(R"({"format":"whitegram-karaoke-preset","version":99,"look":{}})"), "a newer version is refused");
	Check(!ReadKaraokePreset(R"({"format":"whitegram-karaoke-preset","version":1})"), "a preset without a look is refused");
	Check(!ReadKaraokePreset(QByteArray(2 * 1024 * 1024, ' ')), "a huge file is refused");
	const auto wild = ReadKaraokePreset(R"({"format":"whitegram-karaoke-preset","version":1,"name":"  ",)"
		R"("unknown":[1,2,3],"look":{"dim":500,"layout":-4,"color":"nope","lyricsColor":"#ff0000",)"
		R"("elements":{"nowCard":{"x":-3,"y":0.5,"w":7,"h":0.001,"opacity":900,"on":false},)"
		R"("lyrics":{"x":"a","y":0,"w":0.5,"h":0.5},"mystery":{"x":0}},)"
		R"("effects":{"glow":{"on":false,"strength":-10},"particles":{"strength":999}}}})");
	Check(wild.has_value(), "a preset with odd values still reads");
	if (wild) {
		const auto &style = wild->style;
		const auto &card = style.elements[int(KaraokeElement::NowCard)];
		Check(!wild->name.isEmpty(), "an empty name gets a placeholder");
		Check(style.dim == 80 && style.layout == 0, "numbers are clamped");
		Check(style.color == KaraokeStyle().color, "a broken colour keeps the default");
		Check(style.lyricsColor == QColor(255, 0, 0), "the lyrics colour is read");
		Check(card.rect == QRectF(0., 0.5, 1., 0.02), "a rectangle is clamped into the window");
		Check(card.opacity == 100 && !style.cover, "opacity is clamped and the switch is read");
		Check(style.elements[int(KaraokeElement::Lyrics)].rect.isEmpty(), "a rectangle with a text field is ignored");
		Check(!EffectOn(style, KaraokeEffect::Glow) && style.effects[int(KaraokeEffect::Glow)].strength == 0, "effect values are clamped");
		Check(style.effects[int(KaraokeEffect::Particles)].strength == 200, "strength stops at double");
	}
}

void TestGlass() {
	const auto designed = KaraokeElementLook();
	const auto old = ReadKaraokePreset(R"({"format":"whitegram-karaoke-preset","version":1,"name":"old",)"
		R"("look":{"elements":{"playerCard":{"on":true,"opacity":80}}}})");
	Check(old.has_value(), "a preset from before the glass settings reads");
	if (old) {
		const auto &card = old->style.elements[int(KaraokeElement::PlayerCard)];
		Check(card.opacity == 80, "the older fields of a part still read");
		const auto same = (card.transparency == designed.transparency)
			&& (card.frost == designed.frost)
			&& (card.edge == designed.edge);
		Check(same, "an old preset gets the designed glass");
	}
	const auto plain = QJsonDocument(SerializeKaraokeStyle(KaraokeStyle())).toJson(QJsonDocument::Compact);
	Check(!plain.contains("transparency") && !plain.contains("frost") && !plain.contains("edge"), "the designed glass is not written");
	auto style = KaraokeStyle();
	auto &toast = style.elements[int(KaraokeElement::Toast)];
	toast.transparency = 65;
	toast.frost = 0;
	toast.edge = 100;
	Check(ParseKaraokeStyle(SerializeKaraokeStyle(style)) == style, "the glass of a part survives saving");
	const auto wild = ParseKaraokeStyle(QJsonDocument::fromJson(
		R"({"elements":{"toast":{"transparency":-5,"frost":400,"edge":"x"}}})").object());
	const auto &bad = wild.elements[int(KaraokeElement::Toast)];
	Check(bad.transparency == 0 && bad.frost == 100 && bad.edge == designed.edge, "glass values are clamped");
}

void TestSwitches() {
	auto style = KaraokeStyle();
	for (auto i = 0; i != kKaraokeElementCount; ++i) {
		const auto element = KaraokeElement(i);
		const auto designed = (element < KaraokeElement::Flower);
		Check(ElementShown(style, element) == designed, "the designed look has the first nine parts");
		SetElementOn(style, element, !designed);
		Check(ElementShown(style, element) != designed, "a switch changes what is shown");
		SetElementOn(style, element, designed);
	}
	Check(style == KaraokeStyle(), "switching off and on changes nothing else");
	style.widgets = false;
	SetElementOn(style, KaraokeElement::LeftWidget, true);
	Check(ElementShown(style, KaraokeElement::LeftWidget), "one slot comes back");
	Check(!ElementShown(style, KaraokeElement::RightWidget), "the other slot stays hidden");
	style.layout = 2;
	Check(!ElementShown(style, KaraokeElement::NowCard), "lyrics only hides the cards");
	style.elements[int(KaraokeElement::NowCard)].rect = QRectF(0.1, 0.1, 0.2, 0.2);
	Check(ElementShown(style, KaraokeElement::NowCard), "a card with its own place ignores the layout");
	style.pill = false;
	Check(!ElementShown(style, KaraokeElement::Weather), "the weather leaves with the island it follows");
}

void TestApply() {
	auto current = KaraokeStyle();
	current.render = 0;
	auto preset = KaraokeStyle();
	preset.render = 1;
	preset.dim = 33;
	current.islandScale = 120;
	preset.islandScale = 90;
	const auto applied = AppliedKaraokePreset(current, preset);
	Check(applied.render == 0 && applied.dim == 33, "a preset changes the look, not the render choice");
	Check(applied.islandScale == 120, "a preset leaves the island of the main window alone");
}

void TestFiles() {
	auto temporary = QTemporaryDir();
	const auto folder = temporary.path() + u"/presets/"_q;
	Check(LoadKaraokePresets(folder).empty(), "no folder means no presets");
	auto style = KaraokeStyle();
	style.dim = 25;
	const auto second = SaveKaraokePreset(folder, { u"b"_q, style });
	const auto first = SaveKaraokePreset(folder, { u"A"_q, KaraokeStyle() });
	Check(!first.isEmpty() && !second.isEmpty() && first != second, "every new preset gets its own file");
	auto broken = QFile(folder + u"broken.json"_q);
	Check(broken.open(QIODevice::WriteOnly) && broken.write("{") == 1, "a broken file is written");
	broken.close();
	const auto list = LoadKaraokePresets(folder);
	Check(list.size() == 2, "a broken file is skipped");
	Check(list.size() == 2 && list[0].preset.name == u"A"_q && list[1].preset.style == style, "presets are sorted by name");
	Check(SaveKaraokePreset(folder, { u"c"_q, style }, first) == first, "a rename keeps the file");
	const auto renamed = LoadKaraokePresets(folder);
	Check(renamed.size() == 2 && renamed[1].preset.name == u"c"_q, "a rename adds no file");
	auto error = QString();
	Check(!LoadKaraokePreset(folder + u"missing.json"_q, &error) && !error.isEmpty(), "a missing file is reported");
}

void TestPlaces() {
	auto style = KaraokeStyle();
	Check(KaraokeCardPlaces(style)[2] == QRectF(100., 682., 350., 328.), "the cards stack as in 3.7");
	style.cover = false;
	style.layout = 1;
	const auto places = KaraokeCardPlaces(style);
	Check(places[0].isEmpty() && places[1] == QRectF(1105., 122., 715., 197.), "a hidden card gives its place away");
}

void TestDrags() {
	const auto window = QSizeF(1920., 1080.);
	const auto was = QRectF(100., 100., 400., 200.);
	Check(DragKaraokePart(was, 0, { 30., -500. }, window, true) == QRectF(130., 0., 400., 200.), "a move stops at the window edge");
	Check(DragKaraokePart(was, kKaraokeEdgeRight, { 50., 70. }, window, false) == QRectF(100., 100., 450., 200.), "one edge changes one side");
	Check(DragKaraokePart(was, kKaraokeEdgeLeft | kKaraokeEdgeTop, { -40., 0. }, window, true) == QRectF(60., 80., 440., 220.), "a corner keeps the ratio");
	auto random = std::mt19937(7);
	const auto fraction = [&](double from, double till) {
		return std::uniform_real_distribution<double>(from, till)(random);
	};
	auto broken = 0;
	for (auto i = 0; i != 20000; ++i) {
		const auto w = fraction(0.05, 0.9) * window.width();
		const auto h = fraction(0.03, 0.9) * window.height();
		const auto part = QRectF(fraction(0., window.width() - w), fraction(0., window.height() - h), w, h);
		const auto keepRatio = (i % 2) == 0;
		const auto horizontal = (i % 4 < 2) ? kKaraokeEdgeLeft : kKaraokeEdgeRight;
		const auto vertical = (i % 8 < 4) ? kKaraokeEdgeTop : kKaraokeEdgeBottom;
		const auto edges = (i % 5) ? (horizontal | vertical) : 0;
		const auto now = DragKaraokePart(part, edges, { fraction(-3000., 3000.), fraction(-3000., 3000.) }, window, keepRatio);
		const auto inside = QRectF(QPointF(), window).adjusted(-0.01, -0.01, 0.01, 0.01).contains(now);
		const auto close = [](double a, double b) { return std::abs(a - b) < 0.01; };
		const auto anchored = !edges
			|| (close((edges & kKaraokeEdgeLeft) ? now.right() : now.left(), (edges & kKaraokeEdgeLeft) ? part.right() : part.left())
				&& close((edges & kKaraokeEdgeTop) ? now.bottom() : now.top(), (edges & kKaraokeEdgeTop) ? part.bottom() : part.top()));
		const auto ratio = !keepRatio || std::abs(now.width() * part.height() - now.height() * part.width()) < 1.;
		const auto visible = now.width() > 20. && now.height() > 10.;
		broken += (inside && anchored && ratio && visible) ? 0 : 1;
	}
	Check(!broken, "any drag leaves the part inside the window, anchored and in proportion");
}

} // namespace

void TestFilmWords() {
	using WhiteUi::KaraokeShot;
	const auto shows = [](const char *line, KaraokeShot shot) {
		const auto found = WhiteUi::KaraokeShotFor(QString::fromUtf8(line));
		if (found != shot) {
			std::printf("  \"%s\" gives %d\n", line, found ? int(*found) : -1);
		}
		Check(found == shot, "a line gives its shot");
	};
	shows("Последний поезд уходит в ночь", KaraokeShot::Rails);
	shows("Я смотрю в окно и жду", KaraokeShot::Carriage);
	shows("По щекам текут слёзы", KaraokeShot::Rain);
	shows("Огни большого города", KaraokeShot::City);
	shows("Море волнуется раз", KaraokeShot::Sea);
	shows("В тёмном лесу", KaraokeShot::Forest);
	shows("Белый снег кружит", KaraokeShot::Snow);
	shows("Всё сгорело дотла", KaraokeShot::Fire);
	shows("Под звёздами", KaraokeShot::Night);
	shows("Мы встретим рассвет", KaraokeShot::Dawn);
	shows("Гоню по трассе", KaraokeShot::Road);
	shows("Я тебя люблю", KaraokeShot::Meadow);
	shows("I'm running through the RAIN", KaraokeShot::Rain);
	shows("Midnight train, take me home", KaraokeShot::Rails);
	// Words that only look like the ones above.
	for (const auto line : { "Я волнуюсь", "Дорогая моя", "Одного не пойму", "The same old thing", "", "..." }) {
		const auto found = WhiteUi::KaraokeShotFor(QString::fromUtf8(line));
		if (found) {
			std::printf("  \"%s\" gives %d\n", line, int(*found));
		}
		Check(!found, "a line without places gives no shot");
	}
}

void TestFilmPlan() {
	using WhiteUi::KaraokeShot;
	Check(WhiteUi::PlanKaraokeFilm({}, 180000, 1).empty(), "no lyrics, no film");
	Check(WhiteUi::PlanKaraokeFilm({ { 0, u" "_q } }, 180000, 1).empty(), "empty lines, no film");
	const auto shotAt = [](const std::vector<WhiteUi::KaraokeCut> &cuts, std::int64_t at) {
		auto result = cuts.front().shot;
		for (const auto &cut : cuts) {
			if (cut.at <= at) {
				result = cut.shot;
			}
		}
		return result;
	};
	const auto song = std::vector<WhiteUi::KaraokeFilmLine>{
		{ 15000, QString::fromUtf8("Поезд уходит") },
		{ 22000, QString::fromUtf8("И снова дождь") },
		{ 29000, QString::fromUtf8("Ла-ла-ла") },
		{ 60000, QString::fromUtf8("Море") },
	};
	const auto cuts = WhiteUi::PlanKaraokeFilm(song, 180000, 7);
	Check(shotAt(cuts, 15500) == KaraokeShot::Rails, "the train line shows rails");
	Check(shotAt(cuts, 22500) == KaraokeShot::Rain, "the rain line shows rain");
	Check(shotAt(cuts, 60500) == KaraokeShot::Sea, "the sea line shows the sea");
	auto random = std::mt19937(11);
	for (auto i = 0; i != 500; ++i) {
		static const char *kTexts[] = { "", "ла-ла", "поезд", "дождь", "люблю", "море", "город", "огонь" };
		auto lines = std::vector<WhiteUi::KaraokeFilmLine>();
		auto at = std::int64_t(random() % 20000);
		for (auto k = 0, count = int(random() % 60) + 1; k != count; ++k) {
			lines.push_back({ at, QString::fromUtf8(kTexts[random() % 8]) });
			at += random() % 9000;
		}
		lines.push_back({ at, u"la"_q });
		const auto duration = at + std::int64_t(random() % 60000);
		const auto plan = WhiteUi::PlanKaraokeFilm(lines, duration, random());
		Check(!plan.empty() && plan.front().at == 0, "a film starts with the track");
		for (auto k = std::size_t(1); k < plan.size(); ++k) {
			const auto length = plan[k].at - plan[k - 1].at;
			Check(length >= 4000, "no cut is too short");
			Check(length < 16000, "no cut is too long");
		}
		Check(duration - plan.back().at < 16000, "the film lasts till the end");
	}
}

void TestFilmFrames() {
	auto film = WhiteUi::KaraokeFilm();
	for (auto i = 0; i != WhiteUi::kKaraokeShotCount; ++i) {
		const auto cuts = std::vector<WhiteUi::KaraokeCut>{
			{ 0, WhiteUi::KaraokeShot(i), 1 },
			{ 4000, WhiteUi::KaraokeShot(i), 2 },
		};
		for (const auto size : { QSize(2560, 1376), QSize(400, 900), QSize(5000, 300) }) {
			auto look = WhiteUi::KaraokeFilmLook();
			look.saturation = 0.f;
			const auto image = film.frame(cuts, 4100, size, look);
			auto grey = true;
			auto sum = 0.;
			for (auto y = 0; y != image.height(); ++y) {
				for (auto x = 0; x != image.width(); ++x) {
					const auto pixel = image.pixel(x, y);
					grey = grey && (qRed(pixel) == qGreen(pixel)) && (qRed(pixel) == qBlue(pixel));
					sum += qRed(pixel);
				}
			}
			const auto mean = sum / (image.width() * image.height());
			Check(grey, "a film without saturation is grey");
			Check(mean > 4. && mean < 200., "a shot is neither black nor white");
			const auto shape = double(image.width()) / image.height();
			const auto window = double(size.width()) / size.height();
			Check(std::abs(shape / window - 1.) < 0.02, "the picture keeps the shape of the window, it is stretched over it");
		}
	}
}

void TestFilmFrost() {
	const auto window = QSize(2560, 1376);
	auto image = QImage(446, 240, QImage::Format_RGB32);
	for (auto y = 0; y != image.height(); ++y) {
		for (auto x = 0; x != image.width(); ++x) {
			image.setPixel(x, y, ((x / 2 + y / 2) % 2) ? qRgb(220, 220, 220) : qRgb(20, 20, 20));
		}
	}
	const auto contrast = [](const QImage &picture, QRect area) {
		auto low = 255, high = 0;
		for (auto y = area.top(); y <= area.bottom(); ++y) {
			for (auto x = area.left(); x <= area.right(); ++x) {
				low = std::min(low, qRed(picture.pixel(x, y)));
				high = std::max(high, qRed(picture.pixel(x, y)));
			}
		}
		return high - low;
	};
	const auto plate = WhiteUi::KaraokeFilmGlass{ QRectF(400, 300, 800, 500), 30., 1. };
	auto frosted = image;
	WhiteUi::FrostKaraokeFilm(frosted, window, { plate });
	const auto inside = QRect(90, 70, 90, 50);
	Check(contrast(frosted, inside) * 4 < contrast(image, inside), "the film under the glass is frosted");
	auto beside = true;
	for (auto y = 0; y != image.height(); ++y) {
		for (auto x = 0; x != image.width(); ++x) {
			if (x < 60 || y < 45) {
				beside = beside && (frosted.pixel(x, y) == image.pixel(x, y));
			}
		}
	}
	Check(beside, "the film beside the glass stays sharp");
	auto clear = image;
	WhiteUi::FrostKaraokeFilm(clear, window, { { plate.rect, plate.radius, 0. } });
	Check(clear == image, "glass without frost leaves the film as it is");

	// The plates of the designed look at 2560 x 1376.
	const auto cards = std::vector<WhiteUi::KaraokeFilmGlass>{
		{ QRectF(150, 140, 760, 330), 30., 1. },
		{ QRectF(150, 490, 760, 300), 30., 1. },
		{ QRectF(150, 810, 370, 400), 30., 1. },
		{ QRectF(540, 810, 370, 400), 30., 1. },
		{ QRectF(1700, 60, 800, 110), 30., 1. },
	};
	auto timer = QElapsedTimer();
	timer.start();
	for (auto i = 0; i != 200; ++i) {
		auto copy = image;
		WhiteUi::FrostKaraokeFilm(copy, window, cards);
	}
	std::printf("film frost: %.3f ms per picture\n", timer.nsecsElapsed() / 1e6 / 200);
}

// The widgets follow these topics: a word that only looks like one must not call a scene.
void TestSceneWords() {
	using namespace Words;
	const auto topic = [](const char *line, int index) {
		return LineWordCategory(QString::fromUtf8(line).split(QChar(u' ')), index);
	};
	const auto check = [&](const char *line, int index, int expected) {
		const auto got = topic(line, index);
		if (got != expected) {
			std::printf("  \"%s\" word %d: topic %d, expected %d\n", line, index, got, expected);
		}
		Check(got == expected, "a sung word gets its topic");
	};
	check("белый снег", 1, kSnow);
	check("мои друзья", 1, kFriends);
	check("полная луна", 1, kMoon);
	check("я снова одна", 2, kAlone);
	check("я никогда не забуду", 3, kMemory);
	check("пропущенный звонок", 0, kCalls);
	check("завтра", 0, kDate);
	check("i love you", 1, kLove);
	check("я не люблю тебя", 2, kNoCategory);
	check("один раз", 0, kNoCategory);
	for (const auto word : { "другой", "материал", "made", "rainbow", "однажды", "photoshop" }) {
		check(word, 0, kNoCategory);
	}
	for (const auto &info : Categories()) {
		Check(info.id > kNoCategory && info.id < kCategoryCount, "a topic is in range");
	}
	Check(int(kCategoryCount) <= 64, "topics fit the 64-bit masks of the window");
}

// One word of a line gets a look, and only where the word means it.
void TestWordEffects() {
	using namespace Words;
	using Words::Effect;
	const auto check = [](const char *line, Effect effect, int word) {
		const auto got = ChooseLineEffect(QString::fromUtf8(line).split(QChar(u' ')));
		if (got.effect != effect || got.word != word) {
			std::printf("  \"%s\": effect %d of word %d, expected %d of %d\n", line, int(got.effect), got.word, int(effect), word);
		}
		Check(got.effect == effect && got.word == word, "a line gets its effect");
		Check(got.has(word) == (word >= 0), "the chosen word is coloured");
	};
	check("в сердце огонь и молния", Effect::Love, 1);
	check("разбитое сердце болит", Effect::Broken, 0);
	check("она так мило спит", Effect::Sleep, 3);
	check("я не люблю тебя и не плачу", Effect::None, -1);
	check("ангел без крыльев", Effect::Angel, 0);
	check("зачем ты ушел", Effect::Leave, 2);
	check("зачем ты здесь", Effect::Ask, 0);
	check("вот почему", Effect::None, -1);
	check("раз два три четыре", Effect::None, -1);
	check("нам двадцать лет", Effect::Number, 1);
	check("нам 20 лет", Effect::None, -1);
	check("i want to die", Effect::Death, 3);
	check("hier kommt die sonne", Effect::None, -1);
	check("fly me to the moon", Effect::Moon, 4);
	for (const auto word : { "искренне", "ножка", "крыльцо", "кругом", "тоскана", "photoshop", "которого", "руках", "глазурь", "время", "crystal", "moonshine" }) {
		check(word, Effect::None, -1);
	}
	const auto same = ChooseLineEffect({ QStringLiteral("money"), QStringLiteral("money"), QStringLiteral("love") });
	Check(same.effect == Effect::Love && !same.has(0) && !same.has(1) && same.has(2), "only one meaning is coloured in a line");
	const auto named = ChooseLineEffect({ QStringLiteral("bad"), QStringLiteral("word") }, { Effect::None, Effect::Underline });
	Check(named.effect == Effect::Underline && named.word == 1, "the main word of a song is underlined when nothing better is sung");
}

int main() {
	TestSceneWords();
	TestWordEffects();
	TestRoundTrips();
	TestOldSettings();
	TestFirstEditorPresets();
	TestStrictReading();
	TestGlass();
	TestSwitches();
	TestApply();
	TestFiles();
	TestPlaces();
	TestDrags();
	TestFilmWords();
	TestFilmPlan();
	TestFilmFrames();
	TestFilmFrost();
	std::printf(Failures ? "%d FAILED\n" : "all passed\n", Failures);
	return Failures ? 1 : 0;
}
