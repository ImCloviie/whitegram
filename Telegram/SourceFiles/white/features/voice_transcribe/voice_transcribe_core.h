// This file is part of Whitegram for Desktop.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct tinyasr_models;

namespace WhiteFeatures::VoiceTranscribe {

inline constexpr auto kSampleRate = 16000;
inline constexpr auto kAutoLangs = "en,ru";

using Models = std::shared_ptr<tinyasr_models>;
using Partial = std::function<void(const std::string &text)>;

void AppendWords(std::string &text, const char *json);

// shortcut: box filter, fine for speech at 48 -> 16 kHz only.
void Downmix(
	std::vector<float> &out,
	const std::int16_t *samples,
	std::size_t count,
	int channels,
	int factor);

[[nodiscard]] Models AcquireModels(
	const std::filesystem::path &asr,
	const std::filesystem::path &vad,
	std::string *error = nullptr);

[[nodiscard]] std::string MajorityLang(
	const std::map<std::string, std::size_t> &letters);

[[nodiscard]] std::optional<std::string> Recognize(
	tinyasr_models *models,
	const std::vector<float> &pcm,
	const std::string &langs,
	const std::atomic<bool> &cancelled,
	const Partial &partial = nullptr);

struct CacheEntry {
	std::uint64_t id = 0;
	std::string lang;
	std::string text;
};

class Scheduler final {
public:
	explicit Scheduler(std::size_t cacheLimit = 3000);

	enum class Status {
		Cached,
		Queued,
		Busy,
	};
	struct Job {
		std::uint64_t id = 0;
		std::string lang;
	};

	[[nodiscard]] const std::string *cached(
		std::uint64_t id,
		const std::string &lang) const;
	Status request(std::uint64_t id, const std::string &lang);
	[[nodiscard]] std::optional<Job> takeNext();
	[[nodiscard]] const std::optional<Job> &running() const;
	void finish(std::uint64_t id, std::optional<std::string> text);
	void cancel(std::uint64_t id);
	[[nodiscard]] bool idle() const;

	[[nodiscard]] const std::vector<CacheEntry> &entries() const;
	void restore(std::vector<CacheEntry> entries);
	void store(CacheEntry entry);

private:
	const std::size_t _cacheLimit = 0;
	std::vector<CacheEntry> _cache;
	std::vector<Job> _queue;
	std::optional<Job> _running;

};

} // namespace WhiteFeatures::VoiceTranscribe
