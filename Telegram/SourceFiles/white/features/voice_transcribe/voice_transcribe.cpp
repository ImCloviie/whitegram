// This file is part of Whitegram for Desktop.
#include "white/features/voice_transcribe/voice_transcribe.h"

#include "api/api_transcribes.h"
#include "apiwrap.h"
#include "base/call_delayed.h"
#include "core/file_location.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_file_origin.h"
#include "data/data_media_types.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_instance.h"
#include "lang/lang_text_entity.h"
#include "logs.h"
#include "main/main_session.h"
#include "media/audio/media_audio_ffmpeg_loader.h"
#include "settings.h"
#include "storage/details/storage_file_utilities.h"
#include "storage/storage_account.h"
#include "ui/effects/animations.h"
#include "white/features/voice_transcribe/voice_transcribe_core.h"
#include "white/white_settings.h"

#include <al.h>
#include <crl/crl_queue.h>
#include <zlib.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QPointer>
#include <QtCore/QSaveFile>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace WhiteFeatures::VoiceTranscribe {
namespace {

using namespace Storage::details;

constexpr auto kPackFile = "en-ru-uk.tzf";
constexpr auto kVadFile = "silero_vad.onnx";
constexpr auto kModelsUrl = "https://raw.githubusercontent.com/dkaraush/"
	"tinyasr/bcf0eb100590d737f07952736d9391fa18d88c49/models/";
constexpr auto kCacheFile = "wg_transcripts";
constexpr auto kCacheVersion = qint32(1);
constexpr auto kMaxDuration = 15 * 60 * crl::time(1000);
constexpr auto kUnloadDelay = 60 * crl::time(1000);
constexpr auto kWriteDelay = 3 * crl::time(1000);
constexpr auto kFadeDuration = crl::time(300);

enum class Stage {
	None,
	Model,
	File,
	Worker,
};

struct Account {
	Scheduler scheduler;
	base::flat_map<uint64, std::vector<FullMsgId>> waiters;
	std::shared_ptr<Data::DocumentMedia> media;
	std::shared_ptr<std::atomic<bool>> cancelled;
	Stage stage = Stage::None;
	bool fileRequested = false;
	bool writeScheduled = false;
	rpl::lifetime lifetime;
};

using AccountMap = base::flat_map<
	not_null<Main::Session*>,
	std::unique_ptr<Account>>;
using FadeMap = base::flat_map<
	FullMsgId,
	std::unique_ptr<Ui::Animations::Simple>>;

int UnloadGeneration = 0;
bool DownloadExplicit = false;
bool DownloadCancelled = false;

[[nodiscard]] QString TrNow(const char *ru, const char *en) {
	const auto &lang = Lang::GetInstance();
	const auto isRu = lang.id().startsWith(u"ru"_q)
		|| lang.baseId().startsWith(u"ru"_q);
	return QString::fromUtf8(isRu ? ru : en);
}

[[nodiscard]] QString ModelsDir() {
	return cWorkingDir() + u"tdata/whitegram/speech/"_q;
}

[[nodiscard]] QString ModelPath(const char *name) {
	return ModelsDir() + QString::fromLatin1(name);
}

[[nodiscard]] bool ModelsPresent() {
	return QFile::exists(ModelPath(kPackFile))
		&& QFile::exists(ModelPath(kVadFile));
}

[[nodiscard]] rpl::variable<ModelState> &State() {
	static auto result = rpl::variable<ModelState>(ModelState::Missing);
	return result;
}

[[nodiscard]] rpl::variable<int> &Percent() {
	static auto result = rpl::variable<int>(0);
	return result;
}

[[nodiscard]] crl::queue &Queue() {
	static auto result = crl::queue();
	return result;
}

[[nodiscard]] Models &Engine() {
	// Never freed at exit: a running file pass may still borrow it.
	static auto &result = *new Models();
	return result;
}

[[nodiscard]] QPointer<QNetworkReply> &Download() {
	static auto result = QPointer<QNetworkReply>();
	return result;
}

[[nodiscard]] FadeMap &Fades() {
	static auto result = FadeMap();
	return result;
}

[[nodiscard]] AccountMap &Accounts() {
	static auto result = AccountMap();
	return result;
}

[[nodiscard]] Account *Find(not_null<Main::Session*> session) {
	const auto i = Accounts().find(session);
	return (i != end(Accounts())) ? i->second.get() : nullptr;
}

[[nodiscard]] std::string LanguageSetting() {
	const auto &settings = WhiteSettings::getInstance();
	const auto value = settings.voiceTranscribeLanguage();
	return (value == u"ru"_q || value == u"en"_q)
		? value.toStdString()
		: std::string("auto");
}

[[nodiscard]] DocumentData *VoiceDocument(not_null<HistoryItem*> item) {
	const auto media = item->media();
	const auto document = media ? media->document() : nullptr;
	return (document
		&& (document->isVoiceMessage() || document->isVideoMessage()))
		? document
		: nullptr;
}

void StartFade(not_null<Main::Session*> session, FullMsgId id) {
	auto &fade = Fades()[id];
	fade = std::make_unique<Ui::Animations::Simple>();
	fade->start([=, weak = base::make_weak(session)] {
		const auto strong = weak.get();
		const auto owner = strong ? &strong->data() : nullptr;
		if (const auto item = owner ? owner->message(id) : nullptr) {
			owner->requestItemRepaint(item);
		}
	}, 0., 1., kFadeDuration);
}

void Apply(
		not_null<Main::Session*> session,
		FullMsgId id,
		const QString &text,
		bool pending,
		bool failed = false,
		bool toolong = false) {
	auto result = Api::Transcribes::Entry();
	result.result = text;
	result.pending = pending;
	result.failed = failed;
	result.toolong = toolong;
	auto &transcribes = session->api().transcribes();
	const auto item = session->data().message(id);
	if (item
		&& !text.isEmpty()
		&& transcribes.entry(item).result.isEmpty()) {
		StartFade(session, id);
	}
	transcribes.applyLocal(id, result);
}

void ApplyFinal(
		not_null<Main::Session*> session,
		FullMsgId id,
		const QString &text) {
	const auto shown = text.isEmpty()
		? TrNow("Речь не распознана", "No speech recognized")
		: text;
	Apply(session, id, shown, false);
}

void Read(not_null<Main::Session*> session, Account &account) {
	const auto key = session->local().peekLegacyLocalKey();
	auto file = FileReadDescriptor();
	if (!key
		|| !ReadEncryptedFile(
			file,
			QString::fromLatin1(kCacheFile),
			session->local().basePath(),
			key)) {
		return;
	}
	auto version = qint32();
	auto count = qint32();
	file.stream >> version >> count;
	if (!CheckStreamStatus(file.stream) || version != kCacheVersion) {
		return;
	}
	auto entries = std::vector<CacheEntry>();
	entries.reserve(std::max(count, 0));
	for (auto i = 0; i < count; ++i) {
		auto id = quint64();
		auto lang = QString();
		auto text = QString();
		file.stream >> id >> lang >> text;
		if (!CheckStreamStatus(file.stream)) {
			return;
		}
		entries.push_back({
			id,
			lang.toStdString(),
			text.toStdString(),
		});
	}
	account.scheduler.restore(std::move(entries));
}

void Write(not_null<Main::Session*> session, const Account &account) {
	const auto key = session->local().peekLegacyLocalKey();
	if (!key) {
		return;
	}
	const auto &entries = account.scheduler.entries();
	auto size = sizeof(qint32) * 2;
	for (const auto &entry : entries) {
		size += sizeof(quint64)
			+ 2 * sizeof(quint32)
			+ 2 * (entry.lang.size() + entry.text.size());
	}
	auto data = EncryptedDescriptor(uint32(size));
	data.stream << kCacheVersion << qint32(entries.size());
	for (const auto &entry : entries) {
		data.stream
			<< quint64(entry.id)
			<< QString::fromStdString(entry.lang)
			<< QString::fromStdString(entry.text);
	}
	auto file = FileWriteDescriptor(
		QString::fromLatin1(kCacheFile),
		session->local().basePath());
	file.writeEncrypted(data, key);
}

void ScheduleWrite(not_null<Main::Session*> session) {
	const auto account = Find(session);
	if (!account || account->writeScheduled) {
		return;
	}
	account->writeScheduled = true;
	base::call_delayed(kWriteDelay, session, [=] {
		if (const auto account = Find(session)) {
			account->writeScheduled = false;
			Write(session, *account);
		}
	});
}

void Start(not_null<Main::Session*> session);
void StartDownload(bool explicitly);

[[nodiscard]] Account &Get(not_null<Main::Session*> session) {
	if (const auto account = Find(session)) {
		return *account;
	}
	auto &account = *Accounts().emplace(
		session,
		std::make_unique<Account>()).first->second;
	Read(session, account);
	session->downloaderTaskFinished(
	) | rpl::filter([=] {
		const auto account = Find(session);
		return account && account->stage == Stage::File;
	}) | rpl::on_next([=] {
		Start(session);
	}, account.lifetime);
	session->lifetime().add([=] {
		const auto account = Find(session);
		if (account && account->cancelled) {
			*account->cancelled = true;
		}
		Accounts().remove(session);
	});
	return account;
}

void ScheduleUnload() {
	for (const auto &[session, account] : Accounts()) {
		if (!account->scheduler.idle()) {
			return;
		}
	}
	const auto generation = ++UnloadGeneration;
	base::call_delayed(kUnloadDelay, [=] {
		if (generation == UnloadGeneration) {
			Queue().async([] { Engine() = nullptr; });
		}
	});
}

void Next(not_null<Main::Session*> session) {
	const auto account = Find(session);
	if (account
		&& !account->scheduler.running()
		&& account->scheduler.takeNext()) {
		Start(session);
	} else {
		ScheduleUnload();
	}
}

void Done(
		not_null<Main::Session*> session,
		uint64 documentId,
		std::optional<std::string> result) {
	const auto account = Find(session);
	if (!account) {
		return;
	}
	const auto &running = account->scheduler.running();
	if (!running || running->id != documentId) {
		return;
	}
	const auto cancelled = account->cancelled && *account->cancelled;
	if (cancelled) {
		result = std::nullopt;
	}
	account->scheduler.finish(documentId, result);
	account->media = nullptr;
	account->cancelled = nullptr;
	account->stage = Stage::None;
	account->fileRequested = false;
	const auto waiters = account->waiters.take(
		documentId
	).value_or(std::vector<FullMsgId>());
	const auto text = result
		? QString::fromStdString(*result)
		: QString();
	for (const auto &id : waiters) {
		if (cancelled) {
			break;
		} else if (result) {
			ApplyFinal(session, id, text);
		} else {
			Apply(session, id, QString(), false, true);
		}
	}
	if (result) {
		ScheduleWrite(session);
	}
	Next(session);
}

void ApplyPartial(
		not_null<Main::Session*> session,
		uint64 documentId,
		const QString &text) {
	const auto account = Find(session);
	if (!account) {
		return;
	}
	const auto &running = account->scheduler.running();
	if (running && running->id == documentId) {
		for (const auto &id : account->waiters[documentId]) {
			Apply(session, id, text, true);
		}
	}
}

void ShowModelProgress() {
	const auto text = TrNow(
		"Скачиваю модель распознавания речи, 33 МБ: %1%. "
		"Нажмите кнопку ещё раз, чтобы отменить.",
		"Downloading the speech model, 33 MB: %1%. "
		"Click the button again to cancel."
	).arg(Percent().current());
	for (const auto &[session, account] : Accounts()) {
		const auto &running = account->scheduler.running();
		if (running && account->stage == Stage::Model) {
			ApplyPartial(session, running->id, text);
		}
	}
}

void ModelReady(bool ok) {
	for (const auto &[session, account] : Accounts()) {
		const auto &running = account->scheduler.running();
		if (!running || account->stage != Stage::Model) {
			continue;
		} else if (ok) {
			ApplyPartial(session, running->id, QString());
			Start(session);
		} else {
			Done(session, running->id, std::nullopt);
		}
	}
}

void CancelDownload() {
	if (const auto reply = Download().data()) {
		DownloadCancelled = true;
		reply->abort();
	}
}

void StopUnusedDownload() {
	if (!Download() || DownloadExplicit) {
		return;
	}
	for (const auto &[session, account] : Accounts()) {
		if (account->scheduler.running()
			&& account->stage == Stage::Model) {
			return;
		}
	}
	CancelDownload();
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
		result.append(
			buffer.constData(),
			buffer.size() - stream.avail_out);
	}
	inflateEnd(&stream);
	return (code == Z_STREAM_END) ? result : QByteArray();
}

