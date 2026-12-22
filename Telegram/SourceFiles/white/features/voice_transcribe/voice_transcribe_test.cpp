// This file is part of Whitegram for Desktop.
#include "white/features/voice_transcribe/voice_transcribe_core.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <thread>

namespace {

namespace VT = WhiteFeatures::VoiceTranscribe;

int Failures = 0;

void Check(bool ok, const std::string &what) {
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
	Failures += ok ? 0 : 1;
}

std::string ReadAll(const std::string &path) {
	auto stream = std::ifstream(path, std::ios::binary);
	return std::string(
		std::istreambuf_iterator<char>(stream),
		std::istreambuf_iterator<char>());
}

std::vector<std::int16_t> ReadWav(
		const std::string &path,
		int &rate,
		int &channels) {
	const auto bytes = ReadAll(path);
	auto at = std::size_t(12);
	while (at + 8 <= bytes.size()) {
		const auto id = bytes.substr(at, 4);
		auto size = std::uint32_t();
		std::memcpy(&size, bytes.data() + at + 4, 4);
		const auto body = bytes.data() + at + 8;
		if (id == "fmt ") {
			auto value = std::uint16_t();
			std::memcpy(&value, body + 2, 2);
			channels = value;
			std::memcpy(&rate, body + 4, 4);
		} else if (id == "data") {
			auto result = std::vector<std::int16_t>(size / 2);
			std::memcpy(result.data(), body, result.size() * 2);
			return result;
		}
		at += 8 + size + (size & 1);
	}
	return {};
}

std::vector<std::u32string> Words(const std::string &utf8) {
	auto result = std::vector<std::u32string>(1);
	for (auto i = std::size_t(); i < utf8.size();) {
		const auto c = static_cast<unsigned char>(utf8[i]);
		const auto length = (c < 0x80)
			? 1
			: (c < 0xE0)
			? 2
			: (c < 0xF0)
			? 3
			: 4;
		const auto lead = (length == 1) ? c : (c & (0x7F >> length));
		auto code = char32_t(lead);
		for (auto j = 1; j < length && i + j < utf8.size(); ++j) {
			code = (code << 6) | (utf8[i + j] & 0x3F);
		}
		i += length;
		if (code >= U'A' && code <= U'Z') {
			code += 0x20;
		} else if (code >= 0x410 && code <= 0x42F) {
			code += 0x20;
		} else if (code == 0x401 || code == 0x451) {
			code = 0x435;
		}
		const auto letter = (code >= U'a' && code <= U'z')
			|| (code >= U'0' && code <= U'9')
			|| (code >= 0x430 && code <= 0x44F)
			|| code == U'\'';
		if (letter) {
			result.back().push_back(code);
		} else if (!result.back().empty()) {
			result.emplace_back();
		}
	}
	if (result.back().empty()) {
		result.pop_back();
	}
	return result;
}

int Distance(
		const std::vector<std::u32string> &a,
		const std::vector<std::u32string> &b) {
	auto row = std::vector<int>(b.size() + 1);
	for (auto j = std::size_t(); j <= b.size(); ++j) {
		row[j] = int(j);
	}
	for (auto i = std::size_t(1); i <= a.size(); ++i) {
		auto diagonal = row[0];
		row[0] = int(i);
		for (auto j = std::size_t(1); j <= b.size(); ++j) {
			const auto up = row[j];
			row[j] = std::min({
				row[j] + 1,
				row[j - 1] + 1,
				diagonal + (a[i - 1] != b[j - 1] ? 1 : 0),
			});
			diagonal = up;
		}
	}
	return row[b.size()];
}

void TestParts() {
	auto text = std::string();
	VT::AppendWords(
		text,
		"[{\"text\":\"Hello,\",\"start\":0.1,\"end\":0.2},"
		"{\"text\":\"\\\"world\\\"\",\"start\":0.3,\"end\":0.4},"
		"{\"text\":\"x\",\"start\":1,\"end\":1.1,\"join\":true}]");
	const auto expected = std::string("Hello, \"world\"x");
	Check(text == expected, "AppendWords: spaces, escapes, join");
	VT::AppendWords(text, "[]");
	Check(text == expected, "AppendWords: empty piece");

	const std::int16_t mono[] = { 300, 300, 300, 600, 600, 600, 9 };
	auto out = std::vector<float>();
	VT::Downmix(out, mono, std::size(mono), 1, 3);
	Check(out.size() == 2
		&& out[0] == 300 / 32768.f
		&& out[1] == 600 / 32768.f, "Downmix: 48 -> 16 kHz mono");
	const std::int16_t stereo[] = { 100, 300, 100, 300, 100, 300 };
	out.clear();
	VT::Downmix(out, stereo, std::size(stereo), 2, 3);
	Check(out.size() == 1 && out[0] == 200 / 32768.f, "Downmix: stereo");

	Check(VT::MajorityLang({ { "ru", 90 } }).empty(),
		"MajorityLang: one language, no rerun");
	Check(VT::MajorityLang({ { "en", 70 }, { "ru", 30 } }) == "en",
		"MajorityLang: 2/3 majority wins");
	Check(VT::MajorityLang({ { "en", 60 }, { "ru", 40 } }) == "ru",
		"MajorityLang: no majority, not English");

	auto scheduler = VT::Scheduler();
	using Status = VT::Scheduler::Status;
	Check(scheduler.request(1, "ru") == Status::Queued, "queue: new job");
	Check(scheduler.request(1, "ru") == Status::Busy, "queue: duplicate");
	Check(scheduler.request(2, "ru") == Status::Queued, "queue: second");
	const auto first = scheduler.takeNext();
	Check(first && first->id == 1, "queue: FIFO order");
	Check(!scheduler.takeNext(), "queue: one job at a time");
	scheduler.cancel(2);
	scheduler.finish(1, "text");
	Check(scheduler.idle(), "queue: cancelled job dropped");
	const auto stored = scheduler.cached(1, "ru");
	Check(stored && *stored == "text", "cache: stored");
	Check(!scheduler.cached(1, "en"), "cache: other language misses");
	Check(scheduler.request(1, "ru") == Status::Cached, "cache: hit");
	auto restored = VT::Scheduler();
	restored.restore(scheduler.entries());
	Check(restored.request(1, "ru") == Status::Cached, "cache: restored");
	auto small = VT::Scheduler(2);
	small.store({ 1, "ru", "a" });
	small.store({ 2, "ru", "b" });
	small.store({ 1, "en", "c" });
	small.store({ 3, "ru", "d" });
	Check(small.entries().size() == 2
		&& !small.cached(2, "ru")
		&& small.cached(1, "en")
		&& small.cached(3, "ru"), "cache: limit drops the oldest");
}

int Runs = 0;

std::vector<float> Pcm(const std::string &wav) {
	auto rate = 0;
	auto channels = 0;
	const auto samples = ReadWav(wav, rate, channels);
	auto result = std::vector<float>();
	if (!samples.empty() && !(rate % VT::kSampleRate)) {
		VT::Downmix(
			result,
			samples.data(),
			samples.size(),
			channels,
			rate / VT::kSampleRate);
	}
	return result;
}

std::optional<std::string> Transcribe(
		const VT::Models &models,
		const std::string &wav,
		const std::string &langs,
		double &audio,
		double &compute) {
	const auto pcm = Pcm(wav);
	const auto cancelled = std::atomic<bool>(false);
	const auto start = std::chrono::steady_clock::now();
	++Runs;
	auto result = VT::Recognize(models.get(), pcm, langs, cancelled);
	compute += std::chrono::duration<double>(
		std::chrono::steady_clock::now() - start).count();
	audio += double(pcm.size()) / VT::kSampleRate;
	return result;
}

void TestShared(
		const VT::Models &models,
		const std::string &asr,
		const std::string &vad,
		const std::string &wavs) {
	const auto ru = Pcm(wavs + "/ru01.wav");
	const auto en = Pcm(wavs + "/en01.wav");
	const auto idle = std::atomic<bool>(false);
	const auto ruAlone = VT::Recognize(models.get(), ru, "ru", idle);
	const auto enAlone = VT::Recognize(models.get(), en, "en", idle);
	auto ruTogether = std::optional<std::string>();
	auto enTogether = std::optional<std::string>();
	auto other = std::thread([&] {
		const auto copy = VT::AcquireModels(asr, vad);
		enTogether = VT::Recognize(copy.get(), en, "en", idle);
	});
	ruTogether = VT::Recognize(models.get(), ru, "ru", idle);
	other.join();
	Check(ruAlone && ruTogether == ruAlone && enTogether == enAlone,
		"models: two threads at once give the same text");
}

void TestRecognition(
		const std::string &models,
		const std::string &corpus,
		const std::string &wavs) {
	auto error = std::string();
	const auto asr = models + "/en-ru-uk.tzf";
	const auto vad = models + "/silero_vad.onnx";
	const auto engine = VT::AcquireModels(asr, vad, &error);
	Check(engine != nullptr, "model loads " + error);
	if (!engine) {
		return;
	}
	Check(
		VT::AcquireModels(asr, vad) == engine,
		"models: one shared instance");
	struct Total {
		int errors = 0;
		int words = 0;
		double audio = 0.;
		double compute = 0.;
	};
	auto totals = std::map<std::string, Total>();
	auto lines = std::istringstream(ReadAll(corpus));
	for (auto line = std::string(); std::getline(lines, line);) {
		const auto tab1 = line.find('\t');
		const auto tab2 = line.find('\t', tab1 + 1);
		if (tab2 == std::string::npos) {
			continue;
		}
		const auto id = line.substr(0, tab1);
		const auto lang = line.substr(tab1 + 1, tab2 - tab1 - 1);
		const auto reference = Words(line.substr(tab2 + 1));
		const auto modes = {
			lang,
			std::string("auto"),
			std::string("auto-ru"),
		};
		for (const auto &mode : modes) {
			auto &total = totals[lang + "/" + mode];
			const auto text = Transcribe(
				engine,
				wavs + "/" + id + ".wav",
				(mode == "auto")
					? std::string(VT::kAutoLangs)
					: (mode == "auto-ru")
					? std::string("ru,en")
					: mode,
				total.audio,
				total.compute);
			if (!text) {
				Check(false, "transcribe " + id);
				continue;
			}
			const auto errors = Distance(reference, Words(*text));
			total.errors += errors;
			total.words += int(reference.size());
			std::printf(
				"     %s/%s: %d err | %s\n",
				id.c_str(),
				mode.c_str(),
				errors,
				text->c_str());
		}
	}
	for (const auto &[name, total] : totals) {
		const auto wer = total.words
			? (100. * total.errors / total.words)
			: 100.;
		char line[160];
		std::snprintf(
			line,
			sizeof(line),
			"WER %s %.1f%% <= 10%% (%d words, %.0f s, x%.3f)",
			name.c_str(),
			wer,
			total.words,
			total.audio,
			total.compute / std::max(total.audio, 1.));
		Check(total.words > 0 && wer <= 10., line);
	}

	const auto runs = Runs;
	auto scheduler = VT::Scheduler();
	auto audio = 0.;
	auto compute = 0.;
	const auto wav = wavs + "/ru01.wav";
	using Status = VT::Scheduler::Status;
	for (auto i = 0; i != 2; ++i) {
		if (scheduler.request(77, "auto") == Status::Queued) {
			const auto job = scheduler.takeNext();
			const auto text = Transcribe(
				engine,
				wav,
				VT::kAutoLangs,
				audio,
				compute);
			scheduler.finish(job->id, text);
		}
	}
	Check(Runs == runs + 1, "cache: request is not rerun");
	Check(scheduler.cached(77, "auto") != nullptr, "cache: has the text");

	const auto cancelled = std::atomic<bool>(true);
	Check(
		!VT::Recognize(engine.get(), Pcm(wav), "ru", cancelled),
		"cancel: no result");

	TestShared(engine, asr, vad, wavs);
}

} // namespace

int main(int argc, char *argv[]) {
	TestParts();
	if (argc >= 4) {
		TestRecognition(argv[1], argv[2], argv[3]);
	} else {
		std::printf("usage: test <models> <corpus> <48 kHz wavs>\n");
	}
	std::printf(Failures ? "%d FAILED\n" : "all passed\n", Failures);
	return Failures ? 1 : 0;
}
