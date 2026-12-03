// This file is part of Whitegram for Desktop.
#include "white/features/local_pins/local_pins.h"

#include "apiwrap.h"
#include "core/application.h"
#include "data/data_folder.h"
#include "data/data_premium_limits.h"
#include "data/data_session.h"
#include "dialogs/dialogs_key.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_pinned_list.h"
#include "history/history.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "white/white_settings.h"

namespace WhiteFeatures::LocalPins {
namespace {

[[nodiscard]] std::string AccountKey(not_null<Main::Session*> session) {
	return std::to_string(session->userId().bare);
}

[[nodiscard]] std::vector<uint64> Stored(not_null<Main::Session*> session) {
	const auto &all = WhiteSettings::getInstance().localPins();
	const auto i = all.find(AccountKey(session));
	return (i != end(all)) ? i->second : std::vector<uint64>();
}

} // namespace

bool Enabled() {
	return WhiteSettings::getInstance().unlimitedPins();
}

void SetEnabled(bool enabled) {
	auto &settings = WhiteSettings::getInstance();
	if (settings.unlimitedPins() == enabled) {
		return;
	}
	settings.setUnlimitedPins(enabled);
	// The stored list stays, the cloud list is reloaded with or without it.
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		const auto api = &account->session().api();
		api->reloadPinnedDialogs(nullptr);
		if (const auto archive = account->session().data().folderLoaded(
				Data::Folder::kId)) {
			api->reloadPinnedDialogs(archive);
		}
	}
}

bool ShouldPinLocally(not_null<History*> history) {
	if (!Enabled() || !history->folderKnown()) {
		return false;
	}
	const auto folder = history->folder();
	const auto &order = history->owner().pinnedChatsOrder(folder);
	const auto cloud = ranges::count_if(order, [](Dialogs::Key key) {
		return !IsLocalKey(key);
	});
	const auto limits = Data::PremiumLimits(&history->session());
	return (cloud >= (folder
		? limits.dialogsFolderPinnedCurrent()
		: limits.dialogsPinnedCurrent()));
}

bool IsLocal(not_null<History*> history) {
	return Enabled()
		&& ranges::contains(
			Stored(&history->session()),
			history->peer->id.value);
}

bool IsLocalKey(Dialogs::Key key) {
	const auto history = key.history();
	return history && IsLocal(not_null<History*>(history));
}

void Add(not_null<History*> history) {
	const auto session = &history->session();
	auto peers = Stored(session);
	if (!ranges::contains(peers, history->peer->id.value)) {
		peers.push_back(history->peer->id.value);
		WhiteSettings::getInstance().setLocalPins(
			AccountKey(session),
			std::move(peers));
	}
}

void Remove(not_null<History*> history) {
	const auto session = &history->session();
	auto peers = Stored(session);
	const auto was = peers.size();
	peers.erase(ranges::remove(peers, history->peer->id.value), end(peers));
	if (peers.size() != was) {
		WhiteSettings::getInstance().setLocalPins(
			AccountKey(session),
			std::move(peers));
	}
}

void Reapply(not_null<Data::Session*> owner, Data::Folder *folder) {
	if (!Enabled()) {
		return;
	}
	const auto pinned = owner->chatsList(folder)->pinned();
	auto changed = false;
	for (const auto id : Stored(&owner->session())) {
		const auto history = owner->historyLoaded(PeerId(PeerIdHelper(id)));
		if (history
			&& history->folderKnown()
			&& history->folder() == folder) {
			pinned->addPinned(history);
			changed = true;
		}
	}
	if (changed) {
		owner->notifyPinnedDialogsOrderUpdated();
	}
}

} // namespace WhiteFeatures::LocalPins