void ReportProgress(qint64 received, qint64 total) {
	const auto percent = (total > 0) ? int(received * 100 / total) : 0;
	if (percent != Percent().current()) {
		Percent() = percent;
		ShowModelProgress();
	}
}

void DownloadFile(
		const QString &name,
		bool progress,
		Fn<void(bool)> done) {
	static auto manager = QNetworkAccessManager();
	auto request = QNetworkRequest(
		QUrl(QString::fromLatin1(kModelsUrl) + name + u".gz"_q));
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::NoLessSafeRedirectPolicy);
	const auto reply = manager.get(request);
	Download() = reply;
	if (progress) {
		QObject::connect(
			reply,
			&QNetworkReply::downloadProgress,
			reply,
			ReportProgress);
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
			LOG(("VoiceTranscribe: download of %1 failed: %2"
				).arg(name, reply->errorString()));
		}
		done(ok);
	});
}

[[nodiscard]] int Channels(int format) {
	return (format == AL_FORMAT_STEREO16)
		? 2
		: (format == AL_FORMAT_MONO16)
		? 1
		: 0;
}

[[nodiscard]] std::vector<float> Decode(
		const Core::FileLocation &location,
		const QByteArray &bytes) {
	auto loader = Media::FFMpegLoader(location, bytes, bytes::vector());
	if (!loader.open(0)) {
		return {};
	}
	const auto channels = Channels(loader.format());
	const auto frequency = loader.samplesFrequency();
	if (!channels
		|| frequency < kSampleRate
		|| frequency % kSampleRate) {
		return {};
	}
	auto result = std::vector<float>();
	using Error = Media::AudioPlayerLoader::ReadError;
	while (true) {
		const auto read = loader.readMore();
		if (const auto error = std::get_if<Error>(&read)) {
			if (*error == Error::Retry
				|| *error == Error::RetryNotQueued) {
				continue;
			}
			break;
		}
		const auto span = std::get<bytes::const_span>(read);
		Downmix(
			result,
			reinterpret_cast<const std::int16_t*>(span.data()),
			span.size() / sizeof(std::int16_t),
			channels,
			frequency / kSampleRate);
	}
	return result;
}

