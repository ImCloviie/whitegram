// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include <QtCore/QDateTime>

namespace Core {
struct WindowPosition;
} // namespace Core

namespace Storage {
class PasscodeDerivation;
} // namespace Storage

// Every passcode of the lock screen opens a profile of its own: a separate
// working folder inside tdata/spaces of the profile it was created in, with
// its own accounts, settings, cache and local key. Only one profile is open
// at a time, another one is always opened by another process.
namespace WhiteFeatures::Spaces {

struct Space {
	QString folder;
	QDateTime created;
};

[[nodiscard]] QString Tr(const QString &ru, const QString &en);

// Doesn't tell that the passcode opens something else.
[[nodiscard]] QString TakenText();

// The folder of the first profile. Everything that belongs to the installed
// application and not to a profile lives there: the single instance name,
// updates, autostart and link registration.
[[nodiscard]] QString RootDir();

// Called once, as soon as the usual working folder is known. Returns the
// folder of the space this process was started for, empty for the root.
[[nodiscard]] QString EnterFromHandOver();

[[nodiscard]] bool Supported();
[[nodiscard]] bool InSpace();

// Profile folders except the open one, the root goes first.
[[nodiscard]] QStringList OtherFolders();

// Spaces created from the open profile. It never tells about the others.
[[nodiscard]] std::vector<Space> Children();

// The passcode is the only way to the other profiles, so it has to stay.
[[nodiscard]] bool LockRequired();

[[nodiscard]] QString NewFolder();
[[nodiscard]] bool Remove(const QString &folder);
void RemoveAllFromRoot();

// Finishes removals that met busy files, when the profile is opened again.
void RemoveLeftovers();

// The other side of the hand-over, in the started process.
[[nodiscard]] bool Resuming();
[[nodiscard]] Storage::PasscodeDerivation TakeDerivation();
[[nodiscard]] std::optional<Core::WindowPosition> HandedPosition();
void NotifyOpened();

// Opens the profile the typed passcode belongs to and quits this process.
// Calls failed on the main thread if this process has to stay.
void SwitchTo(Storage::PasscodeDerivation derived, Fn<void()> failed);
[[nodiscard]] rpl::producer<bool> SwitchingValue();
[[nodiscard]] bool SwitchFailed();
void ClearSwitchFailed();

} // namespace WhiteFeatures::Spaces
