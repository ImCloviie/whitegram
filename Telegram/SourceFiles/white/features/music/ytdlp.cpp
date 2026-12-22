/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "white/features/music/ytdlp.h"

#include "white/white_settings.h"
#include "logs.h"
#include "settings.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#ifdef Q_OS_WIN
#include <windows.h>
#endif // Q_OS_WIN

namespace Whitegram::Music::YtDlp {
namespace {

// The only build this client runs: checked by size and SHA-256.
constexpr auto kTag = "2026.11.23";
constexpr auto kExeSha256
	= "622ed48023cac1daa52a3bf3a6ac38f03514de214b5f0fa069389fd0f6d17e5c";
constexpr auto kExeSize = 23627865LL;

constexpr auto kSearchCount = 20;
// A SoundCloud search took 49 to 65 seconds through a VPN.
constexpr auto kSearchTimeout = 90 * 1000;
constexpr auto kDownloadTimeout = 180 * 1000;
constexpr auto kInstallTimeout = 30 * 1000;
constexpr auto kMaxJson = 8 * 1024 * 1024;
constexpr auto kMaxErrors = 64 * 1024;
constexpr auto kMaxQuery = 200;
constexpr auto kMaxUrl = 1024;
constexpr auto kMaxText = 300;
constexpr auto kMaxAudioSize = qint64(150 * 1024 * 1024);

enum class Site {
	YouTube,
	SoundCloud,
	Link,
};

struct Result {
	bool ok = false;
	QByteArray out;
	QString error;
};

struct State {
	QPointer<QNetworkReply> reply;
	int progress = -1;
	QString error;
	rpl::event_stream<> changes;
	bool verified = false;
	qint64 verifiedTime = 0;
	std::vector<Fn<void(bool)>> verifying;
	Fn<void()> cancelSearch;
};

[[nodiscard]] State &Instance() {
	static State state;
	return state;
}

[[nodiscard]] QString Utf(const char *text) {
	return QString::fromUtf8(text);
}

[[nodiscard]] QString Dir() {
	return cWorkingDir() + u"tdata/whitegram/yt-dlp/"_q;
}

[[nodiscard]] QString ExePath() {
	return Dir() + u"yt-dlp.exe"_q;
}

[[nodiscard]] qint64 ExeTime() {
	return QFileInfo(ExePath()).lastModified().toMSecsSinceEpoch();
}

[[nodiscard]] QString HttpUrl(const QString &text, bool httpsOnly = false) {
	const auto trimmed = text.trimmed();
	if (trimmed.isEmpty() || trimmed.size() > kMaxUrl) {
		return QString();
	}
	const auto url = QUrl(trimmed);
	const auto scheme = url.scheme();
	const auto allowed = (scheme == u"https"_q)
		|| (!httpsOnly && scheme == u"http"_q);
	return (url.isValid() && allowed && !url.host().isEmpty())
		? url.toString(QUrl::FullyEncoded)
		: QString();
}

[[nodiscard]] bool HostIs(const QString &link, const QString &domain) {
	const auto host = QUrl(link).host().toLower();
	return (host == domain) || host.endsWith(u'.' + domain);
}

[[nodiscard]] bool IsLink(const QString &query) {
	const auto text = query.trimmed();
	return (text.startsWith(u"http://"_q, Qt::CaseInsensitive)
		|| text.startsWith(u"https://"_q, Qt::CaseInsensitive))
		&& !HttpUrl(text).isEmpty();
}

[[nodiscard]] QString Text(const QJsonObject &json, const QString &key) {
	return json.value(key).toString().simplified().left(kMaxText);
}

[[nodiscard]] QString Artwork(const QJsonObject &json) {
	const auto single = HttpUrl(json.value(u"thumbnail"_q).toString(), true);
	if (!single.isEmpty()) {
		return single;
	}
	// The list goes from the smallest picture to the largest.
	const auto list = json.value(u"thumbnails"_q).toArray();
	for (auto i = list.size(); i > 0; --i) {
		const auto url = HttpUrl(
			list.at(i - 1).toObject().value(u"url"_q).toString(),
			true);
		if (!url.isEmpty()) {
			return url;
		}
	}
	return QString();
}

[[nodiscard]] std::optional<Track> ParseEntry(
		const QJsonObject &json,
		Site site) {
	const auto live = json.value(u"live_status"_q).toString();
	if (json.value(u"_type"_q).toString() == u"playlist"_q
		|| live == u"is_live"_q
		|| live == u"is_upcoming"_q) {
		return std::nullopt;
	}
	auto link = HttpUrl(json.value(u"webpage_url"_q).toString());
	if (link.isEmpty()) {
		link = HttpUrl(json.value(u"url"_q).toString());
	}
	if (link.isEmpty()) {
		return std::nullopt;
	}
	const auto youtube = HostIs(link, u"youtube.com"_q)
		|| HostIs(link, u"youtu.be"_q);
	const auto soundcloud = HostIs(link, u"soundcloud.com"_q);
	if ((site == Site::YouTube && !youtube)
		|| (site == Site::SoundCloud && !soundcloud)) {
		return std::nullopt;
	}
	auto result = Track();
	result.source = youtube
		? u"youtube"_q
		: soundcloud
		? u"scdl"_q
		: u"ytdlp"_q;
	result.id = link;
	result.permalink = link;
	result.uploader = Text(json, u"uploader"_q);
	if (result.uploader.isEmpty()) {
		result.uploader = Text(json, u"channel"_q);
	}
	if (result.uploader.endsWith(u" - Topic"_q)) {
		result.uploader.chop(8);
	}
	result.title = Text(json, u"track"_q);
	result.artist = Text(json, u"artist"_q);
	if (result.artist.isEmpty()) {
		result.artist = json.value(u"artists"_q).toArray().at(0).toString(
			).simplified().left(kMaxText);
	}
	if (result.title.isEmpty() || result.artist.isEmpty()) {
		const auto full = Text(json, u"title"_q);
		const auto dash = full.indexOf(u" - "_q);
		// Uploads are mostly named "Artist - Title": lyrics need them apart.
		result.artist = (dash > 0) ? full.left(dash).trimmed() : result.uploader;
		result.title = (dash > 0) ? full.mid(dash + 3).trimmed() : full;
	}
	if (result.title.isEmpty()) {
		return std::nullopt;
	}
	const auto duration = json.value(u"duration"_q).toDouble();
	if (duration > 0. && duration < 86400.) {
		result.durationMs = int64(duration * 1000.);
	}
	result.artworkUrl = Artwork(json);
	result.uploaderUrl = HttpUrl(json.value(u"uploader_url"_q).toString(), true);
	if (result.uploaderUrl.isEmpty()) {
		result.uploaderUrl = HttpUrl(
			json.value(u"channel_url"_q).toString(),
			true);
	}
	return result;
}

[[nodiscard]] std::vector<Track> ParseEntries(
		const QByteArray &bytes,
		Site site) {
	const auto root = QJsonDocument::fromJson(bytes).object();
	auto list = root.value(u"entries"_q).toArray();
	if (!root.isEmpty() && !root.contains(u"entries"_q)) {
		list.push_back(root);
	}
	auto result = std::vector<Track>();
	for (const auto &value : list) {
		if (int(result.size()) >= kSearchCount) {
			break;
		} else if (auto track = ParseEntry(value.toObject(), site)) {
			result.push_back(std::move(*track));
		}
	}
	return result;
}

[[nodiscard]] QString FriendlyError(const QByteArray &errors, int code) {
	auto line = QString();
	const auto parts = QString::fromUtf8(errors).split(u'\n', Qt::SkipEmptyParts);
	for (const auto &part : parts) {
		if (part.startsWith(u"ERROR:"_q)) {
			line = part.mid(6);
		}
	}
	const auto has = [&](const char *text) {
		return line.contains(QString::fromLatin1(text), Qt::CaseInsensitive);
	};
	if (line.isEmpty()) {
		return Utf("yt-dlp завершился с кодом ") + QString::number(code);
	} else if (has("Sign in to confirm")) {
		return Utf("YouTube просит подтвердить, что вы не бот. "
			"Попробуйте позже.");
	} else if (has("Failed to establish a new connection")
		|| has("timed out")
		|| has("getaddrinfo failed")) {
		return Utf("Нет связи с сайтом. Включите VPN или укажите прокси "
			"для yt-dlp в настройках музыкального островка.");
	} else if (has("HTTP Error 429")) {
		return Utf("Сайт ограничил частоту запросов. Попробуйте позже.");
	} else if (has("in your country") || has("geo restrict")) {
		return Utf("Трек недоступен в вашем регионе.");
	} else if (has("Private video")) {
		return Utf("Это приватное видео.");
	} else if (has("Unsupported URL")) {
		return Utf("yt-dlp не поддерживает эту ссылку.");
	}
	static const auto control = QRegularExpression(u"[\\x00-\\x1f\\x7f]"_q);
	return line.remove(control).trimmed().left(200);
}

#ifdef Q_OS_WIN
// The exe is a launcher plus a child: only a job stops them both.
[[nodiscard]] HANDLE KillOnCloseJob(qint64 pid) {
	const auto job = CreateJobObjectW(nullptr, nullptr);
	if (!job) {
		return nullptr;
	}
	auto info = JOBOBJECT_EXTENDED_LIMIT_INFORMATION();
	info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	SetInformationJobObject(
		job,
		JobObjectExtendedLimitInformation,
		&info,
		sizeof(info));
	const auto process = OpenProcess(
		PROCESS_SET_QUOTA | PROCESS_TERMINATE,
		FALSE,
		DWORD(pid));
	if (process) {
		AssignProcessToJobObject(job, process);
		CloseHandle(process);
	}
	return job;
}
#endif // Q_OS_WIN

[[nodiscard]] QStringList CommonArgs() {
	const auto proxy = WhiteSettings::getInstance().musicYtDlpProxy().trimmed();
	const auto route = (!proxy.isEmpty() && ValidProxy(proxy))
		? QStringList{ u"--proxy"_q, proxy }
		: QStringList();
	return route + QStringList{
		u"--ignore-config"_q,
		u"--no-plugin-dirs"_q,
		u"--no-update"_q,
		u"--no-warnings"_q,
		u"--no-progress"_q,
		u"--color"_q, u"never"_q,
		u"--encoding"_q, u"utf-8"_q,
		u"--socket-timeout"_q, u"15"_q,
		u"--cache-dir"_q, Dir() + u"cache"_q,
	};
}

// Returns a function that stops the run; "done" is still called then.
Fn<void()> Run(
		const QStringList &args,
		int timeout,
		Fn<void(Result)> done) {
	const auto process = new QProcess(QCoreApplication::instance());
	const auto out = std::make_shared<QByteArray>();
	const auto errors = std::make_shared<QByteArray>();
	const auto failure = std::make_shared<QString>();
	const auto finished = std::make_shared<bool>(false);
	const auto job = std::make_shared<void*>(nullptr);
	const auto closeJob = [=] {
#ifdef Q_OS_WIN
		if (const auto handle = base::take(*job)) {
			CloseHandle(HANDLE(handle));
		}
#endif // Q_OS_WIN
	};
	const auto stop = [=](const QString &why) {
		if (*finished) {
			return;
		} else if (failure->isEmpty()) {
			*failure = why;
		}
		closeJob();
		process->kill();
	};
	const auto finish = [=] {
		if (std::exchange(*finished, true)) {
			return;
		}
		closeJob();
		process->deleteLater();
		auto result = Result{ .out = std::move(*out) };
		if (!failure->isEmpty()) {
			result.error = *failure;
		} else if (process->exitStatus() != QProcess::NormalExit
			|| process->exitCode() != 0) {
			result.error = FriendlyError(*errors, process->exitCode());
		} else {
			result.ok = true;
		}
		done(std::move(result));
	};
	process->setProgram(ExePath());
	process->setArguments(CommonArgs() + args);
	process->setWorkingDirectory(Dir());
	process->setStandardInputFile(QProcess::nullDevice());
#ifdef Q_OS_WIN
	process->setCreateProcessArgumentsModifier([](
			QProcess::CreateProcessArguments *args) {
		args->flags |= CREATE_NO_WINDOW;
	});
#endif // Q_OS_WIN
	QObject::connect(process, &QProcess::started, process, [=] {
#ifdef Q_OS_WIN
		*job = KillOnCloseJob(process->processId());
#endif // Q_OS_WIN
	});
	QObject::connect(process, &QProcess::readyReadStandardOutput, process, [=] {
		out->append(process->readAllStandardOutput());
		if (out->size() > kMaxJson) {
			stop(Utf("yt-dlp ответил слишком большим списком"));
		}
	});
	QObject::connect(process, &QProcess::readyReadStandardError, process, [=] {
		errors->append(process->readAllStandardError());
		if (errors->size() > kMaxErrors) {
			*errors = errors->right(kMaxErrors / 4);
		}
	});
	QObject::connect(
		process,
		qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
		process,
		[=](int, QProcess::ExitStatus) { finish(); });
	QObject::connect(
		process,
		&QProcess::errorOccurred,
		process,
		[=](QProcess::ProcessError error) {
			if (error == QProcess::FailedToStart) {
				*failure = Utf("yt-dlp не запустился");
				finish();
			}
		});
	QTimer::singleShot(timeout, process, [=] {
		stop(Utf("yt-dlp не ответил вовремя"));
	});
	process->start();
	return [=] { stop(u"canceled"_q); };
}

[[nodiscard]] bool HashMatches(const QString &path) {
	auto file = QFile(path);
	auto hash = QCryptographicHash(QCryptographicHash::Sha256);
	return file.open(QIODevice::ReadOnly)
		&& (file.size() == kExeSize)
		&& hash.addData(&file)
		&& (hash.result().toHex() == QByteArray(kExeSha256));
}

// The hash is checked once per run of the app and after the file changes.
void WhenVerified(Fn<void(bool)> done) {
	auto &state = Instance();
	const auto time = ExeTime();
	if (!Installed()) {
		done(false);
		return;
	} else if (state.verified && state.verifiedTime == time) {
		done(true);
		return;
	}
	state.verifying.push_back(std::move(done));
	if (state.verifying.size() > 1) {
		return;
	}
	crl::async([=, path = ExePath()] {
		const auto ok = HashMatches(path);
		crl::on_main([=] {
			auto &state = Instance();
			state.verified = ok;
			state.verifiedTime = time;
			if (!ok) {
				LOG(("YtDlp Error: %1 does not match the pinned hash").arg(path));
				QFile::remove(path);
			}
			for (const auto &callback : base::take(state.verifying)) {
				callback(ok);
			}
		});
	});
}

[[nodiscard]] QString Missing() {
	return Utf("yt-dlp не установлен или повреждён, скачайте его заново");
}

[[nodiscard]] bool StoreExe(const QByteArray &bytes) {
	const auto sha256 = QCryptographicHash::hash(
		bytes,
		QCryptographicHash::Sha256).toHex();
	if (bytes.size() != kExeSize || sha256 != QByteArray(kExeSha256)) {
		LOG(("YtDlp Error: download rejected, size %1, sha256 %2"
			).arg(bytes.size()
			).arg(QString::fromLatin1(sha256)));
		return false;
	}
	const auto path = ExePath();
	const auto part = path + u".part"_q;
	auto file = QFile(part);
	if (!QDir().mkpath(Dir())
		|| !file.open(QIODevice::WriteOnly | QIODevice::Truncate)
		|| file.write(bytes) != bytes.size()) {
		return false;
	}
	file.close();
	QFile::remove(path);
	return QFile::rename(part, path);
}

void FinishInstall(const QString &error) {
	auto &state = Instance();
	state.progress = -1;
	state.error = error;
	state.verified = error.isEmpty();
	state.verifiedTime = ExeTime();
	state.changes.fire({});
}

} // namespace

bool Enabled() {
#ifdef Q_OS_WIN
	return WhiteSettings::getInstance().musicYtDlpEnabled();
#else // Q_OS_WIN
	return false;
#endif // Q_OS_WIN
}

bool Installed() {
	return QFileInfo(ExePath()).size() == kExeSize;
}

bool Wanted(Source source, const QString &query) {
	return Enabled()
		&& (source != Source::Telegram)
		&& (source == Source::YouTube
			|| source == Source::SoundCloud
			|| IsLink(query));
}

bool ValidProxy(const QString &proxy) {
	static const auto schemes = QStringList{
		u"http"_q,
		u"https"_q,
		u"socks4"_q,
		u"socks4a"_q,
		u"socks5"_q,
		u"socks5h"_q,
	};
	const auto url = QUrl(proxy.trimmed());
	return (proxy.size() <= kMaxUrl)
		&& url.isValid()
		&& schemes.contains(url.scheme())
		&& !url.host().isEmpty();
}

int InstallProgress() {
	return Instance().progress;
}

QString InstallError() {
	return Instance().error;
}

rpl::producer<> InstallChanges() {
	return Instance().changes.events();
}

void Install() {
	auto &state = Instance();
	if (state.progress >= 0 || !Enabled()) {
		return;
	}
	auto request = QNetworkRequest(QUrl(
		u"https://github.com/yt-dlp/yt-dlp/releases/download/"_q
			+ QString::fromLatin1(kTag)
			+ u"/yt-dlp.exe"_q));
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::NoLessSafeRedirectPolicy);
	request.setTransferTimeout(kInstallTimeout);
	static const auto manager = new QNetworkAccessManager(
		QCoreApplication::instance());
	const auto reply = manager->get(request);
	state.reply = reply;
	state.progress = 0;
	state.error = QString();
	state.changes.fire({});
	QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [=](
			qint64 received,
			qint64) {
		if (received > kExeSize) {
			reply->abort();
			return;
		}
		auto &state = Instance();
		state.progress = int(received * 100 / kExeSize);
		state.changes.fire({});
	});
	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		reply->deleteLater();
		if (reply->error() != QNetworkReply::NoError) {
			LOG(("YtDlp Error: download failed: %1").arg(reply->errorString()));
			FinishInstall(Utf("не удалось скачать файл с github.com"));
			return;
		}
		crl::async([bytes = reply->readAll()] {
			const auto ok = StoreExe(bytes);
			crl::on_main([=] {
				FinishInstall(ok
					? QString()
					: Utf("файл не прошёл проверку SHA-256 или не записался"));
			});
		});
	});
}