[[nodiscard]] bool EnsureModels() {
	auto &engine = Engine();
	if (!engine) {
		auto error = std::string();
		engine = AcquireModels(
			ModelPath(kPackFile).toStdWString(),
			ModelPath(kVadFile).toStdWString(),
			&error);
		if (!engine) {
			LOG(("VoiceTranscribe: model load failed: %1"
				).arg(QString::fromStdString(error)));
		}
	}
	return engine != nullptr;
}

void Work(
		base::weak_ptr<Main::Session> weak,
		uint64 documentId,
		std::string langs,
		std::shared_ptr<std::atomic<bool>> cancelled,
		Core::FileLocation location,
		QByteArray bytes) {
	const auto pcm = Decode(location, bytes);
	auto result = std::optional<std::string>();
	if (pcm.empty()) {
		LOG(("VoiceTranscribe: could not decode the audio."));
	} else if (!*cancelled && EnsureModels()) {
		const auto partial = [=](const std::string &utf8) {
			const auto text = QString::fromStdString(utf8);
			crl::on_main(weak, [=] {
				ApplyPartial(weak.get(), documentId, text);
			});
		};
		result = Recognize(
			Engine().get(),
			pcm,
			langs,
			*cancelled,
			partial);
	}
	crl::on_main(weak, [=] {
		Done(weak.get(), documentId, result);
	});
}

