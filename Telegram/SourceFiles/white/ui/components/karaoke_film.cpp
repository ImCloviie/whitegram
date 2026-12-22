/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/ui/components/karaoke_film.h"

#include <QtCore/QStringList>

#include <algorithm>
#include <array>
#include <cmath>

namespace WhiteUi {
namespace {

using Shot = KaraokeShot;

constexpr auto kHeight = 240;
constexpr auto kMaxWidth = 600;
constexpr auto kMinCut = std::int64_t(4000);
constexpr auto kMaxCut = std::int64_t(12000);
constexpr auto kCrossfade = std::int64_t(450);

struct Words {
	Shot shot;
	const char16_t *stems;
};

// Stems of words, "=" asks for the whole word; an upper row wins over a lower one.
constexpr auto kWords = std::array{
	Words{ Shot::Rails, u"поезд электричк рельс вокзал станци перрон метро= train railway station subway" },
	Words{ Shot::Carriage, u"вагон купе= окно= окна= окне= окон= окном= стекл window" },
	Words{ Shot::Rain, u"дожд ливн гроз= гроза грозы грозу ливень луж= лужи лужа лужах зонт rain storm" },
	Words{ Shot::Sea, u"море= моря= морем= морю= морей= морск океан волна= волны= волной= волнах= волнами= берег= берега= берегу= пляж остров корабл лодк тону= тонет тонем утону вода= воды= воде= воду= водой= глубин sea= seas= ocean wave= waves= beach shore= island ship= boat water drown deep=" },
	Words{ Shot::Forest, u"лес= леса= лесу= лесом= лесн дерев туман тропин листв листья= листьев осен волк= волки= волков ворон= вороны= могил forest woods= tree= trees= autumn fog= wolf wolves grave= graves=" },
	Words{ Shot::Snow, u"снег снеж зима= зимы= зиму= зимой= зимн мороз лед= льд льдом вьюг метел замерз snow winter frost ice= freez frozen" },
	Words{ Shot::Fire, u"огонь огня= огне= огнем= горю= горит горим= горел сгор пламя= пламен пожар костер= костр пепел пепл дым= дыма= дыму= дымом= искра= искры= взрыв ад= аду= ада= fire flame blaze smoke ash= ashes= hell=" },
	Words{ Shot::Dawn, u"небо= неба= небе= небу= небом= небес облак рассвет закат солнц полет= крыль ангел рай= раю= sky= skies= cloud sunrise sunset sun= sunlight sunshine wings heaven angel" },
	Words{ Shot::Road, u"дорога= дороги= дороге= дорогу= дорогой= шоссе= трасс машин тачк тачил скорост гоню= гнать= руль= руле= мотор колес= колеса= фары= едем= еду= road highway car= cars= drive= driving= speed= wheel= wheels= riding=" },
	Words{ Shot::Meadow, u"цветок= цветка= цветоч цветы= цветов= цветами= цветет роза= розы= розу= ромашк лепест букет поле= поля= трава= траве= траву= весна= весны= весной= сад= саду= лето= лета= летом= летн flower rose= roses= petal garden spring= summer field= fields= grass= bloom" },
	Words{ Shot::Night, u"ночь= ночи= ночью= ночей= ночам= луна= луны= луну= луной= лунн звезд космос планет полноч night moon star= stars= space= midnight planet" },
	Words{ Shot::City, u"город улиц район двор= двора= дворе= дворы= неон фонар крыш дом= дома= домой= подъезд клуб= клубе= city= cities= street town= neon club= streetlight" },
	Words{ Shot::Rails, u"уезж уеха уеду= беж= бегу= бежим= бежать= ухожу= уходи= run= running= leave= leaving= goodbye" },
	Words{ Shot::Rain, u"слез= слеза слезы плач плак tear= tears= cry= crying=" },
	Words{ Shot::Fire, u"ненавиж злост злюсь= anger= hate= rage=" },
	Words{ Shot::Snow, u"холод cold=" },
	Words{ Shot::Forest, u"призрак тьма= тьме= тьмы= мрак демон тень= тени= тенью= dark= darkness= shadow ghost demon devil" },
	Words{ Shot::City, u"друзья= друзей= толпа= толпе= толпы= деньг бабк кэш звон= звонок звони телефон money cash= friends= party= phone=" },
	Words{ Shot::Dawn, u"утро= утром= летать= лечу= летим= взлет вечно= вечность навсегда= morning= fly= flying= forever=" },
	Words{ Shot::Night, u"спать= сплю= спит= спишь= сон= сны= сна= снов= снит снил темнот мечт sleep dream" },
	Words{ Shot::Meadow, u"люблю= любл любов любим= нежн целу= целуй поцелу обним мила= милая= милый= love= loved= loving= lover kiss darling baby=" },
	Words{ Shot::Carriage, u"жду= ждал ждешь= ждать= помню= помни память= памяти= одинок одна= один= никого= скуча тоск груст wait= waiting= remember alone= lonely miss= sad=" },
};

struct Stem {
	QString text;
	Shot shot = Shot::Rails;
	bool whole = false;
};

[[nodiscard]] const std::vector<Stem> &Stems() {
	static const auto result = [] {
		auto list = std::vector<Stem>();
		for (const auto &row : kWords) {
			for (auto word : QString::fromUtf16(row.stems).split(u' ', Qt::SkipEmptyParts)) {
				const auto whole = word.endsWith(u'=');
				if (whole) {
					word.chop(1);
				}
				list.push_back({ std::move(word), row.shot, whole });
			}
		}
		return list;
	}();
	return result;
}

[[nodiscard]] std::uint32_t Hash(std::uint32_t seed, std::uint32_t value) {
	auto h = seed ^ (value * 2654435761u);
	h ^= h >> 15;
	h *= 0x85ebca6bu;
	h ^= h >> 13;
	h *= 0x2c1b3c6du;
	return h ^ (h >> 16);
}

// The shots this song mentions most, filled up with places that fit any song.
[[nodiscard]] std::vector<Shot> FillerShots(
		const std::vector<std::optional<Shot>> &shots,
		std::uint32_t seed) {
	static constexpr auto kNeutral = std::array{
		Shot::Carriage,
		Shot::Rails,
		Shot::City,
		Shot::Night,
		Shot::Road,
	};
	constexpr auto kPool = 3;
	auto counts = std::array<int, kKaraokeShotCount>();
	for (const auto &shot : shots) {
		if (shot) {
			++counts[int(*shot)];
		}
	}
	auto result = std::vector<Shot>();
	while (int(result.size()) != kPool) {
		const auto best = std::max_element(begin(counts), end(counts));
		if (!*best) {
			break;
		}
		result.push_back(Shot(best - begin(counts)));
		*best = 0;
	}
	for (auto i = seed % kNeutral.size(); int(result.size()) < kPool; i = (i + 1) % kNeutral.size()) {
		if (std::find(begin(result), end(result), kNeutral[i]) == end(result)) {
			result.push_back(kNeutral[i]);
		}
	}
	return result;
}

struct ShotLight {
	float blur = 1.f;
	float gain = 1.f;
};

[[nodiscard]] ShotLight LightOf(Shot shot) {
	switch (shot) {
	case Shot::Rails: return { 1.f, 1.9f };
	case Shot::Carriage: return { 1.1f, 1.35f };
	case Shot::Rain: return { 0.8f, 1.7f };
	case Shot::City: return { 1.f, 1.6f };
	case Shot::Sea: return { 0.7f, 1.6f };
	case Shot::Forest: return { 0.7f, 2.2f };
	case Shot::Snow: return { 0.8f, 1.1f };
	case Shot::Fire: return { 0.9f, 1.2f };
	case Shot::Night: return { 0.4f, 1.6f };
	case Shot::Dawn: return { 0.9f, 1.2f };
	case Shot::Road: return { 0.8f, 1.7f };
	case Shot::Meadow: return { 0.6f, 1.3f };
	}
	return {};
}

// One pass of a box blur with a fractional radius along the lines of the picture.
void BlurLines(
		const KaraokeFilmColor *from,
		KaraokeFilmColor *to,
		int step,
		int count,
		int line,
		int lines,
		float radius) {
	const auto whole = int(radius);
	const auto part = radius - float(whole);
	const auto norm = 1.f / (float(2 * whole + 1) + 2.f * part);
	for (auto l = 0; l != lines; ++l) {
		const auto src = from + l * line;
		const auto dst = to + l * line;
		for (auto i = 0; i != count; ++i) {
			auto sum = KaraokeFilmColor();
			for (auto k = -whole - 1; k <= whole + 1; ++k) {
				const auto weight = (std::abs(k) > whole) ? part : 1.f;
				const auto &color = src[std::clamp(i + k, 0, count - 1) * step];
				sum.r += color.r * weight;
				sum.g += color.g * weight;
				sum.b += color.b * weight;
			}
			dst[i * step] = { sum.r * norm, sum.g * norm, sum.b * norm };
		}
	}
}

// How light becomes brightness on the film: 1 - exp(-x) with more contrast in the middle.
[[nodiscard]] float Develop(float light) {
	const auto x = std::max(light, 0.f);
	return 1.f - 1.f / (1.f + x + 0.48f * x * x + 0.235f * x * x * x);
}

} // namespace

std::optional<KaraokeShot> KaraokeShotFor(const QString &line) {
	const auto &stems = Stems();
	auto best = stems.size();
	auto word = QString();
	const auto check = [&] {
		if (word.isEmpty()) {
			return;
		}
		for (auto i = std::size_t(0); i != best; ++i) {
			const auto &stem = stems[i];
			if (stem.whole ? (word == stem.text) : word.startsWith(stem.text)) {
				best = i;
				break;
			}
		}
		word.clear();
	};
	for (const auto ch : line) {
		if (ch.isLetter()) {
			const auto lower = ch.toLower();
			word.append((lower == u'\u0451') ? QChar(u'\u0435') : lower);
		} else {
			check();
		}
	}
	check();
	return (best != stems.size()) ? std::make_optional(stems[best].shot) : std::nullopt;
}

std::vector<KaraokeCut> PlanKaraokeFilm(
		const std::vector<KaraokeFilmLine> &lines,
		std::int64_t duration,
		std::uint32_t seed) {
	auto shots = std::vector<std::optional<Shot>>();
	auto words = false;
	for (const auto &line : lines) {
		shots.push_back(KaraokeShotFor(line.text));
		words = words || !line.text.trimmed().isEmpty();
	}
	if (!words) {
		return {};
	}
	const auto pool = FillerShots(shots, seed);
	auto result = std::vector<KaraokeCut>();
	auto filler = true;
	auto next = std::size_t(seed >> 8);
	const auto cut = [&](std::int64_t at, Shot shot) {
		result.push_back({ at, shot, Hash(seed, std::uint32_t(result.size() + 1)) });
	};
	const auto fill = [&](std::int64_t at) {
		auto shot = pool[next++ % pool.size()];
		if (!result.empty() && result.back().shot == shot) {
			shot = pool[next++ % pool.size()];
		}
		cut(at, shot);
		filler = true;
	};
	const auto fillTill = [&](std::int64_t till) {
		while (till - result.back().at >= kMaxCut + kMinCut) {
			fill(result.back().at + kMaxCut);
		}
	};
	fill(0);
	for (auto i = std::size_t(0); i != lines.size(); ++i) {
		const auto at = std::max(lines[i].at, std::int64_t(0));
		fillTill(at);
		const auto passed = at - result.back().at;
		if (!shots[i]) {
			if (passed >= kMaxCut) {
				fill(at);
			}
		} else if (passed < kMinCut) {
			if (filler) {
				result.back().shot = *shots[i];
				filler = false;
			}
		} else if (*shots[i] != result.back().shot || passed >= kMaxCut) {
			cut(at, *shots[i]);
			filler = false;
		}
	}
	fillTill(duration);
	return result;
}

void KaraokeFilm::paint(
		KaraokeFilmCanvas &canvas,
		const KaraokeCut &cut,
		std::int64_t position) {
	canvas.width = _canvas.width;
	canvas.height = _canvas.height;
	PaintKaraokeShot(canvas, cut.shot, cut.seed, float(position - cut.at) / 1000.f);
	const auto light = LightOf(cut.shot);
	const auto width = canvas.width, height = canvas.height;
	_blur.resize(canvas.pixels.size());
	for (auto i = 0; i != 2; ++i) {
		BlurLines(canvas.pixels.data(), _blur.data(), 1, width, width, height, light.blur);
		BlurLines(_blur.data(), canvas.pixels.data(), width, height, 1, width, light.blur);
	}
	for (auto &color : canvas.pixels) {
		color = { color.r * light.gain, color.g * light.gain, color.b * light.gain };
	}
}

void FrostKaraokeFilm(QImage &image, QSize window, const std::vector<KaraokeFilmGlass> &glass) {
	if (glass.empty() || image.isNull() || window.isEmpty()) {
		return;
	}
	const auto sx = double(image.width()) / window.width();
	const auto sy = double(image.height()) / window.height();
	// Two box passes of 4 pixels at 240 lines, about as soft as the frost of the still background.
	const auto reach = std::max(1, int(std::lround(image.height() / 60.)));
	using Color = std::array<int, 3>;
	auto buffer = std::vector<Color>();
	auto line = std::vector<Color>();
	for (const auto &spot : glass) {
		const auto area = QRectF(
			spot.rect.x() * sx,
			spot.rect.y() * sy,
			spot.rect.width() * sx,
			spot.rect.height() * sy);
		const auto box = area.toAlignedRect().intersected(image.rect());
		if (box.isEmpty() || spot.frost <= 0.) {
			continue;
		}
		const auto margin = QMargins(2 * reach, 2 * reach, 2 * reach, 2 * reach);
		const auto source = box.marginsAdded(margin).intersected(image.rect());
		const auto w = source.width();
		const auto h = source.height();
		buffer.resize(std::size_t(w) * h);
		for (auto y = 0; y != h; ++y) {
			const auto from = reinterpret_cast<const QRgb*>(image.constScanLine(source.y() + y)) + source.x();
			for (auto x = 0; x != w; ++x) {
				buffer[y * w + x] = { qRed(from[x]), qGreen(from[x]), qBlue(from[x]) };
			}
		}
		const auto pass = [&](int start, int count, int step) {
			line.resize(count);
			for (auto i = 0; i != count; ++i) {
				line[i] = buffer[start + i * step];
			}
			const auto taps = 2 * reach + 1;
			auto sum = Color();
			for (auto k = -reach; k <= reach; ++k) {
				const auto &color = line[std::clamp(k, 0, count - 1)];
				sum = { sum[0] + color[0], sum[1] + color[1], sum[2] + color[2] };
			}
			for (auto i = 0; i != count; ++i) {
				buffer[start + i * step] = { sum[0] / taps, sum[1] / taps, sum[2] / taps };
				const auto &in = line[std::min(i + reach + 1, count - 1)];
				const auto &out = line[std::max(i - reach, 0)];
				sum = { sum[0] + in[0] - out[0], sum[1] + in[1] - out[1], sum[2] + in[2] - out[2] };
			}
		};
		for (auto round = 0; round != 2; ++round) {
			for (auto y = 0; y != h; ++y) {
				pass(y * w, w, 1);
			}
			for (auto x = 0; x != w; ++x) {
				pass(x, h, w);
			}
		}
		// Mixed in only inside the rounded plate, with a soft edge one pixel wide.
		const auto radius = std::min({ spot.radius * sy, area.width() / 2., area.height() / 2. });
		const auto center = area.center();
		const auto halfX = area.width() / 2. - radius;
		const auto halfY = area.height() / 2. - radius;
		for (auto y = box.top(); y <= box.bottom(); ++y) {
			const auto to = reinterpret_cast<QRgb*>(image.scanLine(y));
			const auto qy = std::abs(y + 0.5 - center.y()) - halfY;
			for (auto x = box.left(); x <= box.right(); ++x) {
				const auto qx = std::abs(x + 0.5 - center.x()) - halfX;
				const auto outside = std::hypot(std::max(qx, 0.), std::max(qy, 0.))
					+ std::min(std::max(qx, qy), 0.)
					- radius;
				const auto cover = std::clamp(0.5 - outside, 0., 1.) * spot.frost;
				if (cover <= 0.) {
					continue;
				}
				const auto &blurred = buffer[(y - source.y()) * w + (x - source.x())];
				const auto mix = [&](int was, int now) {
					return int(was + (now - was) * cover + 0.5);
				};
				to[x] = qRgb(
					mix(qRed(to[x]), blurred[0]),
					mix(qGreen(to[x]), blurred[1]),
					mix(qBlue(to[x]), blurred[2]));
			}
		}
	}
}

QImage KaraokeFilm::frame(
		const std::vector<KaraokeCut> &cuts,
		std::int64_t position,
		QSize window,
		const KaraokeFilmLook &look) {
	if (cuts.empty() || window.isEmpty()) {
		return QImage();
	}
	// WHY: the picture is stretched over the window, so it keeps the window's shape; a very wide one gets lower, not wider.
	const auto aspect = double(window.width()) / window.height();
	_canvas.height = std::clamp(int(kMaxWidth / aspect), 1, kHeight);
	_canvas.width = std::max(1, int(std::lround(_canvas.height * aspect)));
	const auto after = std::upper_bound(begin(cuts), end(cuts), position, [](std::int64_t at, const KaraokeCut &cut) {
		return at < cut.at;
	});
	const auto now = (after == begin(cuts)) ? after : (after - 1);
	paint(_canvas, *now, position);
	const auto age = position - now->at;
	if (now != begin(cuts) && age < kCrossfade) {
		paint(_previous, *(now - 1), position);
		const auto left = 1.f - float(age) / float(kCrossfade);
		for (auto i = std::size_t(0); i != _canvas.pixels.size(); ++i) {
			auto &to = _canvas.pixels[i];
			const auto &from = _previous.pixels[i];
			to = { to.r + (from.r - to.r) * left, to.g + (from.g - to.g) * left, to.b + (from.b - to.b) * left };
		}
	}
	const auto width = _canvas.width, height = _canvas.height;
	const auto noise = KaraokeFilmNoise();
	const auto tick = std::uint32_t(position / 42);
	const auto sat = look.saturation;
	const auto tint = std::min(sat, 1.f);
	const auto toned = [&](float value, float lightness, float curve, float color) {
		const auto own = (lightness + (value - lightness) * sat) * curve;
		return own * (1.f - tint + tint * color) + tint * 0.045f * color;
	};
	auto result = QImage(width, height, QImage::Format_RGB32);
	for (auto y = 0; y != height; ++y) {
		const auto line = reinterpret_cast<QRgb*>(result.scanLine(y));
		const auto v = float(y) / float(height) - 0.5f;
		for (auto x = 0; x != width; ++x) {
			const auto &color = _canvas.pixels[y * width + x];
			const auto u = float(x) / float(width) - 0.5f;
			const auto r = Develop(color.r), g = Develop(color.g), b = Develop(color.b);
			const auto l = r * 0.3f + g * 0.55f + b * 0.15f;
			const auto curve = 0.45f + 0.55f * l * (3.f - 2.f * l);
			const auto light = look.light * (1.f - 1.15f * (u * u + v * v)) * 255.f;
			const auto grain = (noise[(x * 7 + y * 1013 + tick * 7919) & (kKaraokeFilmNoiseSize - 1)] - 0.5f) * 5.6f;
			const auto channel = [&](float value) {
				return int(std::clamp(value * light + grain, 0.f, 255.f));
			};
			line[x] = qRgb(
				channel(toned(r, l, curve, look.tint.r)),
				channel(toned(g, l, curve, look.tint.g)),
				channel(toned(b, l, curve, look.tint.b)));
		}
	}
	return result;
}

} // namespace WhiteUi
