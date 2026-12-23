#include "white/features/connection_bypass/bypass_hosts.h"

#include "white/white_settings.h"
#include "base/random.h"
#include "crl/crl.h"
#include "logs.h"
#include "mtproto/details/mtproto_bypass_hosts.h"
#include "rpl/variable.h"

#include <mutex>

namespace WhiteFeatures::BypassHosts {
namespace {

struct RuntimeSnapshot {
	QString lastGood;
	std::vector<QString> serverMirrors;
	std::vector<QString> serverMirrorHosts;
	QString customSecret;
};

struct RuntimeState {
	std::mutex mutex;
	RuntimeSnapshot data;
};

struct Mirror {
	QString name; // The domain without kwsN. for a usual mirror.
	bool single = false; // One host for all data centers, like a Worker.
};

RuntimeState &State() {
	static RuntimeState state;
	return state;
}

rpl::variable<bool> &OwnMirrorWorked() {
	static auto result = rpl::variable<bool>(false);
	return result;
}

void SyncRuntimeFromSettings() {
	const auto &settings = WhiteSettings::getInstance();
	const auto secret = settings.connectionBypassSecret();
	auto &state = State();
	auto secretChanged = false;
	{
		const auto guard = std::lock_guard(state.mutex);
		secretChanged = (state.data.customSecret != secret);
		state.data.lastGood = settings.bypassLastGoodHost();
		state.data.serverMirrors = settings.bypassServerMirrors();
		state.data.serverMirrorHosts = settings.bypassServerMirrorHosts();
		state.data.customSecret = secret;
	}
	if (secretChanged) {
		OwnMirrorWorked() = false;
	}
}

[[nodiscard]] RuntimeSnapshot CopyRuntimeSnapshot() {
	auto &state = State();
	const auto guard = std::lock_guard(state.mutex);
	return state.data;
}

// "kws4.example.com" and "kws4-1.example.com" are both "example.com".
[[nodiscard]] QString MirrorDomain(const QString &host) {
	const auto result = host.trimmed().toLower();
	if (!result.startsWith(u"kws"_q)) {
		return result;
	}
	const auto dot = result.indexOf(u'.');
	return (dot > 0) ? result.mid(dot + 1) : result;
}

void AppendMirror(
		std::vector<Mirror> &list,
		const QString &entry,
		bool fullHost) {
	const auto name = MirrorDomain(entry);
	if (name.isEmpty() || name == u"web.telegram.org"_q) {
		return;
	}
	for (const auto &existing : list) {
		if (existing.name == name) {
			return;
		}
	}
	const auto single = name.endsWith(u".workers.dev"_q)
		|| (fullHost && name == entry.trimmed().toLower());
	list.push_back({ name, single });
}

[[nodiscard]] QString DcAddress(int dc) {
	switch (dc) {
	case 1: return u"149.154.175.50"_q;
	case 2: return u"149.154.167.51"_q;
	case 3: return u"149.154.175.100"_q;
	case 4: return u"149.154.167.91"_q;
	case 5: return u"149.154.171.5"_q;
	case 203: return u"91.105.192.100"_q;
	}
	Unexpected("Data center in DcAddress.");
}

[[nodiscard]] MTP::details::BypassHost ToHost(
		const Mirror &mirror,
		int dc,
		bool own) {
	// A Worker has only one name, so it is told where to connect to.
	return mirror.single
		? MTP::details::BypassHost{
			.host = mirror.name,
			.path = u"/apiws?dst=%1&dc=%2"_q.arg(DcAddress(dc)).arg(dc),
			.own = own,
		}
		: MTP::details::BypassHost{
			.host = u"kws%1.%2"_q.arg(dc).arg(mirror.name),
			.own = own,
		};
}

[[nodiscard]] std::vector<QString> ParseCustomDomains(
		const QString &raw) {
	auto result = std::vector<QString>();
	for (const auto &part : raw.split(u',')) {
		auto trimmed = part.trimmed();
		if (trimmed.isEmpty()) {
			continue;
		}
		// A user may paste a full URL, only the host part of it is of use.
		const auto scheme = trimmed.indexOf(u"://"_q);
		if (scheme >= 0) {
			trimmed = trimmed.mid(scheme + 3);
		}
		const auto slash = trimmed.indexOf(u'/');
		if (slash >= 0) {
			trimmed = trimmed.left(slash);
		}
		const auto query = trimmed.indexOf(u'?');
		if (query >= 0) {
			trimmed = trimmed.left(query);
		}
		const auto hash = trimmed.indexOf(u'#');
		if (hash >= 0) {
			trimmed = trimmed.left(hash);
		}
		const auto at = trimmed.lastIndexOf(u'@');
		if (at >= 0) {
			trimmed = trimmed.mid(at + 1);
		}
		const auto colon = trimmed.lastIndexOf(u':');
		if (colon >= 0) {
			trimmed = trimmed.left(colon);
		}
		trimmed = trimmed.trimmed();
		if (trimmed.isEmpty()) {
			continue;
		}
		auto valid = true;
		for (const auto ch : trimmed) {
			const auto isAllowed = (ch >= u'a' && ch <= u'z')
				|| (ch >= u'A' && ch <= u'Z')
				|| (ch >= u'0' && ch <= u'9')
				|| ch == u'.'
				|| ch == u'-'
				|| ch == u'_';
			if (!isAllowed) {
				valid = false;
				break;
			}
		}
		if (!valid || !trimmed.contains(u'.')) {
			LOG(("Bypass WS: ignoring malformed own mirror"));
			continue;
		}
		result.push_back(trimmed);
	}
	return result;
}

[[nodiscard]] std::vector<MTP::details::BypassHost> Resolve(
		const MTP::details::BypassHostRequest &request) {
	if (request.isTestDc) {
		return {};
	}
	const auto snapshot = CopyRuntimeSnapshot();

	auto own = std::vector<Mirror>();
	for (const auto &custom : ParseCustomDomains(snapshot.customSecret)) {
		AppendMirror(own, custom, false);
	}
	auto shared = std::vector<Mirror>();
	for (const auto &mirror : snapshot.serverMirrors) {
		AppendMirror(shared, mirror, false);
	}
	for (const auto &host : snapshot.serverMirrorHosts) {
		AppendMirror(shared, host, true);
	}
	for (const auto &mirror : MTP::details::DefaultBypassMirrors()) {
		AppendMirror(shared, mirror, false);
	}
	for (auto i = int(shared.size()) - 1; i > 0; --i) {
		std::swap(shared[i], shared[base::RandomIndex(i + 1)]);
	}
	// A mirror that worked before is by far the best first guess.
	const auto lastGood = MirrorDomain(snapshot.lastGood);
	const auto i = ranges::find(shared, lastGood, &Mirror::name);
	if (i != end(shared)) {
		std::rotate(begin(shared), i, i + 1);
	}
	// Our own relays, if there are any, are better than third-party mirrors.
	std::stable_partition(begin(shared), end(shared), [](const Mirror &value) {
		return value.single;
	});

	auto result = std::vector<MTP::details::BypassHost>();
	for (const auto &mirror : own) {
		result.push_back(ToHost(mirror, request.dc, true));
	}
	for (const auto &mirror : shared) {
		result.push_back(ToHost(mirror, request.dc, false));
	}
	return result;
}

void OnHostWorked(const QString &host, bool own) {
	const auto name = MirrorDomain(host);
	if (own) {
		// It could be removed or changed while it was connecting.
		const auto secret = CopyRuntimeSnapshot().customSecret;
		for (const auto &custom : ParseCustomDomains(secret)) {
			if (MirrorDomain(custom) == name) {
				OwnMirrorWorked() = true;
			}
		}
		return;
	}
	{
		auto &state = State();
		const auto guard = std::lock_guard(state.mutex);
		state.data.lastGood = name;
	}
	WhiteSettings::getInstance().setBypassLastGoodHost(name);
}

} // namespace

QString directAddress(int dc) {
	return DcAddress((dc >= 1 && dc <= 5) ? dc : 2);
}

void init() {
	SyncRuntimeFromSettings();
	MTP::details::SetBypassHostsResolver([](
			const MTP::details::BypassHostRequest &request) {
		return Resolve(request);
	});
	MTP::details::SetBypassHostWorkedHandler([](
			const QString &host,
			bool own) {
		crl::on_main([=] {
			OnHostWorked(host, own);
		});
	});
}

void syncFromSettings() {
	SyncRuntimeFromSettings();
}

void setServerMirrors(const std::vector<QString> &mirrors) {
	crl::on_main([mirrors] {
		WhiteSettings::getInstance().setBypassServerMirrors(mirrors);
		SyncRuntimeFromSettings();
	});
}

void setServerMirrorHosts(const std::vector<QString> &hosts) {
	crl::on_main([hosts] {
		WhiteSettings::getInstance().setBypassServerMirrorHosts(hosts);
		SyncRuntimeFromSettings();
	});
}

rpl::producer<bool> ownMirrorWorkedValue() {
	return OwnMirrorWorked().value();
}

} // namespace AyuFeatures::BypassHosts
