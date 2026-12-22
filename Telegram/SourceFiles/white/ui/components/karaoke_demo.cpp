/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/ui/components/karaoke_demo.h"

#include "ui/image/image_prepare.h"
#include "ui/ui_utility.h"

#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <cmath>

namespace WhiteUi {
namespace {

using namespace White::Ui;

constexpr auto kDuration = std::int64_t(45000);
constexpr auto kChorusStart = std::int64_t(22500);
constexpr auto kChorusEnd = std::int64_t(36000);
constexpr auto kBeatMs = 480.;
constexpr auto kFrameMs = 40.;
constexpr auto kBands = 24;
constexpr auto kCoverSize = 640;
constexpr auto kPi = 3.14159265358979323846;

struct DemoLine {
	std::int64_t from = 0;
	std::int64_t till = 0;
	const char *text = nullptr;
};

// The words are picked so that the word effects, the widgets and the pause between the lines all show up.
constexpr auto kLines = std::array{
	DemoLine{ 700, 3400, "Город гаснет, но музыка не спит" },
	DemoLine{ 3800, 6700, "Сердце бьётся быстрее огня" },
	DemoLine{ 7100, 10200, "Лови каждое слово на свет" },
	DemoLine{ 10600, 13800, "Сто шагов до тебя, я рядом" },
	DemoLine{ 14200, 17400, "Поезд мчится сквозь снег и туман" },
	DemoLine{ 22500, 25600, "Мой цветок не боится зимы" },
	DemoLine{ 25900, 29000, "Мы летим, и нам некуда падать" },
	DemoLine{ 29300, 32400, "Сохрани эту ночь навсегда" },
	DemoLine{ 32700, 35900, "Я люблю тишину между нами" },
	DemoLine{ 36600, 40000, "Слёзы высохнут, будет рассвет" },
	DemoLine{ 40400, 44000, "И мы начнём сначала" },
};

[[nodiscard]] Lyrics::Line MakeLine(const DemoLine &demo) {
	auto result = Lyrics::Line{
		.ms = demo.from,
		.endMs = demo.till,
		.text = QString::fromUtf8(demo.text),
	};
	const auto parts = result.text.split(QChar(u' '));
	auto letters = 0;
	for (const auto &part : parts) {
		letters += int(part.size()) + 1;
	}
	auto passed = 0;
	const auto at = [&](int count) {
		return demo.from + (demo.till - demo.from) * count / letters;
	};
	for (auto i = 0; i != int(parts.size()); ++i) {
		const auto next = passed + int(parts[i].size()) + 1;
		result.words.push_back({
			.startMs = at(passed),
			.endMs = at(next),
			.text = parts[i] + ((i + 1 < parts.size()) ? u" "_q : QString()),
		});
		passed = next;
	}
	return result;
}

[[nodiscard]] Lyrics::Data MakeLyrics() {
	auto result = Lyrics::Data();
	result.hasData = result.synced = result.wordSynced = true;
	for (const auto &line : kLines) {
		result.lines.push_back(MakeLine(line));
	}
	return result;
}

[[nodiscard]] std::shared_ptr<const Analysis::Result> MakeAnalysis() {
	auto result = std::make_shared<Analysis::Result>();
	result->ok = true;
	result->durationMs = kDuration;
	result->frameMs = kFrameMs;
	result->bpm = 60000. / kBeatMs;
	result->confidence = 1.;
	result->bands = kBands;
	result->chorus = { { kChorusStart, kChorusEnd } };
	for (auto at = 0.; at < kDuration; at += kBeatMs) {
		result->beats.push_back(std::int64_t(at));
	}
	const auto byte = [](double value) {
		return std::uint8_t(std::lround(255. * std::clamp(value, 0., 1.)));
	};
	const auto frames = int(kDuration / kFrameMs);
	for (auto i = 0; i != frames; ++i) {
		const auto ms = i * kFrameMs;
		const auto chorus = (ms >= kChorusStart && ms < kChorusEnd);
		const auto quiet = (ms >= 17400. && ms < kChorusStart);
		const auto level = chorus ? 0.95 : quiet ? 0.25 : 0.55;
		const auto beat = std::exp(-std::fmod(ms, kBeatMs) / 130.);
		result->pulse.push_back(byte(level * beat));
		result->energy.push_back(byte(level * (0.82 + 0.18 * beat)));
		for (auto band = 0; band != kBands; ++band) {
			const auto share = band / double(kBands - 1);
			const auto wave = 0.5 + 0.5 * std::sin(ms / (190. + 23. * (band % 7)) + band * 1.7);
			const auto kick = (1. - share) * beat;
			result->spectrum.push_back(byte(
				level * (0.25 + 0.45 * wave * (1. - 0.5 * share) + 0.5 * kick)));
		}
	}
	return result;
}

// Dusk over the sea: enough colour for the tones, the glass and the glow to be seen.
[[nodiscard]] QImage PaintCover() {
	const auto size = double(kCoverSize);
	auto result = QImage(kCoverSize, kCoverSize, QImage::Format_ARGB32_Premultiplied);
	auto p = QPainter(&result);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);

