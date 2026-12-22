// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/chess_edit_sound.h"

#include <algorithm>
#include <cmath>

#if defined _MSC_VER && defined _M_X64
#include <intrin.h>
#endif // _MSC_VER && _M_X64

namespace WhiteFeatures::MiniGames::Chess {
namespace {

constexpr auto kTau = 6.283185307179586;
constexpr auto kDarkBpm = 140.;
constexpr auto kBrightBpm = 176.;
// A beat of the video lasts from 300 to 600 ms.
constexpr auto kShortBeat = 300.;
constexpr auto kLongBeat = 600.;

// Notes of the minor scale from F, in semitones.
constexpr int kMelody[] = { 0, 12, 7, 12, 8, 7, 3, 2 };
constexpr int kBassLine[] = { 0, 0, -4, -2 };
constexpr int kChords[][3] = {
	{ 0, 3, 7 },
	{ 0, 3, 7 },
	{ -4, 0, 3 },
	{ -2, 2, 5 },
};

struct Hit {
	double beat = 0.;
	double power = 1.;
};

// One bar of four beats, the drums of the dark and of the bright music.
constexpr Hit kDarkKick[] = { { 0., 1. }, { 1.5, 0.8 }, { 2.75, 0.7 } };
constexpr Hit kBrightKick[] = { { 0., 1. }, { 1., 0.7 }, { 2.5, 0.9 } };

[[nodiscard]] double Note(int semitones) {
	return 43.6535 * std::pow(2., semitones / 12.);
}

class Mixer {
public:
	explicit Mixer(double milliseconds);

	void kick(double at, double power);
	void bass(double at, double length, double pitch, double power);
	void clap(double at, double power);
	void hat(double at, double power);
	void bell(double at, double pitch, double power);
	void pad(double at, double length, const int (&chord)[3], double power);
	void tap(double at, double power);
	void rise(double at, double length, double power);
	void boom(double at, double power);
	void clink(double at, double power);

	// Everything before is quieter for a moment, as if it was pushed away.
	void duck(double at, double length, double depth);
	void echo(double delay, double feedback);
	[[nodiscard]] EditSound finish(double fade);

private:
	template <typename Method>
	void add(double at, double length, double pan, Method method);
	[[nodiscard]] float noise();

