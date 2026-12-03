// This file is part of Whitegram for Desktop.
#pragma once

class History;

namespace Data {
class Folder;
class Session;
} // namespace Data

namespace Dialogs {
class Key;
} // namespace Dialogs

// Main list and archive pins above the cloud limit live only on this device.
namespace WhiteFeatures::LocalPins {

[[nodiscard]] bool Enabled();
void SetEnabled(bool enabled);

// Whether a new pin has to stay local because the cloud list is full.
[[nodiscard]] bool ShouldPinLocally(not_null<History*> history);
[[nodiscard]] bool IsLocal(not_null<History*> history);
[[nodiscard]] bool IsLocalKey(Dialogs::Key key);
void Add(not_null<History*> history);
void Remove(not_null<History*> history);

// Pins the local chats again after the cloud list replaced the pins.
void Reapply(not_null<Data::Session*> owner, Data::Folder *folder);

} // namespace WhiteFeatures::LocalPins
