// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/spaces/spaces.h"

#include "base/openssl_help.h"
#include "base/random.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/launcher.h"
#include "core/sandbox.h"
#include "lang/lang_instance.h"
#include "storage/storage_domain.h"

#include <QtCore/QDir>
#include <QtCore/QRegularExpression>

#ifdef Q_OS_WIN
#include <windows.h>
#endif // Q_OS_WIN

namespace WhiteFeatures::Spaces {
namespace {

constexpr auto kMagic = quint32(0x57475350);
constexpr auto kMaxPayload = 16 * 1024;
constexpr auto kOpenTimeout = crl::time(90'000);
constexpr auto kPollDelay = 30;
constexpr auto kFolderIdBytes = 4;
constexpr auto kMaxDepth = 8;

struct HandOver {
	QString relative;
	QByteArray key;
	Core::WindowPosition position;
	quint64 readyHandle = 0;
};

QString Root;
std::optional<HandOver> Handed;
rpl::variable<bool> Switching = false;
bool Failed = false;

[[nodiscard]] QString SpacesFolder(const QString &profile) {
	return profile + u"tdata/spaces/"_q;
}

[[nodiscard]] QStringList FoldersIn(const QString &profile) {
	static const auto name = QRegularExpression(u"^[0-9a-f]{8}$"_q);
	auto result = QStringList();
	const auto base = SpacesFolder(profile);
	const auto list = QDir(base).entryList(
		QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden,
		QDir::Name);
	for (const auto &entry : list) {
		if (name.match(entry).hasMatch()) {
			result.push_back(base + entry + '/');
		}
	}
	return result;
}

void AppendFolders(QStringList &to, const QString &profile, int depth) {
	if (depth >= kMaxDepth) {
		return;
	}
	for (const auto &folder : FoldersIn(profile)) {
		to.push_back(folder);
		AppendFolders(to, folder, depth + 1);
	}
}

// A folder without keys is what stays of a removed space with busy files.
[[nodiscard]] bool HasKeys(const QString &folder) {
	auto profiles = QStringList{ folder };
	AppendFolders(profiles, folder, 0);
	return ranges::any_of(profiles, [](const QString &profile) {
		return !QDir(profile + u"tdata"_q).entryList(
			{ u"key_*"_q },
			QDir::Files).isEmpty();
	});
}

void Cleanse(QByteArray &bytes) {
	if (!bytes.isEmpty()) {
		OPENSSL_cleanse(bytes.data(), bytes.size());
		bytes.clear();
	}
}

[[nodiscard]] QByteArray Serialize(
		const HandOver &data,
		quint64 readyHandle) {
	auto result = QByteArray();
	// One allocation, so no part of the key is left in a freed buffer.
	result.reserve(kMaxPayload);
	auto stream = QDataStream(&result, QIODevice::WriteOnly);
	stream.setVersion(QDataStream::Qt_5_1);
	const auto &position = data.position;
	stream
		<< kMagic
		<< data.relative
		<< data.key
		<< qint32(position.moncrc)
		<< qint32(position.maximized)
		<< qint32(position.scale)
		<< qint32(position.x)
		<< qint32(position.y)
		<< qint32(position.w)
		<< qint32(position.h)
		<< readyHandle;
	return result;
}

[[nodiscard]] std::optional<HandOver> Parse(const QByteArray &bytes) {
	auto stream = QDataStream(bytes);
	stream.setVersion(QDataStream::Qt_5_1);
	auto magic = quint32();
	auto result = HandOver();
	qint32 moncrc = 0, maximized = 0, scale = 0, x = 0, y = 0, w = 0, h = 0;
	stream
		>> magic
		>> result.relative
		>> result.key
		>> moncrc
		>> maximized
		>> scale
		>> x
		>> y
		>> w
		>> h
		>> result.readyHandle;
	static const auto valid = QRegularExpression(
		u"^(tdata/spaces/[0-9a-f]{8}/)*$"_q);
	if (stream.status() != QDataStream::Ok
		|| magic != kMagic
		|| !valid.match(result.relative).hasMatch()) {
		return std::nullopt;
	}
	result.position = Core::WindowPosition{
		.moncrc = moncrc,
		.maximized = maximized,
		.scale = scale,
		.x = x,
		.y = y,
		.w = w,
		.h = h,
	};
	return result;
}

#ifdef Q_OS_WIN

[[nodiscard]] bool ReadExact(HANDLE handle, char *to, DWORD size) {
	while (size > 0) {
		auto read = DWORD();
		if (!ReadFile(handle, to, size, &read, nullptr) || !read) {
			return false;
		}
		to += read;
		size -= read;
	}
	return true;
}

[[nodiscard]] QByteArray ReadPayload(quint64 value) {
	const auto handle = reinterpret_cast<HANDLE>(quintptr(value));
	if (!handle || GetFileType(handle) != FILE_TYPE_PIPE) {
		return {};
	}
	const auto guard = gsl::finally([&] { CloseHandle(handle); });
	auto size = quint32();
	if (!ReadExact(handle, reinterpret_cast<char*>(&size), sizeof(size))
		|| !size
		|| size > kMaxPayload) {
		return {};
	}
	auto result = QByteArray(int(size), Qt::Uninitialized);
	return ReadExact(handle, result.data(), size) ? result : QByteArray();
}

struct Started {
	HANDLE process = nullptr;
	HANDLE ready = nullptr;
};

// The two pipe ends are the only handles the new process inherits, and the
// key goes through the pipe, so it is never seen in the command line, in the
// environment or on the disk.
[[nodiscard]] std::optional<Started> Start(const HandOver &data) {
	auto attributes = SECURITY_ATTRIBUTES{ sizeof(SECURITY_ATTRIBUTES) };
	attributes.bInheritHandle = TRUE;
	HANDLE dataRead = nullptr, dataWrite = nullptr;
	HANDLE readyRead = nullptr, readyWrite = nullptr;
	const auto close = [](HANDLE &handle) {
		if (handle) {
			CloseHandle(base::take(handle));
		}
	};
	const auto guard = gsl::finally([&] {
		close(dataRead);
		close(dataWrite);
		close(readyRead);
		close(readyWrite);
	});
	if (!CreatePipe(&dataRead, &dataWrite, &attributes, 2 * kMaxPayload)
		|| !CreatePipe(&readyRead, &readyWrite, &attributes, 0)
		|| !SetHandleInformation(dataWrite, HANDLE_FLAG_INHERIT, 0)
		|| !SetHandleInformation(readyRead, HANDLE_FLAG_INHERIT, 0)) {
		return std::nullopt;
	}

	auto payload = Serialize(
		data,
		quint64(reinterpret_cast<quintptr>(readyWrite)));
	const auto cleanse = gsl::finally([&] { Cleanse(payload); });
	const auto size = quint32(payload.size());
	auto written = DWORD();
	if (size > kMaxPayload
		|| !WriteFile(dataWrite, &size, sizeof(size), &written, nullptr)
		|| !WriteFile(dataWrite, payload.constData(), size, &written, nullptr)
		|| written != size) {
		return std::nullopt;
	}

	auto listSize = SIZE_T();
	InitializeProcThreadAttributeList(nullptr, 1, 0, &listSize);
	auto listBytes = std::vector<char>(listSize);
	const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(
		listBytes.data());
	HANDLE inherited[] = { dataRead, readyWrite };
	if (!InitializeProcThreadAttributeList(list, 1, 0, &listSize)) {
		return std::nullopt;
	}
	const auto listGuard = gsl::finally([&] {
		DeleteProcThreadAttributeList(list);
	});
	if (!UpdateProcThreadAttribute(
			list,
			0,
			PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
			inherited,
			sizeof(inherited),
			nullptr,
			nullptr)) {
		return std::nullopt;
	}

	const auto root = RootDir();
	auto command = u"\"%1\" -noupdate -resume %2"_q
		.arg(QDir::toNativeSeparators(cExeDir() + cExeName()))
		.arg(quint64(reinterpret_cast<quintptr>(dataRead)));
	if (Core::Launcher::Instance().customWorkingDir()) {
		// A backslash before the closing quote would escape it.
		command += u" -workdir \"%1\""_q.arg(QDir(root).absolutePath());
	}
	if (cTestAgent()) {
		command += u" -testagent"_q;
	} else if (Logs::DebugEnabled()) {
		command += u" -debug"_q;
	}
	auto nativeCommand = command.toStdWString();
	const auto nativeExe = QDir::toNativeSeparators(
		cExeDir() + cExeName()).toStdWString();
	const auto nativeRoot = QDir::toNativeSeparators(root).toStdWString();

	auto startup = STARTUPINFOEXW();
	startup.StartupInfo.cb = sizeof(startup);
	startup.lpAttributeList = list;
	auto info = PROCESS_INFORMATION();
	if (!CreateProcessW(
			nativeExe.c_str(),
			nativeCommand.data(),
			nullptr,
			nullptr,
			TRUE,
			EXTENDED_STARTUPINFO_PRESENT,
			nullptr,
			nativeRoot.c_str(),
			&startup.StartupInfo,
			&info)) {
		LOG(("App Error: could not start the second process, error %1."
			).arg(GetLastError()));
		return std::nullopt;
	}
	CloseHandle(info.hThread);
	AllowSetForegroundWindow(info.dwProcessId);
	return Started{
		.process = info.hProcess,
		.ready = base::take(readyRead),
	};
}

[[nodiscard]] bool WaitOpened(Started started) {
	const auto guard = gsl::finally([&] {
		CloseHandle(started.process);
		CloseHandle(started.ready);
	});
	const auto till = crl::now() + kOpenTimeout;
	while (true) {
		const auto exited = WaitForSingleObject(started.process, kPollDelay)
			!= WAIT_TIMEOUT;
		auto available = DWORD();
		if (PeekNamedPipe(
				started.ready,
				nullptr,
				0,
				nullptr,
				&available,
				nullptr)
			&& available > 0) {
			return !exited;
		} else if (exited) {
			return false;
		} else if (crl::now() >= till) {
			TerminateProcess(started.process, 1);
			return false;
		}
	}
}

#endif // Q_OS_WIN

} // namespace

QString Tr(const QString &ru, const QString &en) {
	const auto &lang = Lang::GetInstance();
	return (lang.id().startsWith(u"ru"_q)
		|| lang.baseId().startsWith(u"ru"_q)) ? ru : en;
}

QString TakenText() {
	return Tr(
		u"Этот пароль не подходит. Выбери другой."_q,
		u"This passcode can't be used. Please choose another one."_q);
}

QString RootDir() {
	return Root.isEmpty() ? cWorkingDir() : Root;
}

QString EnterFromHandOver() {
	Root = cWorkingDir();
#ifdef Q_OS_WIN
	const auto value = Core::Launcher::Instance().handOverPipe();
	if (!value) {
		return {};
	}
	auto payload = ReadPayload(value);
	Handed = Parse(payload);
	Cleanse(payload);
	if (!Handed) {
		return {};
	}
	const auto ready = reinterpret_cast<HANDLE>(
		quintptr(Handed->readyHandle));
	if (GetFileType(ready) != FILE_TYPE_PIPE) {
		Handed->readyHandle = 0;
	} else {
		// Programs started from here must not keep the pipe open.
		SetHandleInformation(ready, HANDLE_FLAG_INHERIT, 0);
	}
	const auto folder = Root + Handed->relative;
	if (!Handed->relative.isEmpty() && QDir(folder).exists()) {
		return folder;
	}
#endif // Q_OS_WIN
	return {};
}

bool Supported() {
#ifdef Q_OS_WIN
	return true;
#else // Q_OS_WIN
	// shortcut: the hand-over is written for Windows pipes only, other
	// platforms need their own when they get a build.
	return false;
#endif // Q_OS_WIN
}

bool InSpace() {
	return RootDir() != cWorkingDir();
}

QStringList OtherFolders() {
	auto result = QStringList{ RootDir() };
	AppendFolders(result, RootDir(), 0);
	result.removeAll(cWorkingDir());
	return result;
}

std::vector<Space> Children() {
	auto result = std::vector<Space>();
	for (const auto &folder : FoldersIn(cWorkingDir())) {
		if (!HasKeys(folder)) {
			continue;
		}
		const auto info = QFileInfo(folder + u"tdata"_q);
		const auto created = info.birthTime();
		result.push_back({
			.folder = folder,
			.created = created.isValid() ? created : info.lastModified(),
		});
	}
	ranges::sort(result, ranges::less(), &Space::created);
	return result;
}

bool LockRequired() {
	return InSpace()
		|| ranges::any_of(FoldersIn(cWorkingDir()), HasKeys);
}

QString NewFolder() {
	const auto base = SpacesFolder(cWorkingDir());
	while (true) {
		auto id = QByteArray(kFolderIdBytes, Qt::Uninitialized);
		base::RandomFill(id.data(), id.size());
		const auto result = base + QString::fromLatin1(id.toHex()) + '/';
		if (!QFileInfo::exists(result)) {
			return result;
		}
	}
}

bool Remove(const QString &folder) {
	if (!FoldersIn(cWorkingDir()).contains(folder)) {
		return false;
	}
	// The keys go first: without them the rest can't be opened even if some
	// file is busy and stays.
	auto profiles = QStringList{ folder };
	AppendFolders(profiles, folder, 0);
	for (const auto &profile : profiles) {
		auto keys = QDir(profile + u"tdata"_q);
		for (const auto &name : keys.entryList({ u"key_*"_q }, QDir::Files)) {
			keys.remove(name);
		}
	}
	return QDir(folder).removeRecursively();
}

void RemoveAllFromRoot() {
	Expects(!InSpace());

	for (const auto &folder : FoldersIn(cWorkingDir())) {
		if (!Remove(folder)) {
			LOG(("App Error: could not remove all the profile files."));
		}
	}
	QDir().rmdir(SpacesFolder(cWorkingDir()));
}

void RemoveLeftovers() {
	crl::async([] {
		for (const auto &folder : FoldersIn(cWorkingDir())) {
			if (!HasKeys(folder) && !Remove(folder)) {
				LOG(("App Error: could not remove leftover profile files."));
			}
		}
		QDir().rmdir(SpacesFolder(cWorkingDir()));
	});
}

bool Resuming() {
	return Handed.has_value();
}

Storage::PasscodeDerivation TakeDerivation() {
	Expects(Handed.has_value());

	auto result = Storage::PasscodeDerivation::FromHandOver(Handed->key);
	Cleanse(Handed->key);
	return result;
}

std::optional<Core::WindowPosition> HandedPosition() {
	return (Handed && Handed->position.w > 0 && Handed->position.h > 0)
		? std::make_optional(Handed->position)
		: std::nullopt;
}

void NotifyOpened() {
#ifdef Q_OS_WIN
	if (!Handed || !Handed->readyHandle) {
		return;
	}
	const auto handle = reinterpret_cast<HANDLE>(
		quintptr(base::take(Handed->readyHandle)));
	const auto byte = char(1);
	auto written = DWORD();
	WriteFile(handle, &byte, 1, &written, nullptr);
	CloseHandle(handle);
#endif // Q_OS_WIN
}

void SwitchTo(Storage::PasscodeDerivation derived, Fn<void()> failed) {
	Expects(derived.openedOther());

	const auto fail = [=] {
		Failed = true;
		Switching = false;
		failed();
	};
	const auto folder = derived.otherFolder();
	if (!folder.startsWith(RootDir())) {
		fail();
		return;
	}
#ifdef Q_OS_WIN
	Switching = true;
	auto data = HandOver{
		.relative = folder.mid(RootDir().size()),
		.key = derived.serializeForHandOver(),
		.position = Core::App().settings().windowPosition(),
	};
	const auto cleanse = gsl::finally([&] { Cleanse(data.key); });

	Core::Sandbox::Instance().releaseSingleInstance();
	const auto started = Start(data);
	if (!started) {
		Core::Sandbox::Instance().claimSingleInstance();
		fail();
		return;
	}
	crl::async([=] {
		const auto opened = WaitOpened(*started);
		crl::on_main([=] {
			if (opened) {
				Core::QuitAfterSwitch();
			} else {
				Core::Sandbox::Instance().claimSingleInstance();
				fail();
			}
		});
	});
#else // Q_OS_WIN
	fail();
#endif // Q_OS_WIN
}

rpl::producer<bool> SwitchingValue() {
	return Switching.value();
}

bool SwitchFailed() {
	return Failed;
}

void ClearSwitchFailed() {
	Failed = false;
}

} // namespace WhiteFeatures::Spaces