	std::vector<float> _left;
	std::vector<float> _right;
	// What goes to the echo.
	std::vector<float> _wet;
	bool _send = false;
	uint32_t _seed = 2463534242u;

};

Mixer::Mixer(double milliseconds) {
	const auto count = std::size_t(milliseconds * kSoundRate / 1000.) + 1;
	_left.resize(count);
	_right.resize(count);
	_wet.resize(count);
}

float Mixer::noise() {
	_seed ^= _seed << 13;
	_seed ^= _seed >> 17;
	_seed ^= _seed << 5;
	return float(_seed) / 2147483648.f - 1.f;
}

template <typename Method>
void Mixer::add(double at, double length, double pan, Method method) {
	const auto from = int64_t(at * kSoundRate / 1000.);
	const auto count = int64_t(length * kSoundRate / 1000.);
	const auto size = int64_t(_left.size());
	for (auto i = int64_t(0); i < count && from + i < size; ++i) {
		const auto value = float(method(double(i) / kSoundRate));
		if (from + i < 0) {
			continue;
		}
		_left[from + i] += value * float(std::min(1. - pan, 1.));
		_right[from + i] += value * float(std::min(1. + pan, 1.));
		if (_send) {
			_wet[from + i] += value;
		}
	}
}

void Mixer::kick(double at, double power) {
	auto phase = 0.;
	add(at, 320., 0., [&](double t) {
		phase += (46. + 130. * std::exp(-t * 34.)) / kSoundRate;
		const auto click = noise() * std::exp(-t * 700.) * 0.3;
		const auto body = std::sin(kTau * phase) * std::exp(-t * 11.);
		return std::tanh((body + click) * 2.2) * power * 0.72;
	});
}

void Mixer::bass(double at, double length, double pitch, double power) {
	auto phase = 0.;
	const auto tail = length / 1000.;
	add(at, length, 0., [&](double t) {
		phase += pitch * (1. + 0.6 * std::exp(-t * 40.)) / kSoundRate;
		const auto attack = std::min(t * 200., 1.);
		const auto release = std::clamp((tail - t) * 30., 0., 1.);
		const auto wave = std::sin(kTau * phase);
		const auto shape = std::tanh(wave * 3.4 + 0.25);
		const auto decay = std::exp(-t * 1.6);
		return shape * attack * release * decay * power * 0.5;
	});
}

void Mixer::clap(double at, double power) {
	auto low = 0.;
	auto band = 0.;
	add(at, 260., 0., [&](double t) {
		const auto part = (t < 0.03) ? std::fmod(t, 0.01) : (t - 0.03);
		const auto input = noise();
		low += 0.24 * band;
		band += 0.24 * (input - low - 0.6 * band);
		return band * std::exp(-part * ((t < 0.03) ? 160. : 19.)) * power;
	});
}

void Mixer::hat(double at, double power) {
	auto last = 0.f;
	add(at, 60., 0.25, [&](double t) {
		const auto input = noise();
		const auto high = input - std::exchange(last, input);
		return high * std::exp(-t * 95.) * power * 0.4;
	});
}

void Mixer::bell(double at, double pitch, double power) {
	_send = true;
	add(at, 520., -0.2, [&](double t) {
		// Two hollow tones, as of the old drum machine.
		const auto wave = [&](double ratio) {
			const auto phase = kTau * pitch * ratio * t;
			return std::sin(phase) + std::sin(3. * phase) / 4.;
		};
		const auto attack = std::min(t * 900., 1.);
		const auto decay = 0.7 * std::exp(-t * 22.) + 0.3 * std::exp(-t * 6.);
		return (wave(1.) + 0.55 * wave(1.483)) * attack * decay
			* power * 0.2;
	});
	_send = false;
}

void Mixer::pad(
		double at,
		double length,
		const int (&chord)[3],
		double power) {
	_send = true;
	const auto tail = length / 1000.;
	for (const auto note : chord) {
		for (const auto side : { -0.5, 0.5 }) {
			const auto pitch = Note(note + 24) * (1. + side * 0.007);
			add(at, length, side, [&](double t) {
				const auto phase = kTau * pitch * t;
				const auto wave = std::sin(phase)
					+ std::sin(2. * phase) * 0.35
					+ std::sin(3. * phase) * 0.12;
				const auto attack = std::clamp(t * 2.5, 0., 1.);
				const auto release = std::clamp((tail - t) * 3., 0., 1.);
				return wave * attack * release * power * 0.045;
			});
		}
	}
	_send = false;
}

void Mixer::tap(double at, double power) {
	add(at, 70., 0.1, [&](double t) {
		const auto wood = std::sin(kTau * 620. * t) * std::exp(-t * 85.)
			+ std::sin(kTau * 1330. * t) * std::exp(-t * 130.) * 0.6;
		const auto click = noise() * std::exp(-t * 500.) * 0.5;
		return (wood + click) * power * 0.3;
	});
}

void Mixer::rise(double at, double length, double power) {
	auto low = 0.;
	auto band = 0.;
	const auto tail = length / 1000.;
	add(at, length, 0., [&](double t) {
		const auto part = t / tail;
		const auto cut = 0.03 + 0.5 * part * part;
		low += cut * band;
		band += cut * (noise() - low - 0.7 * band);
		return band * part * part * power * 0.4;
	});
}

void Mixer::boom(double at, double power) {
	auto phase = 0.;
	auto low = 0.;
	add(at, 1300., 0., [&](double t) {
		phase += (32. + 70. * std::exp(-t * 9.)) / kSoundRate;
		low += (0.02 + 0.4 * std::exp(-t * 8.)) * (noise() - low);
		const auto sub = std::sin(kTau * phase) * std::exp(-t * 3.);
		const auto dust = low * std::exp(-t * 5.) * 0.9;
		return std::tanh((sub + dust) * 2.) * power * 0.7;
	});
}

void Mixer::clink(double at, double power) {
	_send = true;
	for (const auto pitch : { 2350., 3170., 4420. }) {
		add(at, 240., 0.3, [&](double t) {
			return std::sin(kTau * pitch * t) * std::exp(-t * 24.)
				* power * 0.09;
		});
	}
	_send = false;
}

void Mixer::duck(double at, double length, double depth) {
	const auto from = std::max(int64_t(at * kSoundRate / 1000.), int64_t(0));
	const auto count = int64_t(length * kSoundRate / 1000.);
	const auto size = int64_t(_left.size());
	for (auto i = int64_t(0); i < count && from + i < size; ++i) {
		const auto left = 1. - double(i) / count;
		// A short slope at the start: a sharp cut would click.
		const auto slope = std::min(i / 200., 1.);
		const auto gain = float(1. - depth * left * slope);
		_left[from + i] *= gain;
		_right[from + i] *= gain;
		_wet[from + i] *= gain;
	}
}

void Mixer::echo(double delay, double feedback) {
	const auto shift = std::size_t(delay * kSoundRate / 1000.);
	for (auto i = shift; i < _wet.size(); ++i) {
		_wet[i] += _wet[i - shift] * float(feedback);
		// The repeats go from one side to the other.
		const auto odd = (i / shift) % 2;
		const auto value = _wet[i - shift] * float(feedback);
		_left[i] += value * (odd ? 0.9f : 0.35f);
		_right[i] += value * (odd ? 0.35f : 0.9f);
	}
}

EditSound Mixer::finish(double fade) {
	auto result = EditSound();
	result.samples.reserve(_left.size() * 2);
	const auto tail = fade * kSoundRate / 1000.;
	for (auto i = std::size_t(0); i != _left.size(); ++i) {
		const auto gain = std::min((_left.size() - i) / tail, 1.);
		for (const auto value : { _left[i], _right[i] }) {
			const auto out = std::tanh(value * 0.85) * gain * 32000.;
			result.samples.push_back(int16_t(std::lround(out)));
		}
	}
	return result;
}

// Qt leaves the wide registers in use, then the math here is 16 times slower.
void ResetWideRegisters() {
#if defined _MSC_VER && defined _M_X64
	int info[4] = {};
	__cpuid(info, 1);
	constexpr auto kAvx = (1 << 27) | (1 << 28);
	if ((info[2] & kAvx) == kAvx && (_xgetbv(0) & 6) == 6) {
		_mm256_zeroupper();
	}
#endif // _MSC_VER && _M_X64
}

// Whether an accent holds its breath here: the drums stop for the flight.
[[nodiscard]] bool Silent(const EditPlan &plan, double beat) {
	for (const auto &shot : plan.shots) {
		if (shot.accent && beat >= shot.start - 0.01 && beat < shot.land) {
			return true;
		}
	}
	return (beat >= plan.finale);
}

} // namespace

EditBeats::EditBeats(double period) : _period(period) {
}

EditBeats::EditBeats(std::vector<double> times, double period)
: _times(std::move(times))
, _period(period) {
}

double EditBeats::period() const {
	return _period;
}

double EditBeats::timeOf(double beat) const {
	const auto last = int(_times.size()) - 1;
	if (last < 1) {
		return beat * _period;
	} else if (beat >= last) {
		return _times[last] + (beat - last) * _period;
	}
	const auto index = std::max(int(std::floor(beat)), 0);
	const auto part = beat - index;
	return _times[index] + (_times[index + 1] - _times[index]) * part;
}

double EditBeats::beatAt(double time) const {
	const auto last = int(_times.size()) - 1;
	if (last < 1) {
		return time / _period;
	} else if (time >= _times[last]) {
		return last + (time - _times[last]) / _period;
	}
	const auto next = std::upper_bound(_times.begin(), _times.end(), time);
	const auto index = std::max(int(next - _times.begin()) - 1, 0);
	const auto length = _times[index + 1] - _times[index];
	return index + (time - _times[index]) / std::max(length, 1.);
}

EditBeats OwnBeats(bool bright) {
	return EditBeats(60000. / (bright ? kBrightBpm : kDarkBpm));
}

EditBeats MusicBeats(const EditMusic &music, int64_t from) {
	auto times = std::vector<double>();
	for (const auto beat : music.beats) {
		if (beat >= from) {
			times.push_back(double(beat - from));
		}
	}
	auto period = (music.bpm > 0.) ? (60000. / music.bpm) : 0.;
	if (period < 100. || period > 3000.) {
		// No beat was found, as in a talk or in a free melody.
		return EditBeats(kLongBeat * 0.8);
	}
	while (period < kShortBeat) {
		auto fewer = std::vector<double>();
		for (auto i = std::size_t(0); i < times.size(); i += 2) {
			fewer.push_back(times[i]);
		}
		times = std::move(fewer);
		period *= 2.;
	}
	while (period > kLongBeat) {
		auto more = std::vector<double>();
		for (auto i = std::size_t(0); i != times.size(); ++i) {
			more.push_back(times[i]);
			if (i + 1 != times.size()) {
				more.push_back((times[i] + times[i + 1]) / 2.);
			}
		}
		times = std::move(more);
		period /= 2.;
	}
	return EditBeats(std::move(times), period);
}

int64_t MusicStart(const EditMusic &music, double dropBeat) {
	if (music.beats.empty()) {
		return 0;
	}
	// The grid may be regrouped, so the lead is measured in time.
	const auto period = MusicBeats(music, 0).period();
	const auto wanted = music.chorus - int64_t(dropBeat * period);
	auto result = music.beats.front();
	for (const auto beat : music.beats) {
		if (beat <= wanted + int64_t(period / 2.)) {
			result = beat;
		}
	}
	return result;
}

EditSound ComposeEdit(const EditPlan &plan, bool bright) {
	ResetWideRegisters();
	const auto beats = OwnBeats(bright);
	const auto period = beats.period();
	const auto at = [&](double beat) { return beats.timeOf(beat); };
	auto mixer = Mixer(at(plan.end));

	const auto bars = int(std::ceil(plan.end / 4.));
	for (auto bar = 0; bar != bars; ++bar) {
		const auto from = bar * 4.;
		const auto loud = (from + 4. > plan.drop) && (from < plan.finale);
		const auto &chord = kChords[(bar / 2) % 4];
		mixer.pad(at(from), 4. * period + 300., chord, loud ? 0.7 : 1.);
	}
	for (auto step = 0; step * 0.5 < plan.finale; ++step) {
		const auto beat = step * 0.5;
		const auto loud = (beat >= plan.drop);
		const auto silent = Silent(plan, beat);
		const auto place = std::fmod(beat, 4.);
		if (loud && !silent) {
			const auto off = (step % 2) != 0;
			mixer.hat(at(beat), off ? 0.7 : 0.4);
			if (step % 16 == 14) {
				// A roll before the next pair of bars.
				mixer.hat(at(beat + 0.17), 0.5);
				mixer.hat(at(beat + 0.33), 0.6);
			}
			if (place == 2.) {
				mixer.clap(at(beat), 0.55);
			}
		}
		if (step % 2 == 0 && !silent) {
			const auto index = (step / 2) % 8;
			const auto pitch = Note(kMelody[index] + 48);
			mixer.bell(at(beat), pitch, loud ? 0.9 : 0.4);
		}
	}
	// The melody and the pad step back at every hit of the drums.
	const auto drums = [&](const auto &kicks) {
		for (auto bar = 0; bar != bars; ++bar) {
			for (const auto hit : kicks) {
				const auto beat = bar * 4. + hit.beat;
				if (beat < plan.drop || Silent(plan, beat)) {
					continue;
				}
				mixer.duck(at(beat), period * 0.6, 0.55);
			}
		}
		for (auto bar = 0; bar != bars; ++bar) {
			const auto root = Note(kBassLine[(bar / 2) % 4]);
			for (const auto hit : kicks) {
				const auto beat = bar * 4. + hit.beat;
				if (beat < plan.drop || Silent(plan, beat)) {
					continue;
				}
				mixer.kick(at(beat), hit.power);
				mixer.bass(at(beat), period * 1.2, root, hit.power);
			}
		}
	};
	if (bright) {
		drums(kBrightKick);
	} else {
		drums(kDarkKick);
	}
	for (const auto &shot : plan.shots) {
		if (shot.accent) {
			const auto length = at(shot.land) - at(shot.start);
			mixer.rise(at(shot.start), length, 0.9);
			mixer.boom(at(shot.land), 0.9);
		} else {
			mixer.tap(at(shot.land), 0.8);
		}
	}
	if (plan.hero >= 0) {
		const auto title = at(plan.title);
		mixer.rise(title - period * 1.5, period * 1.5, 0.5);
		mixer.boom(title, 0.8);
		mixer.clink(title + period * 0.4, 0.7);
	}
	if (plan.mate && !bright) {
		// The heart stops, then the piece strikes from the dark.
		for (auto i = 0; i != 3; ++i) {
			mixer.kick(at(plan.finale + 1. + i), 0.55);
		}
		mixer.rise(at(plan.finale + kSkyAt), 1.5 * period, 0.5);
		for (const auto blow : kBlows) {
			const auto last = (blow == kBlows.back());
			const auto moment = at(plan.finale + blow);
			const auto swing = period * 0.45;
			mixer.rise(moment - swing, swing, last ? 1.6 : 1.1);
			mixer.kick(moment, last ? 1.1 : 0.9);
			mixer.clink(moment, last ? 1.6 : 1.);
		}
		const auto last = at(plan.finale + kBlows.back());
		mixer.rise(last - 3. * period, 3. * period, 0.8);
		mixer.boom(last, 1.3);
	} else if (plan.mate) {
		// Four chains, a crack and the blast.
		for (auto i = 0; i != 4; ++i) {
			const auto beat = plan.finale + 1. + i;
			mixer.clink(at(beat), 1.);
			mixer.kick(at(beat), 0.55);
		}
		mixer.tap(at(plan.finale + 6.), 1.);
		mixer.rise(at(plan.finale + 5.), 3. * period, 1.);
		mixer.boom(at(plan.finale + 8.), 1.2);
	} else {
		mixer.boom(at(plan.finale + 1.), 0.6);
	}
	mixer.echo(period * 0.75, 0.42);
	return mixer.finish(period * 3.);
}

EditSound CutMusic(const EditMusic &music, int64_t from, double length) {
	const auto rate = music.sound.rate;
	const auto &source = music.sound.samples;
	const auto start = std::size_t(from * rate / 1000) * 2;
	const auto count = std::size_t(length * rate / 1000.) * 2;
	auto result = EditSound{ .rate = rate };
	// A short song ends in silence, the video goes on.
	result.samples.resize(count);
	const auto have = std::min(
		count,
		source.size() - std::min(start, source.size()));
	const auto in = rate * 0.03 * 2.;
	const auto out = rate * 1.5 * 2.;
	for (auto i = std::size_t(0); i != have; ++i) {
		const auto gain = std::min({ i / in, (have - i) / out, 1. });
		result.samples[i] = int16_t(source[start + i] * gain);
	}
	return result;
}

} // namespace WhiteFeatures::MiniGames::Chess
