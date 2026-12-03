// This file is part of Whitegram for Desktop.
#include "white/features/live_transcribe/live_transcribe.h"

#include "lang/lang_instance.h"
#include "logs.h"
#include "settings.h"
#include "white/white_settings.h"

#include <crl/crl_queue.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <zlib.h>

#include <atomic>

#ifdef WG_TINYASR
#include <tinyasr.h>
#endif // WG_TINYASR

namespace WhiteFeatures::LiveTranscribe {
namespace {

constexpr auto kModelFrequency = 16000;
constexpr auto kVadFile = "silero_vad.onnx";
// Model files of the tinyasr revision in ThirdParty/tinyasr/PINNED_COMMIT.
constexpr auto kModelsUrl = "https://raw.githubusercontent.com/dkaraush/tinyasr/"
	"bcf0eb100590d737f07952736d9391fa18d88c49/models/";

std::atomic<int> Active = 0;
int LastGeneration = 0;

[[nodiscard]] QString ModelsDir() {
	return cWorkingDir() + u"tdata/whitegram/speech/"_q;
}

[[nodiscard]] const Language *FindLanguage(const QString &code) {
	for (const auto &language : Languages()) {
		if (language.code == code) {
			return &language;
		}
	}
	return nullptr;
}

[[nodiscard]] const Language &CurrentLanguage() {
	const auto found = FindLanguage(
		WhiteSettings::getInstance().liveTranscribeLanguage());
	return found ? *found : Languages().front();
}

[[nodiscard]] QString PackPath(const Language &language) {
	return ModelsDir() + language.pack + u".tzf"_q;
}

[[nodiscard]] bool ModelsPresent(const Language &language) {
	return QFile::exists(PackPath(language))
		&& QFile::exists(ModelsDir() + QString::fromLatin1(kVadFile));
}

[[nodiscard]] rpl::variable<ModelState> &State() {
	static auto result = rpl::variable<ModelState>(ModelState::Missing);
	return result;
}

[[nodiscard]] rpl::variable<int> &Percent() {
	static auto result = rpl::variable<int>(0);
	return result;
}

[[nodiscard]] rpl::event_stream<Text> &UpdatesStream() {
	static auto result = rpl::event_stream<Text>();
	return result;
}

[[nodiscard]] QByteArray Gunzip(const QByteArray &packed) {
	auto stream = z_stream();
	if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) {
		return {};
	}
	auto result = QByteArray();
	auto buffer = QByteArray(1 << 20, Qt::Uninitialized);
	stream.next_in = reinterpret_cast<Bytef*>(
		const_cast<char*>(packed.constData()));
	stream.avail_in = uInt(packed.size());
	auto code = Z_OK;
	while (code == Z_OK) {
		stream.next_out = reinterpret_cast<Bytef*>(buffer.data());
		stream.avail_out = uInt(buffer.size());
		code = inflate(&stream, Z_NO_FLUSH);
		result.append(buffer.constData(), buffer.size() - stream.avail_out);
	}
	inflateEnd(&stream);
	return (code == Z_STREAM_END) ? result : QByteArray();
}

// Fetches one gzipped model file and unpacks it into the models folder.
void DownloadFile(
		const QString &name,
		bool reportProgress,
		Fn<void(bool)> done) {
	static auto manager = QNetworkAccessManager();
	auto request = QNetworkRequest(
		QUrl(QString::fromLatin1(kModelsUrl) + name + u".gz"_q));
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::NoLessSafeRedirectPolicy);
	const auto reply = manager.get(request);
	if (reportProgress) {
		QObject::connect(
			reply,
			&QNetworkReply::downloadProgress,
			reply,
			[](qint64 received, qint64 total) {
				if (total > 0) {
					Percent() = int(received * 100 / total);
				}
			});
	}
	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		reply->deleteLater();
		auto ok = false;
		if (reply->error() == QNetworkReply::NoError) {
			const auto bytes = Gunzip(reply->readAll());
			QDir().mkpath(ModelsDir());
			auto file = QSaveFile(ModelsDir() + name);
			ok = !bytes.isEmpty()
				&& file.open(QIODevice::WriteOnly)
				&& (file.write(bytes) == bytes.size())
				&& file.commit();
		} else {
			LOG(("LiveTranscribe: download of %1 failed: %2"
				).arg(name, reply->errorString()));
		}
		done(ok);
	});
}