	auto sky = QLinearGradient(0., 0., 0., size);
	sky.setColorAt(0., QColor(34, 22, 92));
	sky.setColorAt(0.38, QColor(118, 48, 168));
	sky.setColorAt(0.62, QColor(240, 92, 132));
	sky.setColorAt(0.78, QColor(255, 172, 104));
	p.fillRect(result.rect(), sky);

	for (auto i = 0; i != 46; ++i) {
		const auto x = std::fmod(i * 0.61803398875, 1.) * size;
		const auto y = std::fmod(i * 0.35410196625, 1.) * size * 0.42;
		const auto radius = 1. + 1.7 * std::fmod(i * 0.7548776662, 1.);
		p.setBrush(QColor(255, 255, 255, 60 + (i * 37) % 150));
		p.drawEllipse(QPointF(x, y), radius, radius);
	}

	const auto sun = QPointF(size * 0.5, size * 0.6);
	auto halo = QRadialGradient(sun, size * 0.46);
	halo.setColorAt(0., QColor(255, 236, 190, 190));
	halo.setColorAt(0.42, QColor(255, 190, 150, 70));
	halo.setColorAt(1., QColor(255, 160, 140, 0));
	p.setBrush(halo);
	p.drawEllipse(sun, size * 0.46, size * 0.46);
	auto disc = QLinearGradient(0., sun.y() - size * 0.19, 0., sun.y() + size * 0.19);
	disc.setColorAt(0., QColor(255, 246, 214));
	disc.setColorAt(1., QColor(255, 140, 120));
	p.setBrush(disc);
	p.drawEllipse(sun, size * 0.19, size * 0.19);

	const auto wave = [&](double top, double height, double phase, QColor color) {
		auto path = QPainterPath(QPointF(0., size));
		path.lineTo(0., top);
		for (auto x = 0.; x <= size; x += 8.) {
			path.lineTo(x, top + height * std::sin(x / size * 2. * kPi * 1.3 + phase));
		}
		path.lineTo(size, size);
		path.closeSubpath();
		p.setBrush(color);
		p.drawPath(path);
	};
	wave(size * 0.66, size * 0.022, 0.4, QColor(170, 58, 140));
	wave(size * 0.74, size * 0.028, 2.1, QColor(104, 38, 128));
	wave(size * 0.83, size * 0.032, 3.9, QColor(56, 24, 98));
	wave(size * 0.92, size * 0.026, 5.4, QColor(24, 14, 56));
	return result;
}

} // namespace

KaraokeDemo MakeKaraokeDemo() {
	auto cover = PaintCover();
	auto blurred = Images::BlurLargeImage(
		cover.scaled(160, 160, Qt::IgnoreAspectRatio, Qt::SmoothTransformation),
		12);
	auto result = KaraokeDemo{
		.artist = u"Whitegram"_q,
		.title = QString::fromUtf8("Демо-трек"),
		.cover = Ui::PixmapFromImage(std::move(cover)),
		.blurred = Ui::PixmapFromImage(std::move(blurred)),
		.accent = QColor(240, 92, 132),
		.lyrics = MakeLyrics(),
		.analysis = MakeAnalysis(),
		.duration = kDuration,
	};
	result.weather.ok = true;
	result.weather.city = QString::fromUtf8("Москва");
	result.weather.temperature = -4.;
	result.weather.feels = -9.;
	result.weather.code = 73;
	result.weather.humidity = 84;
	for (auto i = 0; i != 8; ++i) {
		result.weather.hours.push_back({
			.hour = (18 + i) % 24,
			.temperature = -4. - i * 0.6,
			.code = (i % 3) ? 73 : 3,
		});
	}
	return result;
}

} // namespace WhiteUi
