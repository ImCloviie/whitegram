// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/eye_background/eye_audio.h"

#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#endif // Q_OS_WIN

namespace WhiteFeatures::EyeBackground {
namespace {

constexpr auto kRetry = crl::time(2000);
constexpr auto kReopen = crl::time(10000);
constexpr auto kBeatGap = crl::time(170);
constexpr auto kFloor = 0.012f;

} // namespace

struct Levels::Private {
#ifdef Q_OS_WIN
	[[nodiscard]] bool open();
	void close();
	void feed(const BYTE *bytes, int frames);

	IAudioClient *client = nullptr;
	IAudioCaptureClient *capture = nullptr;
	int channels = 0;
	bool floats = false;
	float lowRate = 0.;
	float midRate = 0.;
#endif // Q_OS_WIN
	float low = 0.;
	float band = 0.;
	double sums[4] = { 0., 0., 0., 0. };
	int count = 0;
	float peak = kFloor;
	float bassSlow = 0.;
	crl::time retryAt = 0;
	crl::time heardAt = 0;
	crl::time beatAt = 0;
};

#ifdef Q_OS_WIN

bool Levels::Private::open() {
	auto enumerator = (IMMDeviceEnumerator*)nullptr;
	auto device = (IMMDevice*)nullptr;
	auto format = (WAVEFORMATEX*)nullptr;
	// Loopback of a shared stream is polled: no thread and no event.
	const auto second = REFERENCE_TIME(10'000'000);
	auto ok = SUCCEEDED(CoCreateInstance(
		__uuidof(MMDeviceEnumerator),
		nullptr,
		CLSCTX_ALL,
		__uuidof(IMMDeviceEnumerator),
		reinterpret_cast<void**>(&enumerator)))
		&& SUCCEEDED(enumerator->GetDefaultAudioEndpoint(
			eRender,
			eConsole,
			&device))
		&& SUCCEEDED(device->Activate(
			__uuidof(IAudioClient),
			CLSCTX_ALL,
			nullptr,
			reinterpret_cast<void**>(&client)))
		&& SUCCEEDED(client->GetMixFormat(&format));
	if (ok) {
		const auto wide = (format->cbSize >= 22)
			&& (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE);
		const auto full = (WAVEFORMATEXTENSIBLE*)format;
		const auto tag = wide
			? DWORD(full->SubFormat.Data1)
			: DWORD(format->wFormatTag);
		const auto bits = int(format->wBitsPerSample);
		floats = (tag == WAVE_FORMAT_IEEE_FLOAT) && (bits == 32);
		channels = int(format->nChannels);
		const auto rate = float(format->nSamplesPerSec);
		lowRate = 1.f - std::exp(-6.2832f * 150.f / rate);
		midRate = 1.f - std::exp(-6.2832f * 2500.f / rate);
		ok = (channels > 0)
			&& (floats || (tag == WAVE_FORMAT_PCM && bits == 16))
			&& SUCCEEDED(client->Initialize(
				AUDCLNT_SHAREMODE_SHARED,
				AUDCLNT_STREAMFLAGS_LOOPBACK,
				second,
				0,
				format,
				nullptr))
			&& SUCCEEDED(client->GetService(
				__uuidof(IAudioCaptureClient),
				reinterpret_cast<void**>(&capture)))
			&& SUCCEEDED(client->Start());
	}
	if (format) {
		CoTaskMemFree(format);
	}
	if (device) {
		device->Release();
	}
	if (enumerator) {
		enumerator->Release();
	}
	if (!ok) {
		close();
	}
	return ok;
}

void Levels::Private::close() {
	if (capture) {
		capture->Release();
		capture = nullptr;
	}
	if (client) {
		client->Stop();
		client->Release();
		client = nullptr;
	}
}

void Levels::Private::feed(const BYTE *bytes, int frames) {
	const auto pair = (channels > 1);
	for (auto i = 0; i != frames; ++i) {
		auto value = 0.f;
		if (floats) {
			const auto data = (const float*)bytes + i * channels;
			value = (data[0] + data[pair ? 1 : 0]) * 0.5f;
		} else {
			const auto data = (const short*)bytes + i * channels;
			value = float(data[0] + data[pair ? 1 : 0]) / 65536.f;
		}
		// Two one-pole filters split the sound into three bands.
		low += (value - low) * lowRate;
		band += (value - band) * midRate;
		const auto middle = band - low;
		const auto top = value - band;
		sums[0] += value * value;
		sums[1] += low * low;
		sums[2] += middle * middle;
		sums[3] += top * top;
	}
	count += frames;
}

#endif // Q_OS_WIN

Levels::Levels() : _private(std::make_unique<Private>()) {
}

Levels::~Levels() {
#ifdef Q_OS_WIN
	_private->close();
#endif // Q_OS_WIN
}

Sound Levels::read() {
	auto result = Sound();
#ifdef Q_OS_WIN
	auto &data = *_private;
	const auto now = crl::now();
	if (!data.capture) {
		if (now < data.retryAt) {
			return result;
		}
		data.retryAt = now + kRetry;
		data.heardAt = now;
		if (!data.open()) {
			return result;
		}
	}
	while (true) {
		auto frames = UINT32(0);
		auto bytes = (BYTE*)nullptr;
		auto flags = DWORD(0);
		if (FAILED(data.capture->GetNextPacketSize(&frames))) {
			// The device is gone: the next call opens another.
			data.close();
			return result;
		} else if (!frames
			|| FAILED(data.capture->GetBuffer(
				&bytes,
				&frames,
				&flags,
				nullptr,
				nullptr))) {
			break;
		}
		if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
			data.feed(bytes, int(frames));
		}
		data.capture->ReleaseBuffer(frames);
	}
	if (!data.count) {
		if (now - data.heardAt > kReopen) {
			// A new default device leaves the old one valid.
			data.close();
			data.retryAt = 0;
		}
		return result;
	}
	data.heardAt = now;
	const auto rms = [&](int index) {
		return float(std::sqrt(data.sums[index] / data.count));
	};
	const auto total = rms(0);
	// The player volume changes the samples: follow the recent peak.
	data.peak = std::max({ data.peak * 0.997f, total, kFloor });
	const auto gain = 1.f / data.peak;
	result.level = std::min(total * gain, 1.f);
	result.bass = std::min(rms(1) * gain * 1.2f, 1.f);
	result.mid = std::min(rms(2) * gain * 1.7f, 1.f);
	result.high = std::min(rms(3) * gain * 4.f, 1.f);
	result.beat = (result.bass > data.bassSlow * 1.45f + 0.08f)
		&& (now - data.beatAt > kBeatGap);
	if (result.beat) {
		data.beatAt = now;
	}
	data.bassSlow += (result.bass - data.bassSlow) * 0.14f;
	data.sums[0] = data.sums[1] = data.sums[2] = data.sums[3] = 0.;
	data.count = 0;
#endif // Q_OS_WIN
	return result;
}

} // namespace WhiteFeatures::EyeBackground