#ifdef WG_TINYASR
struct Worker {
	tinyasr_models *models = nullptr;
	tinyasr_session *session = nullptr;
	int generation = 0;
	QString committed;
	QString pending;
	std::vector<float> samples;
	int sum = 0;
	int summed = 0;
};

[[nodiscard]] crl::queue &Queue() {
	static auto result = crl::queue();
	return result;
}

// Used only on Queue().
[[nodiscard]] Worker &WorkerState() {
	static auto result = Worker();
	return result;
}

[[nodiscard]] QString JoinWords(const QJsonArray &words) {
	auto result = QStringList();
	for (const auto &word : words) {
		result.push_back(word.toObject().value(u"text"_q).toString());
	}
	return result.join(QChar(' '));
}

void HandleEvents(Worker &worker, const char *json) {
	if (!json) {
		return;
	}
	const auto events = QJsonDocument::fromJson(QByteArray(json)).array();
	auto changed = false;
	for (const auto &value : events) {
		const auto event = value.toObject();
		const auto type = event.value(u"type"_q).toString();
		if (type == u"commit"_q) {
			const auto words = JoinWords(event.value(u"words"_q).toArray());
			if (!words.isEmpty()) {
				if (!worker.committed.isEmpty()) {
					worker.committed.append(QChar(' '));
				}
				worker.committed.append(words);
				changed = true;
			}
		} else if (type == u"partial"_q) {
			auto words = JoinWords(event.value(u"open"_q).toArray());
			const auto tail = JoinWords(event.value(u"tail"_q).toArray());
			if (!words.isEmpty() && !tail.isEmpty()) {
				words.append(QChar(' '));
			}
			words.append(tail);
			changed = changed || (worker.pending != words);
			worker.pending = words;
		}
	}
	if (changed) {
		crl::on_main([
			generation = worker.generation,
			text = Text{ worker.committed, worker.pending }
		] {
			if (Active.load() == generation) {
				UpdatesStream().fire_copy(text);
			}
		});
	}
}

void FreeWorker(Worker &worker) {
	tinyasr_session_free(worker.session);
	tinyasr_free(worker.models);
	worker = Worker();
}
#endif // WG_TINYASR

} // namespace

bool Available() {
#ifdef WG_TINYASR
	return true;
#else // WG_TINYASR
	return false;
#endif // WG_TINYASR
}

const std::vector<Language> &Languages() {
	static const auto result = std::vector<Language>{
		{ u"ru"_q, QString::fromUtf8("Русский"), u"en-ru-uk"_q },
		{ u"uk"_q, QString::fromUtf8("Українська"), u"en-ru-uk"_q },
		{ u"en"_q, u"English"_q, u"en-ru-uk"_q },
		{ u"es"_q, QString::fromUtf8("Español"), u"en-es-it-pt"_q },
		{ u"it"_q, u"Italiano"_q, u"en-es-it-pt"_q },
		{ u"pt"_q, QString::fromUtf8("Português"), u"en-es-it-pt"_q },
		{ u"fr"_q, QString::fromUtf8("Français"), u"fr-de"_q },
		{ u"de"_q, u"Deutsch"_q, u"fr-de"_q },
		{ u"tr"_q, QString::fromUtf8("Türkçe"), u"tr-az"_q },
		{ u"az"_q, QString::fromUtf8("Azərbaycanca"), u"tr-az"_q },
		{ u"ar"_q, QString::fromUtf8("العربية"), u"ar"_q },
		{ u"fa"_q, QString::fromUtf8("فارسی"), u"en-fa"_q },
		{ u"id"_q, u"Bahasa Indonesia"_q, u"id-ms"_q },
		{ u"ms"_q, u"Bahasa Melayu"_q, u"id-ms"_q },
		{ u"hi"_q, QString::fromUtf8("हिन्दी"), u"hi-mr-ur"_q },
	};
	return result;
}

rpl::producer<ModelState> ModelStateValue() {
	return State().value();
}

rpl::producer<int> DownloadPercentValue() {
	return Percent().value();
}

void RefreshModelState() {
	if (State().current() != ModelState::Downloading) {
		State() = ModelsPresent(CurrentLanguage())
			? ModelState::Ready
			: ModelState::Missing;
	}
}

void DownloadModel() {
	if (State().current() == ModelState::Downloading) {
		return;
	}
	const auto language = CurrentLanguage();
	if (ModelsPresent(language)) {
		State() = ModelState::Ready;
		return;
	}
	State() = ModelState::Downloading;
	Percent() = 0;
	const auto finish = [](bool ok) {
		State() = ModelState::Failed;
		if (ok) {
			RefreshModelState();
		}
	};
	DownloadFile(QString::fromLatin1(kVadFile), false, [=](bool ok) {
		if (!ok) {
			finish(false);
			return;
		}
		DownloadFile(language.pack + u".tzf"_q, true, finish);
	});
}