void Start(not_null<Main::Session*> session) {
	const auto account = Find(session);
	if (!account || !account->scheduler.running()) {
		return;
	}
	++UnloadGeneration;
	const auto job = *account->scheduler.running();
	const auto origin = [&]() -> std::optional<FullMsgId> {
		const auto &waiters = account->waiters[job.id];
		return waiters.empty()
			? std::optional<FullMsgId>()
			: waiters.front();
	}();
	if (!origin) {
		Done(session, job.id, std::nullopt);
		return;
	}
	RefreshModelState();
	if (State().current() != ModelState::Ready) {
		account->stage = Stage::Model;
		StartDownload(false);
		return;
	}
	const auto document = session->data().document(job.id);
	if (!account->media) {
		account->media = document->createMediaView();
	}
	if (!account->media->loaded()) {
		account->stage = Stage::File;
		if (document->loading()) {
			return;
		} else if (account->fileRequested) {
			Done(session, job.id, std::nullopt);
			return;
		}
		account->fileRequested = true;
		document->save(Data::FileOrigin(*origin), QString());
		return;
	}
	account->stage = Stage::Worker;
	account->cancelled = std::make_shared<std::atomic<bool>>(false);
	Queue().async([
		weak = base::make_weak(session),
		id = job.id,
		langs = (job.lang == "auto")
			? std::string(kAutoLangs)
			: job.lang,
		cancelled = account->cancelled,
		location = document->location(true),
		bytes = account->media->bytes()
	] {
		Work(weak, id, langs, cancelled, location, bytes);
	});
}