void Search(
		const QString &query,
		Source source,
		Fn<void(SearchResult)> done) {
	const auto link = IsLink(query);
	const auto site = link
		? Site::Link
		: (source == Source::SoundCloud)
		? Site::SoundCloud
		: Site::YouTube;
	const auto count = QString::number(kSearchCount);
	// The prefix or the http scheme opens the target, "--" comes before it.
	const auto target = link
		? HttpUrl(query)
		: ((site == Site::SoundCloud ? u"scsearch"_q : u"ytsearch"_q)
			+ count
			+ u':'
			+ query.simplified().left(kMaxQuery));
	if (const auto cancel = base::take(Instance().cancelSearch)) {
		cancel();
	}
	WhenVerified([=](bool ok) {
		if (!ok) {
			done({ .error = Missing() });
			return;
		}
		Instance().cancelSearch = Run({
			u"--flat-playlist"_q,
			u"--no-playlist"_q,
			u"--playlist-items"_q, u"1:"_q + count,
			u"-J"_q,
			u"--"_q,
			target,
		}, kSearchTimeout, [=](Result result) {
			auto answer = SearchResult{ .error = result.error };
			if (result.ok) {
				answer.tracks = ParseEntries(result.out, site);
			}
			done(std::move(answer));
		});
	});
}