QString ModelHint() {
	if (!Available() || !WhiteSettings::getInstance().liveTranscribeEnabled()) {
		return QString();
	}
	const auto &lang = Lang::GetInstance();
	const auto ru = lang.id().startsWith(u"ru"_q)
		|| lang.baseId().startsWith(u"ru"_q);
	const auto tr = [&](const char *russian, const char *english) {
		return QString::fromUtf8(ru ? russian : english);
	};
	switch (State().current()) {
	case ModelState::Ready: return QString();
	case ModelState::Downloading:
		return tr("Модель речи скачивается: %1%", "Speech model: %1%").arg(
			Percent().current());
	case ModelState::Failed:
		return tr(
			"Не удалось скачать модель речи. Нажмите для повтора",
			"Speech model download failed. Click to retry");
	case ModelState::Missing: break;
	}
	return tr(
		"Нажмите, чтобы скачать модель речи (около 35 МБ) "
		"и видеть текст при записи",
		"Click to download the speech model (about 35 MB) "
		"and see the text while recording");
}

rpl::producer<QString> ModelHintValue() {
	return rpl::combine(
		State().value(),
		Percent().value()
	) | rpl::map([] {
		return ModelHint();
	});
}

void Start() {
#ifdef WG_TINYASR
	const auto language = CurrentLanguage();
	if (!WhiteSettings::getInstance().liveTranscribeEnabled()
		|| !ModelsPresent(language)) {
		return;
	}
	const auto generation = ++LastGeneration;
	Active = generation;
	const auto pack = PackPath(language);
	const auto vad = ModelsDir() + QString::fromLatin1(kVadFile);
	const auto code = language.code.toUtf8();
	Queue().async([=] {
		auto &worker = WorkerState();
		FreeWorker(worker);
		auto packFile = QFile(pack);
		auto vadFile = QFile(vad);
		if (!packFile.open(QIODevice::ReadOnly)
			|| !vadFile.open(QIODevice::ReadOnly)) {
			return;
		}
		const auto packBytes = packFile.readAll();
		const auto vadBytes = vadFile.readAll();
		char error[256] = { 0 };
		worker.models = tinyasr_load(
			reinterpret_cast<const uint8_t*>(packBytes.constData()),
			size_t(packBytes.size()),
			reinterpret_cast<const uint8_t*>(vadBytes.constData()),
			size_t(vadBytes.size()),
			error,
			sizeof(error) - 1);
		if (!worker.models) {
			LOG(("LiveTranscribe: model load failed: %1"
				).arg(QString::fromUtf8(error)));
			return;
		}
		worker.session = tinyasr_session_new(
			worker.models,
			code.constData(),
			code.constData(),
			nullptr,
			0);
		worker.generation = generation;
	});
#endif // WG_TINYASR
}

void Stop() {
#ifdef WG_TINYASR
	if (!Active.exchange(0)) {
		return;
	}
	Queue().async([] {
		FreeWorker(WorkerState());
	});
#endif // WG_TINYASR
}

rpl::producer<Text> Updates() {
	return UpdatesStream().events();
}

void Feed(const short *samples, int count, int frequency) {
#ifdef WG_TINYASR
	const auto generation = Active.load();
	if (!generation || count <= 0 || frequency < kModelFrequency) {
		return;
	}
	Queue().async([
		=,
		copy = std::vector<short>(samples, samples + count)
	] {
		auto &worker = WorkerState();
		if (worker.generation != generation || !worker.session) {
			return;
		}
		// shortcut: averages whole groups of samples, exact only for 48 kHz and 32 kHz; use a real resampler if the capture frequency changes.
		const auto step = frequency / kModelFrequency;
		worker.samples.clear();
		for (const auto sample : copy) {
			worker.sum += sample;
			if (++worker.summed == step) {
				worker.samples.push_back(worker.sum / (step * 32768.f));
				worker.sum = worker.summed = 0;
			}
		}
		if (!worker.samples.empty()) {
			HandleEvents(worker, tinyasr_session_push(
				worker.session,
				worker.samples.data(),
				worker.samples.size()));
		}
	});
#endif // WG_TINYASR
}

} // namespace WhiteFeatures::LiveTranscribe
