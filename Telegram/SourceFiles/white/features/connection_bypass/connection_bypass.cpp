// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "white/features/connection_bypass/connection_bypass.h"

#include "white/white_settings.h"
#include "white/features/connection_bypass/bypass_hosts.h"
#include "base/timer.h"
#include "crl/crl.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "logs.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "mtproto/details/mtproto_abstract_socket.h"
#include "mtproto/details/mtproto_bypass_hosts.h"
#include "mtproto/facade.h"
#include "mtproto/mtproto_proxy_data.h"
#include "storage/localstorage.h"

#include "rpl/variable.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtNetwork/QTcpSocket>

#include <map>

namespace WhiteFeatures::ConnectionBypass {
namespace {

constexpr auto kAutoWait = crl::time(8 * 1000);
constexpr auto kWorkedRecently = crl::time(3 * 60 * 1000);
constexpr auto kFallbackGrace = crl::time(6 * 1000);
constexpr auto kFallbackGraceKnownBlocked = crl::time(60 * 1000);
constexpr auto kFallbackTime = crl::time(8 * 1000);
constexpr auto kFallbackFailedMemory = crl::time(10 * 60 * 1000);
constexpr auto kDirectProbeTimeout = crl::time(3 * 1000);
constexpr auto kDirectProbePort = 443;
constexpr auto kDirectProofTime = crl::time(10 * 1000);
constexpr auto kDirectBlockedTime = crl::time(24 * 60 * 60 * 1000);
constexpr auto kDirectStallsWindow = crl::time(3 * 60 * 1000);
constexpr auto kDirectStallsLimit = 3;
constexpr auto kRestartDebounce = crl::time(500);
constexpr auto kMinRestartInterval = crl::time(2000);
constexpr auto kSwitchWindow = crl::time(10 * 1000);
constexpr auto kSwitchLimit = 3;
constexpr auto kSwitchCooldown = crl::time(8 * 1000);
constexpr auto kStartupRestartDelay = crl::time(5000);

// Kept among the bad hosts, so that the next launch knows it as well.
const auto kDirectKey = u"direct"_q;

[[nodiscard]] bool proxyEnabled() {
	return Core::IsAppLaunched()
		&& Core::App().settings().proxy().isEnabled();
}

[[nodiscard]] bool directBlocked() {
	const auto until = WhiteSettings::getInstance().bypassBadHostUntil(
		kDirectKey);
	return !proxyEnabled() && until > QDateTime::currentMSecsSinceEpoch();
}

enum class RestartKind {
	Startup,
	User,
	Internal,
};

[[nodiscard]] bool domainReady() {
	return Core::IsAppLaunched() && Core::App().domain().started();
}

[[nodiscard]] bool anyAccountConnected() {
	if (!domainReady()) {
		return false;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (!account || account->mtp().isTestMode()) {
			continue;
		}
		if (account->mtp().dcstate() == MTP::ConnectedState) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] bool hasWatchableAccount() {
	if (!domainReady()) {
		return false;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (account && !account->mtp().isTestMode()) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] bool isLegacyLocalProxy(const MTP::ProxyData &proxy) {
	return proxy.type == MTP::ProxyData::Type::Mtproto
		&& (proxy.host == u"127.0.0.1"_q || proxy.host == u"localhost"_q)
		&& (proxy.port == 1455 || proxy.port == 1443);
}

[[nodiscard]] bool clearLegacyLocalProxy() {
	if (!Core::IsAppLaunched() || !Core::App().domain().started()) {
		return false;
	}
	auto &settings = Core::App().settings().proxy();
	auto changed = false;
	if (isLegacyLocalProxy(settings.selected())) {
		Core::App().setCurrentProxy(
			MTP::ProxyData(),
			MTP::ProxyData::Settings::Disabled);
		changed = true;
	}
	auto list = settings.list();
	auto filtered = std::vector<MTP::ProxyData>();
	filtered.reserve(list.size());
	for (const auto &entry : list) {
		if (!isLegacyLocalProxy(entry)) {
			filtered.push_back(entry);
		}
	}
	if (filtered.size() != list.size()) {
		settings.setList(std::move(filtered));
		changed = true;
	}
	if (changed) {
		Local::writeSettings();
	}
	return changed;
}

class Manager final : public QObject {
public:
	Manager()
	: _autoTimer([=] { onAutoTick(); })
	, _restartTimer([=] { onRestartTimer(); })
	, _startupTimer([=] { tryApplyWhenReady(); })
	, _cooldownTimer([=] { finishSwitchCooldown(); })
	, _startupRestartTimer([=] { onStartupRestart(); })
	, _fallbackTimer([=] { onFallbackTimer(); }) {
	}

	[[nodiscard]] bool modeSwitchLocked() const {
		return _modeSwitchLocked.current();
	}

	[[nodiscard]] rpl::producer<bool> modeSwitchLockedValue() const {
		return _modeSwitchLocked.value();
	}

	[[nodiscard]] rpl::producer<State> stateValue() const {
		return _state.value();
	}

	void registerUserSwitch() {
		const auto now = crl::now();
		if (!_switchWindowStart
			|| (now - _switchWindowStart) > kSwitchWindow) {
			_switchWindowStart = now;
			_switchCount = 1;
			return;
		}
		if (++_switchCount < kSwitchLimit) {
			return;
		}
		_switchWindowStart = 0;
		_switchCount = 0;
		_cooldownUntil = now + kSwitchCooldown;
		if (!_modeSwitchLocked.current()) {
			_modeSwitchLocked = true;
		}
		_cooldownTimer.callOnce(kSwitchCooldown);
	}

	void start() {
		if (_started) {
			return;
		}
		_started = true;

		BypassHosts::init();
		MTP::details::SetBypassHostsExhaustedHandler([=] {
			crl::on_main([=] {
				handleBypassExhausted();
				updateState();
			});
		});
		MTP::details::SetDirectStalledHandler([=](
				const void *instance,
				int shiftedDcId) {
			crl::on_main([=] {
				handleDirectStalled(instance, shiftedDcId);
			});
		});

		QObject::connect(
			qApp,
			&QCoreApplication::aboutToQuit,
			this,
			[=] { shutdown(); });

		if (Core::IsAppLaunched()) {
			Core::App().settings().proxy().connectionTypeValue(
			) | rpl::on_next([=] {
				if (WhiteSettings::getInstance().connectionBypassMode()
					!= ConnectionBypassMode::Off) {
					if (clearLegacyLocalProxy()) {
						scheduleRestart(RestartKind::Internal);
					}
				}
				// A proxy that was just turned on has to get its chance first.
				const auto proxy = proxyEnabled();
				const auto turnedOn = proxy && !_proxyEnabled;
				_proxyEnabled = proxy;
				if (turnedOn && _autoTriggered) {
					_autoTriggered = false;
					syncBypassState();
					scheduleRestart(RestartKind::Internal);
				}
				watchAuto();
				updateState();
			}, _lifetime);

			Core::App().domain().accountsChanges(
			) | rpl::on_next([=] {
				syncBypassState();
			}, _lifetime);
		}

		syncBypassState();
		tryApplyWhenReady();
	}

	void tryApplyWhenReady() {
		if (!_started || Core::Quitting() || !Core::IsAppLaunched()) {
			return;
		}
		if (!Core::App().domain().started()) {
			_startupTimer.callOnce(200);
			return;
		}
		syncBypassState();
		scheduleStartupRestartIfNeeded();
	}

	void reevaluate(bool forceRestart, bool userInitiated) {
		if (!_started || Core::Quitting() || !Core::IsAppLaunched()) {
			return;
		}
		if (userInitiated) {
			registerUserSwitch();
			const auto mode = WhiteSettings::getInstance().connectionBypassMode();
			if (mode == ConnectionBypassMode::Off) {
				WhiteSettings::getInstance().clearBypassBadHost(kDirectKey);
			} else if (mode == ConnectionBypassMode::Auto) {
				_wsFallbackActive = false;
				_autoTimer.cancel();
				if (anyAccountConnected()) {
					_notConnectedSince = 0;
					_autoTriggered = false;
				} else {
					_autoTriggered = true;
					_notConnectedSince = crl::now();
				}
			}
		}
		_exhausted = false;
		syncBypassState();
		if (!forceRestart) {
			return;
		}
		const auto immediate = userInitiated;
		scheduleRestart(
			userInitiated ? RestartKind::User : RestartKind::Internal,
			immediate);
	}

	void shutdown() {
		_autoTimer.cancel();
		_restartTimer.cancel();
		_startupTimer.cancel();
		_cooldownTimer.cancel();
		_startupRestartTimer.cancel();
		_fallbackTimer.cancel();
		_directProbe = nullptr;
		MTP::details::SetPreferWebSocket(false);
	}

private:
	void onStartupRestart() {
		if (!_started || Core::Quitting() || !Core::IsAppLaunched()) {
			return;
		}
		_startupRestartDone = true;

		// Only a direct connection made too early has to be replaced.
		if (MTP::details::PreferWebSocket()
			&& anyAccountConnected()
			&& !MTP::details::LastBypassConnectedAt()) {
			requestRestartNow();
		}
	}

	void scheduleStartupRestartIfNeeded() {
		if (_startupRestartDone || _startupRestartTimer.isActive()) {
			return;
		}
		const auto mode = WhiteSettings::getInstance().connectionBypassMode();
		if (mode == ConnectionBypassMode::Off) {
			return;
		}
		if (mode == ConnectionBypassMode::Auto && anyAccountConnected()) {
			return;
		}
		_startupRestartTimer.callOnce(kStartupRestartDelay);
	}

	void updateState() {
		if (!_started || Core::Quitting()) {
			return;
		}
		const auto connected = anyAccountConnected();
		const auto bypass = MTP::details::PreferWebSocket();
		if (connected) {
			_exhausted = false;
		}
		_state = connected
			? (bypass ? State::Active : State::Direct)
			: _exhausted
			? State::Failed
			: State::Searching;

		const auto workedAt = MTP::details::LastBypassConnectedAt();
		if (connected
			&& bypass
			&& _directTimedOutAt
			&& workedAt > _directTimedOutAt) {
			const auto since = std::exchange(_directTimedOutAt, 0);
			// After a longer time it could be just a lost network.
			if (workedAt - since < kDirectProofTime) {
				WhiteSettings::getInstance().markBypassBadHost(
					kDirectKey,
					QDateTime::currentMSecsSinceEpoch() + kDirectBlockedTime);
				LOG(("Bypass: direct connection is blocked, will skip it"));
			}
		}
	}

	void handleDirectStalled(const void *instance, int shiftedDcId) {
		if (!_started
			|| _autoTriggered
			|| MTP::details::PreferWebSocket()
			|| (WhiteSettings::getInstance().connectionBypassMode()
				!= ConnectionBypassMode::Auto)) {
			return;
		}
		// A lost network gives one stall for a session, blocking gives many.
		const auto now = crl::now();
		auto &stalls = _directStalls[{ instance, shiftedDcId }];
		if (!stalls.count || now - stalls.since > kDirectStallsWindow) {
			stalls = { .since = now };
		}
		if (++stalls.count < kDirectStallsLimit) {
			return;
		}
		LOG(("Bypass: direct connection to dc %1 keeps freezing"
			).arg(MTP::BareDcId(shiftedDcId)));
		_directStalls.clear();
		_directTimedOutAt = now;
		triggerBypass();
	}

	void triggerBypass() {
		_autoTimer.cancel();
		_wsFallbackActive = false;
		_autoTriggered = true;
		[[maybe_unused]] const auto cleared = clearLegacyLocalProxy();
		setPreferWebSocket(true);
		scheduleRestart(RestartKind::Internal);
	}

	[[nodiscard]] bool inSwitchCooldown() const {
		return crl::now() < _cooldownUntil;
	}

	void finishSwitchCooldown() {
		_cooldownUntil = 0;
		if (_modeSwitchLocked.current()) {
			_modeSwitchLocked = false;
		}
		onRestartTimer();
	}

	void onRestartTimer() {
		if (!Core::IsAppLaunched() || !Core::App().domain().started()) {
			_startupTimer.callOnce(200);
			return;
		}
		const auto now = crl::now();
		if (inSwitchCooldown()) {
			_restartTimer.callOnce(_cooldownUntil - now);
			return;
		}
		const auto minWait = (_lastRestartAt + kMinRestartInterval) - now;
		if (minWait > 0) {
			_restartTimer.callOnce(minWait);
			return;
		}
		requestRestartNow();
	}

	void requestRestartNow() {
		_wantImmediateRestart = false;
		_lastRestartAt = crl::now();
		restartConnectionsNow();
	}

	void syncBypassState() {
		BypassHosts::syncFromSettings();
		const auto mode = WhiteSettings::getInstance().connectionBypassMode();
		[[maybe_unused]] const auto cleared = clearLegacyLocalProxy();
		if (mode == ConnectionBypassMode::Off) {
			_directTimedOutAt = 0;
			_autoTriggered = false;
			_wsFallbackActive = false;
			_autoTimer.cancel();
			_notConnectedSince = 0;
			setPreferWebSocket(false);
			return;
		}
		if (mode == ConnectionBypassMode::Always) {
			_directTimedOutAt = 0;
			_autoTriggered = false;
			_wsFallbackActive = false;
			_autoTimer.cancel();
			_notConnectedSince = 0;
			setPreferWebSocket(true);
			return;
		}
		if (!_wsFallbackActive && directBlocked()) {
			_autoTriggered = true;
		}
		if (_autoTriggered && !_wsFallbackActive) {
			setPreferWebSocket(true);
			return;
		}
		if (_wsFallbackActive) {
			setPreferWebSocket(false);
			watchAuto();
			return;
		}
		_notConnectedSince = 0;
		setPreferWebSocket(false);
		watchAuto();
	}

	void setPreferWebSocket(bool enabled) {
		if (MTP::details::PreferWebSocket() == enabled) {
			return;
		}
		MTP::details::SetPreferWebSocket(enabled);
		LOG(("Bypass: WebSocket %1").arg(
			enabled ? "enabled" : "disabled"));
		updateState();
	}

	void scheduleRestart(RestartKind kind, bool immediate = false) {
		if (!Core::IsAppLaunched() || !Core::App().domain().started()) {
			_startupTimer.callOnce(200);
			return;
		}
		if (kind == RestartKind::Startup) {
			scheduleStartupRestartIfNeeded();
			return;
		}
		if (immediate) {
			_wantImmediateRestart = true;
		}
		const auto now = crl::now();
		auto delay = crl::time(0);
		if (inSwitchCooldown()) {
			delay = std::max(delay, _cooldownUntil - now);
		}
		const auto minWait = (_lastRestartAt + kMinRestartInterval) - now;
		if (minWait > 0) {
			delay = std::max(delay, minWait);
		}
		if (!_wantImmediateRestart || kind == RestartKind::Internal) {
			delay = std::max(delay, kRestartDebounce);
		} else if (delay == 0) {
			_restartTimer.cancel();
			onRestartTimer();
			return;
		}
		_restartTimer.callOnce(delay);
	}

	void restartConnectionsNow() {
		if (!Core::IsAppLaunched() || !Core::App().domain().started()) {
			return;
		}
		for (const auto &[index, account] : Core::App().domain().accounts()) {
			// An account without a session is the login screen.
			if (account) {
				account->mtp().restart();
			}
		}
	}

	void handleBypassExhausted() {
		_exhausted = true;
		if (_fallbackTimer.isActive() || !canFallbackToDirect()) {
			return;
		}
		// Another connection can be about to find a working route.
		const auto failedRecently = _fallbackAt
			&& (crl::now() - _fallbackAt < kFallbackFailedMemory);
		_fallbackTimer.callOnce((failedRecently || directBlocked())
			? kFallbackGraceKnownBlocked
			: kFallbackGrace);
	}

	void onFallbackTimer() {
		if (_directProbe) {
			finishDirectProbe(false);
		} else if (Core::Quitting() || !canFallbackToDirect()) {
			return;
		} else if (proxyEnabled()) {
			fallbackToDirect();
		} else {
			startDirectProbe();
		}
	}

	// Leaving the bypass for a silent address would only lose time.
	void startDirectProbe() {
		const auto &domain = Core::App().domain();
		_directProbe = std::make_unique<QTcpSocket>();
		const auto raw = _directProbe.get();
		connect(raw, &QTcpSocket::connected, this, [=] {
			finishDirectProbe(true);
		});
		connect(raw, &QTcpSocket::errorOccurred, this, [=] {
			finishDirectProbe(false);
		});
		_fallbackTimer.callOnce(kDirectProbeTimeout);
		raw->connectToHost(
			BypassHosts::directAddress(domain.active().mtp().mainDcId()),
			kDirectProbePort);
	}

	void finishDirectProbe(bool reachable) {
		if (!_directProbe) {
			return;
		}
		_fallbackTimer.cancel();
		_directProbe->disconnect(this);
		_directProbe.release()->deleteLater();
		if (reachable) {
			fallbackToDirect();
		}
	}

	[[nodiscard]] bool canFallbackToDirect() const {
		const auto mode = WhiteSettings::getInstance().connectionBypassMode();
		const auto lastOk = MTP::details::LastBypassConnectedAt();
		return (mode == ConnectionBypassMode::Auto)
			&& domainReady()
			&& MTP::details::PreferWebSocket()
			&& !_wsFallbackActive
			&& !anyAccountConnected()
			&& (!lastOk || crl::now() - lastOk >= kWorkedRecently);
	}

	void fallbackToDirect() {
		if (Core::Quitting() || !canFallbackToDirect()) {
			return;
		}
		LOG(("Bypass: all WS hosts failed, falling back to TCP"));
		_wsFallbackActive = true;
		_fallbackAt = crl::now();
		_wsRetryAfter = _fallbackAt + kFallbackTime;
		setPreferWebSocket(false);
		requestRestartNow();
		watchAuto();
	}

	void watchFallback() {
		const auto workedAfter = (MTP::details::LastBypassConnectedAt()
			>= _fallbackAt);
		if (anyAccountConnected() && !workedAfter) {
			LOG(("Bypass: direct connection works again"));
			_wsFallbackActive = false;
			_autoTriggered = false;
			_notConnectedSince = 0;
			_directTimedOutAt = 0;
			_autoTimer.cancel();
			WhiteSettings::getInstance().clearBypassBadHost(kDirectKey);
			return;
		} else if (workedAfter || crl::now() >= _wsRetryAfter) {
			LOG(("Bypass: retrying WebSocket after TCP fallback"));
			_wsFallbackActive = false;
			_autoTriggered = true;
			setPreferWebSocket(true);
			if (!workedAfter) {
				scheduleRestart(RestartKind::Internal);
			}
		}
		if (!_autoTimer.isActive()) {
			_autoTimer.callEach(1000);
		}
	}

	void watchAuto() {
		if (!_started || Core::Quitting()) {
			return;
		}
		const auto mode = WhiteSettings::getInstance().connectionBypassMode();
		if (mode != ConnectionBypassMode::Auto) {
			return;
		}
		if (_wsFallbackActive) {
			watchFallback();
			return;
		}
		if (_autoTriggered || MTP::details::PreferWebSocket()) {
			return;
		}
		if (!hasWatchableAccount()) {
			_notConnectedSince = 0;
			if (!_autoTimer.isActive()) {
				_autoTimer.callEach(1000);
			}
			return;
		}
		if (anyAccountConnected()) {
			_notConnectedSince = 0;
			_autoTimer.cancel();
			return;
		}
		if (!_notConnectedSince) {
			_notConnectedSince = crl::now();
		}
		if (!_autoTimer.isActive()) {
			_autoTimer.callEach(1000);
		}
	}

	void onAutoTick() {
		const auto mode = WhiteSettings::getInstance().connectionBypassMode();
		if (mode != ConnectionBypassMode::Auto) {
			_autoTimer.cancel();
			return;
		}
		if (_wsFallbackActive) {
			watchAuto();
			return;
		}
		if (_autoTriggered || MTP::details::PreferWebSocket()) {
			_autoTimer.cancel();
			return;
		}
		if (!hasWatchableAccount()) {
			return;
		}
		if (anyAccountConnected()) {
			_notConnectedSince = 0;
			_autoTimer.cancel();
			return;
		}
		if (!_notConnectedSince) {
			_notConnectedSince = crl::now();
			return;
		}
		if (crl::now() - _notConnectedSince < kAutoWait) {
			return;
		}
		_directTimedOutAt = proxyEnabled() ? 0 : crl::now();
		triggerBypass();
	}

	struct DirectStalls {
		crl::time since = 0;
		int count = 0;
	};

	bool _started = false;
	bool _autoTriggered = false;
	bool _wsFallbackActive = false;
	bool _wantImmediateRestart = false;
	bool _startupRestartDone = false;
	bool _exhausted = false;
	bool _proxyEnabled = false;
	int _switchCount = 0;
	crl::time _notConnectedSince = 0;
	crl::time _wsRetryAfter = 0;
	crl::time _fallbackAt = 0;
	crl::time _directTimedOutAt = 0;
	crl::time _lastRestartAt = 0;
	crl::time _cooldownUntil = 0;
	crl::time _switchWindowStart = 0;
	base::Timer _autoTimer;
	base::Timer _restartTimer;
	base::Timer _startupTimer;
	base::Timer _cooldownTimer;
	base::Timer _startupRestartTimer;
	base::Timer _fallbackTimer;
	std::unique_ptr<QTcpSocket> _directProbe;
	std::map<std::pair<const void*, int>, DirectStalls> _directStalls;
	rpl::variable<bool> _modeSwitchLocked = false;
	rpl::variable<State> _state = State::Searching;
	rpl::lifetime _lifetime;
};

Manager &Instance() {
	static Manager instance;
	return instance;
}

} // namespace

void init() {
	Instance().start();
}

void reevaluate(bool forceRestart, bool userInitiated) {
	Instance().reevaluate(forceRestart, userInitiated);
}

void shutdown() {
	Instance().shutdown();
}

bool modeSwitchLocked() {
	return Instance().modeSwitchLocked();
}

rpl::producer<bool> modeSwitchLockedValue() {
	return Instance().modeSwitchLockedValue();
}

rpl::producer<State> stateValue() {
	return Instance().stateValue();
}

} // namespace AyuFeatures::ConnectionBypass