void StartDownload(bool explicitly) {
	DownloadExplicit = DownloadExplicit || explicitly;
	if (State().current() == ModelState::Downloading) {
		return;
	} else if (ModelsPresent()) {
		State() = ModelState::Ready;
		return;
	}
	State() = ModelState::Downloading;
	Percent() = 0;
	ShowModelProgress();
	const auto finish = [](bool ok) {
		Download() = nullptr;
		DownloadExplicit = false;
		State() = std::exchange(DownloadCancelled, false)
			? ModelState::Missing
			: ModelState::Failed;
		if (ok) {
			RefreshModelState();
		}
		ModelReady(State().current() == ModelState::Ready);
	};
	const auto pack = QString::fromLatin1(kPackFile);
	const auto fetchPack = [=] {
		if (QFile::exists(ModelsDir() + pack)) {
			finish(true);
		} else {
			DownloadFile(pack, true, finish);
		}
	};
	if (QFile::exists(ModelPath(kVadFile))) {
		fetchPack();
		return;
	}
	DownloadFile(QString::fromLatin1(kVadFile), false, [=](bool ok) {
		if (ok) {
			fetchPack();
		} else {
			finish(false);
		}
	});
}

} // namespace

bool Available() {
#ifdef WG_TINYASR
	return true;
#else // WG_TINYASR
	return false;
#endif // WG_TINYASR
}

bool Local() {
	return Available()
		&& WhiteSettings::getInstance().voiceTranscribeLocal();
}