void Download(
		const QString &url,
		const QString &path,
		Fn<void(QString error)> done) {
	const auto link = HttpUrl(url);
	if (link.isEmpty()) {
		done(Utf("Плохая ссылка на трек"));
		return;
	}
	WhenVerified([=](bool ok) {
		if (!ok) {
			done(Missing());
			return;
		}
		const auto clear = [=] {
			QFile::remove(path);
			QFile::remove(path + u".part"_q);
		};
		clear();
		// "%" starts a field of the output template, the path has none.
		auto target = path;
		target.replace(u'%', u"%%"_q);
		Run({
			u"--no-playlist"_q,
			// The last one takes plain audio files: their codecs are unknown.
			u"-f"_q, u"bestaudio[ext=m4a]/bestaudio/best[height<=?0]"_q,
			u"--max-filesize"_q, u"150M"_q,
			u"--match-filters"_q, u"!is_live & duration<=?5400"_q,
			u"--fixup"_q, u"never"_q,
			u"--no-mtime"_q,
			u"--retries"_q, u"3"_q,
			u"-o"_q, target,
			u"--"_q,
			link,
		}, kDownloadTimeout, [=](Result result) {
			const auto size = QFileInfo(path).size();
			if (result.ok && size > 0 && size <= kMaxAudioSize) {
				done(QString());
				return;
			}
			clear();
			done(!result.error.isEmpty()
				? result.error
				: Utf("yt-dlp не скачал трек: нет аудио, прямой эфир, "
					"дольше 90 минут или больше 150 МБ"));
		});
	});
}

} // namespace Whitegram::Music::YtDlp
