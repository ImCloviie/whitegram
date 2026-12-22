// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/chess_edit_sky.h"

#include "white/features/mini_games/chess_edit_plan.h"
#include "white/features/mini_games/chess_edit_tools.h"

#include <QtGui/QLinearGradient>
#include <QtGui/QPainterPath>
#include <QtGui/QQuaternion>
#include <QtGui/QVector3D>

#include <future>

namespace WhiteFeatures::MiniGames::Chess {
namespace {

constexpr auto kCloudWide = 480;
constexpr auto kCloudTall = 300;
constexpr auto kOctaves = 5;
constexpr auto kPuffs = 3;
constexpr auto kCloudSeeds = std::array{ 43, 23, 33, 3 };
constexpr auto kSolidSize = 384;
constexpr auto kThickness = 0.2;
constexpr auto kMostMoments = 20;
constexpr auto kSparks = 16;
constexpr auto kLast = int(kBlows.size()) - 1;

// Where the camera goes after a blow, the angles are in degrees.
struct Pose {
	float64 yaw = 0.;
	float64 pitch = 0.;
	float64 roll = 0.;
	float64 distance = 0.; // In sizes of the king.
	float64 zoom = 1.;
	QPointF aim;
};

constexpr auto kWide = 12.5;
const auto kPoses = std::array<Pose, kBlows.size() + 1>{ {
	{ 0., 0., -5., kWide, 1., { 0.4, -0.6 } },
	{ 3., 13., 6., 6.6, 1., { 0.2, 0. } },
	{ -3., -1., -4., 6., 1., { -0.2, 0.1 } },
	{ -15., 2., -9., 6.6, 1., { -0.5, 0. } },
	{ 17., 4., 8., 5.8, 1., { 0.3, 0.1 } },
	{ 8., -3., -13., 7., 1.55, { 0.1, -0.5 } },
	{ -2., 1., 0., 6.4, 1., { -0.5, 0. } },
} };

// The way of the piece through the king, on the screen.
const auto kWays = std::array<QPointF, kBlows.size()>{ {
	{ 0.16, 1. },
	{ 1., -0.16 },
	{ -1., 0.24 },
	{ 1., 0.22 },
	{ 0.72, -0.7 },
	{ -1., 0. },
} };

// How the king is turned when the spin of a blow is over, in degrees.
struct Turn {
	float64 yaw = 0.;
	float64 pitch = 0.;
	float64 roll = 0.;
};
const auto kTurns = std::array<Turn, kBlows.size() + 1>{ {
	{ -14., 0., -4. },
	{ 360. + 52., 24., 38. },
	{ 720. + 24., -360. - 14., -12. },
	{ 360. - 48., -360. + 20., -40. },
	{ 720. + 40., -720. - 22., 30. },
	{ 360. - 30., -720. + 52., -360. - 24. },
	{ 360. + 18., -720. + 16., -360. - 8. },
} };

struct Cloud {
	int image = 0;
	QVector3D place;
	float64 size = 0.;
	float64 opacity = 1.;
};
const auto kFarClouds = std::array{
	Cloud{ 2, { -2.2f, -13.f, 30.f }, 8., 0.75 },
	Cloud{ 1, { 26.f, -7.f, 28.f }, 17., 0.8 },
	Cloud{ 3, { -30.f, 7.f, 27.f }, 18., 0.5 },
	Cloud{ 2, { 15.f, 13.f, 24.f }, 13., 0.35 },
	Cloud{ 1, { 11.2f, -4.4f, 17.f }, 9., 0.9 },
	Cloud{ 0, { -9.4f, -3.4f, 14.f }, 13.5, 0.95 },
	Cloud{ 3, { -3.f, -15.f, 19.f }, 14., 0.5 },
};
const auto kCloseClouds = std::array{
	Cloud{ 3, { 4.6f, 3.6f, -1.4f }, 6., 0.16 },
	Cloud{ 0, { -5.f, 4.2f, -0.6f }, 7., 0.14 },
};
const auto kMoon = QVector3D(0.19f, -0.17f, 1.f) * 400.f;

[[nodiscard]] float64 Noise(float64 x, float64 y, int seed) {
	const auto left = int(std::floor(x));
	const auto top = int(std::floor(y));
	const auto dx = Smooth(x - left);
	const auto dy = Smooth(y - top);
	const auto at = [&](int i, int k) {
		return Rand(left + i + seed * 977, top + k + seed * 131);
	};
	return Mix(
		Mix(at(0, 0), at(1, 0), dx),
		Mix(at(0, 1), at(1, 1), dx),
		dy);
}

// Several noises, each is finer and turned, so no lines are seen in it.
[[nodiscard]] float64 Mist(float64 x, float64 y, int seed) {
	auto result = 0.;
	auto power = 0.5;
	for (auto i = 0; i != kOctaves; ++i) {
		result += power * Noise(x, y, seed + i);
		power /= 2.;
		const auto was = x;
		x = 1.6 * was + 1.2 * y;
		y = -1.2 * was + 1.6 * y;
	}
	return result - 0.5;
}

// The squared distance to the nearest of the scattered points.
[[nodiscard]] float64 Cells(float64 x, float64 y, int seed) {
	const auto left = int(std::floor(x));
	const auto top = int(std::floor(y));
	auto result = 9.;
	for (auto i = left - 1; i != left + 2; ++i) {
		for (auto k = top - 1; k != top + 2; ++k) {
			const auto dx = i + Rand(i + seed * 977, k) - x;
			const auto dy = k + Rand(i, k + seed * 613) - y;
			result = std::min(result, dx * dx + dy * dy);
		}
	}
	return result;
}

// Round puffs with torn edges, lit by the moon from above.
[[nodiscard]] QImage MakeSkyCloud(int seed) {
	auto depth = std::vector<float>(kCloudWide * kCloudTall);
	for (auto y = 0; y != kCloudTall; ++y) {
		for (auto x = 0; x != kCloudWide; ++x) {
			const auto wind = Mist(x / 70., y / 70., seed + 40);
			const auto gust = Mist(x / 70. + 9., y / 70. + 5., seed + 50);
			auto puffs = 0.;
			auto power = 0.56;
			auto scale = 1. / 74.;
			for (auto i = 0; i != kPuffs; ++i) {
				const auto cell = Cells(
					(x + wind * 46.) * scale,
					(y + gust * 46.) * scale,
					seed + i);
				puffs += power * (1. - Clamp(cell * 1.15));
				power /= 2.;
				scale *= 2.15;
			}
			const auto across = 2. * x / kCloudWide - 1.;
			const auto down = 2. * y / kCloudTall - 1.18;
			// Flat below, with hills above.
			const auto hill = (Noise(x / 95., 0., seed + 70) - 0.5)
				* 0.5 * Clamp(-down * 4.);
			const auto rise = down + hill;
			const auto body = 1. - 1.35 * across * across
				- ((down > 0.) ? (5.5 * down * down) : (1.25 * rise * rise));
			depth[y * kCloudWide + x] = float(
				0.95 * body + 1.15 * (puffs - 0.5) + 0.7 * wind - 0.36);
		}
	}
	const auto at = [&](int x, int y) {
		const auto column = std::clamp(x, 0, kCloudWide - 1);
		const auto row = std::clamp(y, 0, kCloudTall - 1);
		return float64(depth[row * kCloudWide + column]);
	};
	auto result = QImage(
		kCloudWide,
		kCloudTall,
		QImage::Format_ARGB32_Premultiplied);
	for (auto y = 0; y != kCloudTall; ++y) {
		const auto line = reinterpret_cast<QRgb*>(result.scanLine(y));
		for (auto x = 0; x != kCloudWide; ++x) {
			const auto here = at(x, y);
			const auto alpha = Smooth(here / 0.3);
			const auto slope = (here - at(x + 4, y - 6)) * 0.95
				+ (here - at(x + 13, y - 19)) * 0.55;
			const auto low = Clamp(float64(y) / kCloudTall - 0.25);
			const auto light = Clamp(0.6 + slope - 0.55 * std::pow(low, 1.5));
			const auto value = int((30. + 196. * light) * alpha);
			const auto cold = std::min(int(value * 1.03), int(255 * alpha));
			line[x] = qRgba(value, value, cold, int(255 * alpha));
		}
	}
	return result;
}

[[nodiscard]] QImage Toned(const QImage &image, QColor color) {
	auto result = image;
	auto p = QPainter(&result);
	p.setCompositionMode(QPainter::CompositionMode_SourceIn);
	p.fillRect(result.rect(), color);
	return result;
}

// The night has no colors but the cold light of the moon.
[[nodiscard]] QImage Moonlit(const QImage &image) {
	auto result = image.convertToFormat(
		QImage::Format_ARGB32_Premultiplied);
	for (auto y = 0; y != result.height(); ++y) {
		const auto line = reinterpret_cast<QRgb*>(result.scanLine(y));
		for (auto x = 0; x != result.width(); ++x) {
			const auto alpha = qAlpha(line[x]);
			const auto gray = qGray(line[x]);
			const auto cold = std::min(gray + gray / 14, alpha);
			line[x] = qRgba(gray, gray, cold, alpha);
		}
	}
	return result;
}

// The light of a lamp in a mist, it has no edge at all.
void Shine(
		QPainter &p,
		QPointF center,
		float64 radius,
		QColor color,
		float64 sharp = 4.) {
	constexpr auto kStops = 20;
	auto gradient = QRadialGradient(center, radius);
	for (auto i = 0; i <= kStops; ++i) {
		const auto at = float64(i) / kStops;
		const auto fade = std::exp(-sharp * at * at) * (1. - Smooth(at));
		gradient.setColorAt(at, Alpha(color, fade));
	}
	const auto side = QSizeF(2. * radius, 2. * radius);
	p.fillRect(QRectF(center - QPointF(radius, radius), side), gradient);
}

// The part of a way that is behind, fast at first.
[[nodiscard]] float64 Spent(float64 passed, float64 speed) {
	return 1. - std::exp(-std::max(passed, 0.) * speed);
}

[[nodiscard]] QQuaternion Turned(float64 yaw, float64 pitch, float64 roll) {
	return QQuaternion::fromAxisAndAngle(0.f, 0.f, 1.f, float(roll))
		* QQuaternion::fromAxisAndAngle(1.f, 0.f, 0.f, float(pitch))
		* QQuaternion::fromAxisAndAngle(0.f, 1.f, 0.f, float(yaw));
}

} // namespace

struct EditSky::View {
	QVector3D eye;
	QQuaternion turn;
	float64 focus = 0.;
	QPointF middle;
	float64 roll = 0.;

