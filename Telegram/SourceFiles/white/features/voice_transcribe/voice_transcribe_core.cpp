// This file is part of Whitegram for Desktop.
#include "white/features/voice_transcribe/voice_transcribe_core.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <string_view>
#include <utility>

#ifdef WG_TINYASR
#include <tinyasr.h>
#endif // WG_TINYASR

namespace WhiteFeatures::VoiceTranscribe {
namespace {

#ifdef WG_TINYASR
constexpr auto kThreads = 2;

[[nodiscard]] std::string ReadFile(const std::filesystem::path &path) {
	auto file = std::ifstream(path, std::ios::binary);
	return std::string(
		std::istreambuf_iterator<char>(file),
		std::istreambuf_iterator<char>());
}
#endif // WG_TINYASR

[[nodiscard]] const char *ReadString(const char *from, std::string &to) {
	for (; *from && *from != '"'; ++from) {
		if (*from != '\\' || !from[1]) {
			to.push_back(*from);
			continue;
		}
		++from;
		if (*from == 'n') {
			to.push_back('\n');
		} else if (*from == 'u' && std::strlen(from) >= 5) {
			const auto code = std::strtol(
				std::string(from + 1, from + 5).c_str(),
				nullptr,
				16);
			const auto ascii = (code > 0 && code < 0x80);
			to.push_back(ascii ? char(code) : ' ');
			from += 4;
		} else {
			to.push_back(*from);
		}
	}
	return *from ? (from + 1) : from;
}

} // namespace

void AppendWords(std::string &text, const char *json) {
	static constexpr auto kKey = "{\"text\":\"";
	const auto keySize = std::strlen(kKey);
	auto word = std::string();
	auto at = std::strstr(json, kKey);
	for (; at; at = std::strstr(at, kKey)) {
		word.clear();
		at = ReadString(at + keySize, word);
		const auto end = std::strchr(at, '}');
		const auto rest = end
			? std::string_view(at, end - at)
			: std::string_view();
		const auto join = (rest.find("\"join\":true") != rest.npos);
		if (!word.empty()) {
			if (!text.empty() && !join) {
				text.push_back(' ');
			}
			text.append(word);
		}
	}
}

void Downmix(
		std::vector<float> &out,
		const std::int16_t *samples,
		std::size_t count,
		int channels,
		int factor) {
	const auto group = std::size_t(std::max(channels, 1))
		* std::max(factor, 1);
	out.reserve(out.size() + count / group);
	for (auto i = std::size_t(); i + group <= count; i += group) {
		auto sum = 0.f;
		for (auto j = std::size_t(); j != group; ++j) {
			sum += samples[i + j];
		}
		out.push_back(sum / (group * 32768.f));
	}
}

Models AcquireModels(
		const std::filesystem::path &asr,
		const std::filesystem::path &vad,
		std::string *error) {
	static auto mutex = std::mutex();
	static auto loaded = std::map<
		std::filesystem::path,
		std::weak_ptr<tinyasr_models>>();
	const auto lock = std::lock_guard(mutex);
	auto &weak = loaded[asr.lexically_normal()];
	if (auto result = weak.lock()) {
		return result;
	}
#ifdef WG_TINYASR
	const auto asrBytes = ReadFile(asr);
	const auto vadBytes = ReadFile(vad);
	const auto bytes = [](const std::string &data) {
		return reinterpret_cast<const std::uint8_t*>(data.data());
	};
	char reason[256] = "model file is missing";
	const auto raw = (asrBytes.empty() || vadBytes.empty())
		? nullptr
		: tinyasr_load(
			bytes(asrBytes),
			asrBytes.size(),
			bytes(vadBytes),
			vadBytes.size(),
			reason,
			sizeof(reason) - 1);
	if (!raw) {
		if (error) {
			*error = reason;
		}
		return nullptr;
	}
	tinyasr_set_threads(raw, kThreads);
	auto result = Models(raw, tinyasr_free);
	weak = result;
	return result;
#else // WG_TINYASR
	if (error) {
		*error = "built without tinyasr";
	}
	return nullptr;
#endif // WG_TINYASR
}

std::string MajorityLang(const std::map<std::string, std::size_t> &letters) {
	if (letters.size() < 2) {
		return std::string();
	}
	auto total = std::size_t();
	auto best = letters.begin();
	for (auto i = letters.begin(); i != letters.end(); ++i) {
		total += i->second;
		best = (i->second > best->second) ? i : best;
	}
	if (best->second * 3 >= total * 2) {
		return best->first;
	}
	const auto other = std::find_if(
		letters.begin(),
		letters.end(),
		[](const auto &entry) { return entry.first != "en"; });
	return (other != letters.end()) ? other->first : std::string();
}

std::optional<std::string> Recognize(
		tinyasr_models *models,
		const std::vector<float> &pcm,
		const std::string &langs,
		const std::atomic<bool> &cancelled,
		const Partial &partial) {
	if (!models || pcm.empty()) {
		return std::nullopt;
	}
	auto text = std::string();
	auto letters = std::map<std::string, std::size_t>();
#ifdef WG_TINYASR
	const auto file = tinyasr_file_new(
		models,
		pcm.data(),
		pcm.size(),
		langs.empty() ? nullptr : langs.c_str(),
		0);
	while (!cancelled) {
		const auto piece = tinyasr_file_next(file);
		if (!piece) {
			break;
		}
		const auto was = text.size();
		AppendWords(text, piece);
		const auto added = std::count_if(
			text.begin() + was,
			text.end(),
			[](char c) { return (c & 0xC0) != 0x80; });
		const auto lang = tinyasr_file_lang(file);
		if (added && lang) {
			letters[lang] += std::size_t(added);
		}
		if (partial && text.size() != was) {
			partial(text);
		}
	}
	tinyasr_file_free(file);
#endif // WG_TINYASR
	if (cancelled) {
		return std::nullopt;
	}
	const auto lock = (langs.find(',') != langs.npos)
		? MajorityLang(letters)
		: std::string();
	return lock.empty()
		? std::make_optional(std::move(text))
		: Recognize(models, pcm, lock, cancelled, partial);
}

Scheduler::Scheduler(std::size_t cacheLimit) : _cacheLimit(cacheLimit) {
}

const std::string *Scheduler::cached(
		std::uint64_t id,
		const std::string &lang) const {
	const auto i = std::find_if(begin(_cache), end(_cache), [&](
			const CacheEntry &entry) {
		return entry.id == id && entry.lang == lang;
	});
	return (i != end(_cache)) ? &i->text : nullptr;
}

Scheduler::Status Scheduler::request(
		std::uint64_t id,
		const std::string &lang) {
	if (cached(id, lang)) {
		return Status::Cached;
	}
	const auto same = [&](const Job &job) { return job.id == id; };
	if ((_running && same(*_running))
		|| std::any_of(begin(_queue), end(_queue), same)) {
		return Status::Busy;
	}
	_queue.push_back({ id, lang });
	return Status::Queued;
}

std::optional<Scheduler::Job> Scheduler::takeNext() {
	if (_running || _queue.empty()) {
		return std::nullopt;
	}
	_running = std::move(_queue.front());
	_queue.erase(begin(_queue));
	return _running;
}

const std::optional<Scheduler::Job> &Scheduler::running() const {
	return _running;
}

void Scheduler::finish(std::uint64_t id, std::optional<std::string> text) {
	if (!_running || _running->id != id) {
		return;
	}
	if (text) {
		store({ id, _running->lang, std::move(*text) });
	}
	_running.reset();
}

void Scheduler::cancel(std::uint64_t id) {
	_queue.erase(std::remove_if(begin(_queue), end(_queue), [&](
			const Job &job) {
		return job.id == id;
	}), end(_queue));
}

bool Scheduler::idle() const {
	return !_running && _queue.empty();
}

const std::vector<CacheEntry> &Scheduler::entries() const {
	return _cache;
}

void Scheduler::restore(std::vector<CacheEntry> entries) {
	_cache.clear();
	for (auto &entry : entries) {
		store(std::move(entry));
	}
}

void Scheduler::store(CacheEntry entry) {
	_cache.erase(std::remove_if(begin(_cache), end(_cache), [&](
			const CacheEntry &other) {
		return other.id == entry.id;
	}), end(_cache));
	_cache.push_back(std::move(entry));
	if (_cache.size() > _cacheLimit) {
		_cache.erase(
			begin(_cache),
			begin(_cache) + (_cache.size() - _cacheLimit));
	}
}

} // namespace WhiteFeatures::VoiceTranscribe