bool Request(not_null<HistoryItem*> item) {
	const auto document = VoiceDocument(item);
	if (!document) {
		return false;
	}
	const auto session = &item->history()->session();
	const auto id = item->fullId();
	auto &account = Get(session);
	if (document->duration() > kMaxDuration) {
		Apply(session, id, QString(), false, true, true);
		return true;
	}
	const auto lang = LanguageSetting();
	const auto text = account.scheduler.cached(document->id, lang);
	if (text) {
		ApplyFinal(session, id, QString::fromStdString(*text));
		return true;
	}
	auto &waiters = account.waiters[document->id];
	if (!ranges::contains(waiters, id)) {
		waiters.push_back(id);
	}
	account.scheduler.request(document->id, lang);
	if (account.stage == Stage::Model) {
		ShowModelProgress();
	}
	Next(session);
	return true;
}

void Cancel(not_null<HistoryItem*> item) {
	const auto document = VoiceDocument(item);
	const auto session = &item->history()->session();
	const auto account = Find(session);
	if (!document || !account) {
		return;
	}
	const auto i = account->waiters.find(document->id);
	if (i == end(account->waiters)) {
		return;
	}
	auto &waiters = i->second;
	waiters.erase(ranges::remove(waiters, item->fullId()), end(waiters));
	if (!waiters.empty()) {
		return;
	}
	account->waiters.erase(i);
	account->scheduler.cancel(document->id);
	const auto &running = account->scheduler.running();
	if (!running || running->id != document->id) {
		return;
	} else if (account->cancelled) {
		*account->cancelled = true;
	} else {
		Done(session, document->id, std::nullopt);
		StopUnusedDownload();
	}
}

void ButtonShown(not_null<HistoryItem*> item) {
	const auto &settings = WhiteSettings::getInstance();
	const auto document = VoiceDocument(item);
	const auto limit = settings.voiceTranscribeAutoLimit()
		* crl::time(1000);
	if (!Local()
		|| !settings.voiceTranscribeAuto()
		|| !document
		|| document->duration() > limit) {
		return;
	}
	RefreshModelState();
	if (State().current() != ModelState::Ready) {
		return;
	}
	const auto session = &item->history()->session();
	const auto id = item->fullId();
	crl::on_main(session, [=] {
		const auto item = session->data().message(id);
		if (!item || !item->isHistoryEntry() || item->isLocal()) {
			return;
		}
		auto &transcribes = session->api().transcribes();
		const auto &entry = transcribes.entry(item);
		if (!entry.shown
			&& !entry.local
			&& !entry.requestId
			&& !entry.failed
			&& entry.result.isEmpty()) {
			transcribes.toggle(item);
		}
	});
}

rpl::producer<ModelState> ModelStateValue() {
	return State().value();
}

rpl::producer<int> DownloadPercentValue() {
	return Percent().value();
}

void RefreshModelState() {
	if (State().current() != ModelState::Downloading) {
		State() = ModelsPresent()
			? ModelState::Ready
			: ModelState::Missing;
	}
}

void ToggleModelDownload() {
	RefreshModelState();
	if (State().current() == ModelState::Downloading) {
		CancelDownload();
	} else if (State().current() != ModelState::Ready) {
		StartDownload(true);
	}
}

TextWithEntities LocalMark() {
	return TextWithEntities{ u"\n"_q }.append(tr::italic(TrNow(
		"расшифровано на этом компьютере",
		"transcribed on this computer")));
}

float64 TextOpacity(not_null<HistoryItem*> item) {
	auto &fades = Fades();
	const auto i = fades.find(item->fullId());
	if (i == end(fades)) {
		return 1.;
	} else if (!i->second->animating()) {
		fades.erase(i);
		return 1.;
	}
	return i->second->value(1.);
}

int CachedCount(not_null<Main::Session*> session) {
	return int(Get(session).scheduler.entries().size());
}

void ClearCache(not_null<Main::Session*> session) {
	auto &account = Get(session);
	account.scheduler.restore({});
	Write(session, account);
}

} // namespace WhiteFeatures::VoiceTranscribe