	[[nodiscard]] QVector3D toCamera(QVector3D point) const {
		return turn.conjugated().rotatedVector(point - eye);
	}
	[[nodiscard]] QPointF toScreen(QVector3D point) const {
		const auto seen = toCamera(point);
		return middle + QPointF(seen.x(), seen.y()) * focus / seen.z();
	}
};

struct EditSky::Flight {
	QVector3D place;
	QQuaternion turn;
	float64 size = 1.;
};

SkyClouds MakeSkyClouds() {
	auto parts = std::vector<std::future<QImage>>();
	for (const auto seed : kCloudSeeds) {
		parts.push_back(std::async(std::launch::async, MakeSkyCloud, seed));
	}
	auto result = SkyClouds();
	ranges::transform(parts, result.begin(), &std::future<QImage>::get);
	return result;
}

SkySolid MakeSkySolid(const QImage &figure) {
	auto result = SkySolid();
	auto side = kSolidSize;
	const auto moonlit = Moonlit(figure);
	for (auto &level : result.levels) {
		level.face = moonlit.scaled(
			side,
			side,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
		level.edge = Toned(level.face, QColor(0xB4, 0xB6, 0xC4));
		level.core = Toned(level.face, QColor(0x1E, 0x1E, 0x25));
		level.shine = Toned(level.face, Qt::white);
		level.shade = Toned(level.face, Qt::black);
		side /= 2;
	}
	return result;
}

EditSky::EditSky(SkyClouds clouds, SkySolid king, SkySolid piece)
: _clouds(std::move(clouds))
, _king(std::move(king))
, _piece(std::move(piece)) {
}

EditSky::View EditSky::viewAt(float64 beat, QSizeF size) const {
	auto pose = kPoses[0];
	pose.distance -= 0.9 * std::max(beat - kSkyAt, 0.);
	auto shake = QPointF();
	for (auto i = 0; i <= kLast; ++i) {
		const auto passed = beat - kBlows[i];
		if (passed <= 0.) {
			break;
		}
		// It rushes to the next place and still creeps there.
		const auto &next = kPoses[i + 1];
		const auto part = 1.
			- std::exp(-4.6 * passed) * std::cos(2.4 * passed);
		const auto creep = (i == kLast) ? 0.35 : 1.;
		pose.yaw = Mix(pose.yaw, next.yaw, part) + creep * 1.1 * passed;
		pose.pitch = Mix(pose.pitch, next.pitch, part);
		pose.roll = Mix(pose.roll, next.roll, part)
			+ creep * ((i % 2) ? 1.6 : -1.6) * passed;
		pose.distance = Mix(pose.distance, next.distance, part)
			- creep * 0.25 * passed;
		pose.zoom = Mix(pose.zoom, next.zoom, part);
		pose.aim = Mix(pose.aim, next.aim, part);
		const auto force = 0.12 * std::exp(-passed * 5.);
		shake += QPointF(
			std::sin(passed * 38.) * force,
			std::cos(passed * 31.) * force);
	}
	auto result = View();
	result.turn = QQuaternion::fromAxisAndAngle(
		0.f,
		1.f,
		0.f,
		float(pose.yaw)) * QQuaternion::fromAxisAndAngle(
			1.f,
			0.f,
			0.f,
			float(-pose.pitch)) * QQuaternion::fromAxisAndAngle(
				0.f,
				0.f,
				1.f,
				float(-pose.roll));
	const auto aim = pose.aim + shake;
	result.eye = QVector3D(float(aim.x()), float(aim.y()), 0.f)
		+ result.turn.rotatedVector({ 0.f, 0.f, float(-pose.distance) });
	result.focus = size.width() * pose.zoom;
	result.middle = QPointF(size.width() / 2., size.height() / 2.);
	result.roll = pose.roll;
	return result;
}

EditSky::Flight EditSky::kingAt(float64 beat) const {
	auto turn = kTurns[0];
	auto place = QPointF(0., 0.05 * std::sin(beat * 1.6));
	turn.yaw += 5. * (beat - kSkyAt);
	for (auto i = 0; i <= kLast; ++i) {
		const auto passed = beat - kBlows[i];
		if (passed <= 0.) {
			break;
		}
		const auto last = (i == kLast);
		const auto part = Spent(passed, last ? 1.1 : 2.3);
		const auto &next = kTurns[i + 1];
		turn.yaw = Mix(turn.yaw, next.yaw, part) + 7. * passed;
		turn.pitch = Mix(turn.pitch, next.pitch, part);
		turn.roll = Mix(turn.roll, next.roll, part) - 4. * passed;
		// The blow carries it along, then it hangs again.
		const auto pull = 3.4 * passed * std::exp(1. - 3.4 * passed);
		place += kWays[i] * (last ? 0.12 : 0.55) * pull;
	}
	return {
		.place = QVector3D(float(place.x()), float(place.y()), 0.f),
		.turn = Turned(turn.yaw, turn.pitch, turn.roll),
	};
}

EditSky::Flight EditSky::pieceAt(float64 beat) const {
	const auto next = int(std::upper_bound(
		kBlows.begin(),
		kBlows.end(),
		beat) - kBlows.begin());
	const auto angle = [](QPointF way) {
		return std::atan2(way.y(), way.x());
	};
	if (next > kLast) {
		// It stops behind the king with the beam in its back.
		const auto passed = beat - kBlows[kLast];
		const auto way = 2.1 * Spent(passed, 7.) + 0.07 * passed;
		return {
			.place = QVector3D(float(-way), 0.f, -0.1f),
			.turn = Turned(
				-22. + 8. * Spent(passed, 1.),
				6.,
				-14. + 3. * passed),
			.size = 1.12,
		};
	}
	const auto first = (next == 0);
	const auto till = kBlows[next];
	const auto from = first ? (till - 2.) : kBlows[next - 1];
	const auto length = till - from;
	const auto part = (beat - from) / length;
	// Away from the king, a pause in the distance, and back through it.
	const auto reach = std::min(1.6 + 2. * length, 5.2);
	const auto edge = std::pow(std::abs(2. * part - 1.), 4.);
	const auto radius = reach * (1. - edge);
	const auto come = angle(-kWays[next]);
	const auto leave = first ? come : angle(kWays[next - 1]);
	const auto turn = std::remainder(come - leave, 2. * M_PI);
	const auto now = leave + turn * Smooth((part - 0.12) / 0.76);
	const auto away = std::sin(M_PI * Clamp(part));
	const auto side = (next % 2) ? 1. : -1.;
	return {
		.place = QVector3D(
			float(std::cos(now) * radius),
			float(std::sin(now) * radius),
			float(4.6 * away)),
		.turn = Turned(
			side * 62. * std::sin(2. * M_PI * part),
			26. * away,
			side * (360. * Smooth(part) - 14.)),
		.size = 1.12,
	};
}

void EditSky::paint(QImage &frame, float64 beat, float64 shutter) const {
	const auto size = QSizeF(frame.size());
	const auto was = beat - shutter;
	const auto shift = [&](QVector3D now, QVector3D before) {
		const auto way = viewAt(beat, size).toScreen(now)
			- viewAt(was, size).toScreen(before);
		return std::hypot(way.x(), way.y());
	};
	const auto moved = std::max({
		shift(pieceAt(beat).place, pieceAt(was).place),
		shift(kingAt(beat).place, kingAt(was).place),
		shift(kMoon, kMoon),
	});
	const auto step = size.width() * 0.008;
	const auto count = std::clamp(int(moved / step) + 1, 1, kMostMoments);
	if (count == 1) {
		paintMoment(frame, beat);
		return;
	}
	// Everything fast is smeared: the frame is a mean of several moments.
	const auto total = std::size_t(frame.width()) * frame.height() * 4;
	auto sums = std::vector<uint16>(total);
	for (auto i = 0; i != count; ++i) {
		paintMoment(frame, beat - shutter * i / count);
		const auto bits = frame.constBits();
		for (auto k = std::size_t(0); k != total; ++k) {
			sums[k] += bits[k];
		}
	}
	const auto bits = frame.bits();
	for (auto k = std::size_t(0); k != total; ++k) {
		bits[k] = uchar((sums[k] + count / 2) / count);
	}
}

void EditSky::paintMoment(QImage &frame, float64 beat) const {
	auto p = QPainter(&frame);
	p.setRenderHints(QPainter::Antialiasing
		| QPainter::SmoothPixmapTransform);
	const auto size = QSizeF(frame.size());
	auto night = QLinearGradient(0., 0., 0., size.height());
	night.setColorAt(0., QColor(0x11, 0x12, 0x17));
	night.setColorAt(0.6, QColor(0x08, 0x08, 0x0B));
	night.setColorAt(1., QColor(0x02, 0x02, 0x03));
	p.fillRect(QRectF(QPointF(), size), night);

	const auto view = viewAt(beat, size);
	paintMoon(p, view);
	paintClouds(p, view, beat, false);
	const auto piece = pieceAt(beat);
	const auto behind = piece.place.z() > 0.f;
	if (behind) {
		paintSolid(p, view, _piece, piece);
	}
	paintKing(p, view, beat);
	paintBeam(p, view, beat);
	if (!behind) {
		paintSolid(p, view, _piece, piece);
	}
	paintBlow(p, view, beat);
	paintClouds(p, view, beat, true);
}

void EditSky::paintMoon(QPainter &p, const View &view) const {
	const auto center = view.toScreen(kMoon);
	const auto light = [&](float64 radius, float64 power, float64 sharp) {
		const auto color = QColor(0xEE, 0xF0, 0xFF);
		Shine(p, center, view.focus * radius, Alpha(color, power), sharp);
	};
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	light(0.95, 0.19, 5.);
	light(0.30, 0.54, 4.);
	light(0.105, 1., 1.6);
	light(0.075, 1., 0.4);
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
}

void EditSky::paintClouds(
		QPainter &p,
		const View &view,
		float64 beat,
		bool close) const {
	const auto passed = beat - kSkyAt;
	const auto paint = [&](const Cloud &cloud) {
		// The king falls, the clouds go up past him.
		const auto drift = QVector3D(
			float(0.09 * passed),
			float((close ? -0.55 : -0.12) * passed),
			0.f);
		const auto seen = view.toCamera(cloud.place + drift);
		if (seen.z() < 1.f) {
			return;
		}
		const auto center = view.middle
			+ QPointF(seen.x(), seen.y()) * view.focus / seen.z();
		const auto wide = cloud.size * view.focus / seen.z();
		const auto tall = wide * kCloudTall / kCloudWide;
		p.save();
		p.setOpacity(cloud.opacity);
		p.translate(center);
		p.rotate(view.roll);
		p.drawImage(
			QRectF(-wide / 2., -tall / 2., wide, tall),
			_clouds[cloud.image]);
		p.restore();
	};
	if (close) {
		ranges::for_each(kCloseClouds, paint);
	} else {
		ranges::for_each(kFarClouds, paint);
	}
}

void EditSky::paintSolid(
		QPainter &p,
		const View &view,
		const SkySolid &solid,
		const Flight &flight) const {
	const auto center = view.toCamera(flight.place);
	if (center.z() < 1.f) {
		return;
	}
	const auto turn = view.turn.conjugated() * flight.turn;
	const auto size = float(flight.size);
	const auto right = turn.rotatedVector({ 1.f, 0.f, 0.f }) * size;
	const auto down = turn.rotatedVector({ 0.f, 1.f, 0.f }) * size;
	const auto deep = turn.rotatedVector({ 0.f, 0.f, 1.f });
	const auto pixels = size * view.focus / center.z();
	auto index = 0;
	while (index + 1 < int(solid.levels.size())
		&& (kSolidSize >> (index + 1)) >= pixels) {
		++index;
	}
	const auto &level = solid.levels[index];
	const auto was = p.transform();
	const auto middle = view.middle;
	const auto place = [&](float64 depth) {
		// A flat layer of the body as the camera sees it.
		const auto at = center + deep * float(depth * size);
		const auto scale = 1. / center.z();
		const auto row = [&](QVector3D v) {
			return std::array{
				(view.focus * v.x() + middle.x() * v.z()) * scale,
				(view.focus * v.y() + middle.y() * v.z()) * scale,
				v.z() * scale,
			};
		};
		const auto a = row(right);
		const auto b = row(down);
		const auto c = row(at);
		p.setTransform(QTransform(
			a[0], a[1], a[2],
			b[0], b[1], b[2],
			c[0], c[1], c[2]) * was);
	};
	const auto rect = QRectF(-0.5, -0.5, 1., 1.);
	const auto opacity = p.opacity();
	const auto rear = (deep.z() > 0.f) ? 1. : -1.;
	const auto count = std::clamp(int(pixels * kThickness / 1.6), 6, 28);
	for (auto i = 0; i != count; ++i) {
		const auto part = float64(i) / count;
		place(rear * kThickness * (0.5 - part));
		const auto rim = (i < 1 + count / 9) || (i + 1 + count / 9 >= count);
		// The side is lit more and more towards the camera.
		p.drawImage(rect, level.core);
		p.setOpacity(opacity * ((rim ? 0.6 : 0.26) + 0.4 * part));
		p.drawImage(rect, level.edge);
		p.setOpacity(opacity);
	}
	place(-rear * kThickness * 0.5);
	p.drawImage(rect, level.face);
	// The side of the body that looks at the light is brighter.
	const auto normal = deep * float(-rear);
	static const auto kLight = QVector3D(0.42f, -0.5f, -0.76f).normalized();
	const auto lit = Clamp(QVector3D::dotProduct(normal, kLight));
	p.setOpacity(opacity * 0.4 * (1. - Smooth(lit * 1.25)));
	p.drawImage(rect, level.shade);
	p.setOpacity(opacity * 0.75 * std::pow(lit, 26.));
	p.drawImage(rect, level.shine);
	p.setOpacity(opacity);
	p.setTransform(was);
}

void EditSky::paintKing(
		QPainter &p,
		const View &view,
		float64 beat) const {
	const auto king = kingAt(beat);
	const auto center = view.toScreen(king.place);
	const auto unit = view.focus / view.toCamera(king.place).z();
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	Shine(p, center, unit * 2.2, QColor(0xB8, 0xC4, 0xF0, 44));
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
	const auto passed = beat - kBlows[kLast];
	if (passed <= 0.) {
		paintSolid(p, view, _king, king);
		return;
	}
	// Cut in two, the halves slowly part.
	const auto line = view.toScreen({});
	const auto apart = unit * (0.07 * Spent(passed, 6.) + 0.06 * passed);
	for (const auto side : { -1., 1. }) {
		p.save();
		p.translate(line);
		p.translate(side * apart * 0.7, side * apart);
		p.rotate(side * (3. * Spent(passed, 2.) + 2.2 * passed));
		const auto wide = 4. * unit;
		p.setClipRect(
			QRectF(-wide, (side < 0.) ? -wide : 0., 2. * wide, wide),
			Qt::IntersectClip);
		p.translate(-line);
		paintSolid(p, view, _king, king);
		p.restore();
	}
}

void EditSky::paintBeam(
		QPainter &p,
		const View &view,
		float64 beat) const {
	const auto passed = beat - kBlows[kLast];
	if (passed <= 0.) {
		return;
	}
	const auto from = view.toScreen({ 9.f, 0.f, 0.f });
	const auto till = view.toScreen(pieceAt(beat).place);
	const auto unit = view.focus / view.toCamera({}).z();
	const auto way = till - from;
	const auto length = std::hypot(way.x(), way.y());
	const auto side = QPointF(-way.y(), way.x()) / std::max(length, 1.);
	const auto power = 0.62 + 0.38 * std::exp(-2. * passed);
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	p.setPen(Qt::NoPen);
	// Thin where it comes from, wide at the piece.
	for (const auto &[wide, alpha] : {
			std::pair(0.42, 0.07),
			std::pair(0.24, 0.13),
			std::pair(0.13, 0.3),
			std::pair(0.065, 1.) }) {
		const auto half = side * (unit * wide * power / 2.);
		p.setBrush(QColor(0xF2, 0xF5, 0xFF, int(255 * alpha)));
		p.drawPolygon(QPolygonF({
			from - half * 0.12,
			till - half,
			till + half,
			from + half * 0.12,
		}));
	}
	Shine(p, till, unit * 3., Alpha(QColor(0xE8, 0xEC, 0xFF), 0.5 * power));
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
}

void EditSky::paintBlow(
		QPainter &p,
		const View &view,
		float64 beat) const {
	const auto next = std::upper_bound(kBlows.begin(), kBlows.end(), beat);
	const auto index = int(next - kBlows.begin()) - 1;
	if (index < 0) {
		return;
	}
	const auto passed = beat - kBlows[index];
	const auto power = std::exp(-6.5 * passed);
	if (power < 0.02) {
		return;
	}
	const auto last = (index == kLast);
	const auto unit = view.focus / view.toCamera({}).z();
	const auto way = kWays[index] / std::hypot(
		kWays[index].x(),
		kWays[index].y());
	const auto at = [&](QPointF point) {
		return view.toScreen({ float(point.x()), float(point.y()), 0.f });
	};
	const auto center = at({});
	p.setCompositionMode(QPainter::CompositionMode_Screen);
	const auto white = QColor(0xF4, 0xF6, 0xFF);
	Shine(p, center, unit * (last ? 5. : 3.2), Alpha(white, 0.85 * power));
	// The trace of the cut, it melts from the ends.
	const auto reach = 3.6 * (0.35 + 0.65 * power);
	const auto thick = QPointF(-way.y(), way.x()) * 0.05 * power;
	p.setPen(Qt::NoPen);
	p.setBrush(Alpha(white, 0.9 * std::sqrt(power)));
	p.drawPolygon(QPolygonF({
		at(way * -reach),
		at(thick),
		at(way * reach),
		at(-thick),
	}));
	for (auto i = 0; i != kSparks; ++i) {
		const auto spread = (Rand(i, index + 81) - 0.5) * 2.2;
		const auto angle = std::atan2(way.y(), way.x()) + spread;
		const auto ray = QPointF(std::cos(angle), std::sin(angle));
		const auto speed = 0.9 + 2.6 * Rand(i, index + 91);
		const auto rear = 0.25 + speed * Spent(passed, 4.);
		const auto tail = 0.42 * power * speed / 3.;
		p.setPen(QPen(
			Alpha(white, power * (0.5 + 0.5 * Rand(i, 7))),
			unit * 0.022,
			Qt::SolidLine,
			Qt::RoundCap));
		p.drawLine(at(ray * rear), at(ray * (rear + tail)));
	}
	p.setPen(Qt::NoPen);
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
}

} // namespace WhiteFeatures::MiniGames::Chess
