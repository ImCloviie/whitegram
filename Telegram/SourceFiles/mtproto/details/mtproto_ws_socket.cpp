/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mtproto/details/mtproto_ws_socket.h"

#include "base/invoke_queued.h"
#include "logs.h"
#include "mtproto/connection_abstract.h"
#include "mtproto/details/mtproto_bypass_hosts.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QPointer>
#include <QtCore/QRandomGenerator>
#include <QtNetwork/QSslConfiguration>
#include <QtNetwork/QSslSocket>

#ifdef Q_OS_WIN
#include <winsock2.h>
#include <mstcpip.h>
#endif // Q_OS_WIN

#include <atomic>
#include <cstring>
#include <map>
#include <mutex>

namespace MTP::details {
namespace {

constexpr auto kFilesSendBufferSize = 2 * 1024 * 1024;
constexpr auto kFilesReceiveBufferSize = 2 * 1024 * 1024;
constexpr auto kOpcodeContinuation = quint8(0x0);
constexpr auto kOpcodeText = quint8(0x1);
constexpr auto kOpcodeBinary = quint8(0x2);
constexpr auto kOpcodeClose = quint8(0x8);
constexpr auto kOpcodePing = quint8(0x9);
constexpr auto kOpcodePong = quint8(0xA);
constexpr auto kMaxFramePayload = quint64(4 * 1024 * 1024);
constexpr auto kMaxUpgradeResponse = 16 * 1024;
constexpr auto kWsPort = 443;
constexpr auto kWsPlainPort = 80;
constexpr auto kFrontIp = "149.154.167.220";
constexpr auto kFrontSni = "sprinthost.ru";
constexpr auto kAcceptGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
constexpr auto kUserAgent =
	"Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
	"AppleWebKit/537.36 (KHTML, like Gecko) "
	"Chrome/131.0.0.0 Safari/537.36";

// A blocked address is usually silent, so the next one doesn't wait for it.
constexpr auto kNextRouteDelay = crl::time(700);
constexpr auto kRetryAllDelay = crl::time(4000);
constexpr auto kRetryFailedDelay = crl::time(1500);
constexpr auto kNoRouteLogPeriod = crl::time(60 * 1000);
constexpr auto kMaxParallelAttempts = 6;
constexpr auto kMaxGoodRoutes = 10;
constexpr auto kMaxBadRoutes = 6;
constexpr auto kConnectTick = crl::time(100);
constexpr auto kTcpTimeout = crl::time(5000);
constexpr auto kFrontTcpTryTimeout = crl::time(1500);
constexpr auto kHandshakeTimeout = crl::time(8000);
constexpr auto kFirstReplyTimeout = crl::time(6000);
constexpr auto kConnectBudget = crl::time(20 * 1000);

constexpr auto kLostRaceMemory = crl::time(10 * 60 * 1000);
constexpr auto kBadRouteTime = crl::time(2 * 60 * 1000);
constexpr auto kMaxBadRouteShift = 3;
constexpr auto kGoodRoutesBeforeBad = 3;
constexpr auto kShortConnectionTime = crl::time(30 * 1000);
constexpr auto kSendCheckPeriod = crl::time(6 * 1000);
constexpr auto kSilenceToBlame = crl::time(3000);
constexpr auto kConfirmRouteBytes = int64(64 * 1024);

// Such gaps between connect ticks or received pings mean a sleep.
constexpr auto kSleptTickGap = crl::time(5000);
constexpr auto kSleptSilence = crl::time(2 * 60 * 1000);

// Remember which way worked last, like tg-ws-proxy does.
std::atomic<bool> FrontingFirst = true;
std::atomic<bool> MirrorPlainFirst = true;
std::atomic<crl::time> NoRouteLoggedAt = 0;

struct BadRoute {
	crl::time until = 0;
	crl::time lostAt = 0;
	crl::time frozeAt = 0;
	int times = 0;
};

std::mutex BadRoutesMutex;
std::map<QString, BadRoute> BadRoutes;

void BlameRoute(BadRoute &entry, crl::time now) {
	if (entry.until <= now) {
		entry.until = now + (kBadRouteTime << entry.times);
		entry.times = std::min(entry.times + 1, kMaxBadRouteShift);
	}
}

void MarkBadRoute(const QString &name) {
	const auto guard = std::lock_guard(BadRoutesMutex);
	BlameRoute(BadRoutes[name], crl::now());
}

// A lost network looks like a blocked route, so the first loss is a warning.
void MarkLostRoute(const QString &name, crl::time raceStartedAt) {
	const auto guard = std::lock_guard(BadRoutesMutex);
	auto &entry = BadRoutes[name];
	const auto now = crl::now();
	const auto lostAt = entry.lostAt;
	if (entry.times
		|| (lostAt
			&& raceStartedAt > lostAt
			&& now - lostAt < kLostRaceMemory)) {
		BlameRoute(entry, now);
	} else if (!lostAt || now - lostAt >= kLostRaceMemory) {
		entry.lostAt = now;
	}
}

// A route can pass a lot of data and freeze only after that every time.
void MarkFrozenRoute(const QString &name, crl::time connectedAt) {
	const auto guard = std::lock_guard(BadRoutesMutex);
	auto &entry = BadRoutes[name];
	const auto now = crl::now();
	const auto frozeAt = std::exchange(entry.frozeAt, now);
	if (frozeAt
		&& connectedAt > frozeAt
		&& now - frozeAt < kLostRaceMemory) {
		BlameRoute(entry, now);
	}
}

void ForgiveLostRoute(const QString &name) {
	const auto guard = std::lock_guard(BadRoutesMutex);
	const auto i = BadRoutes.find(name);
	if (i != end(BadRoutes)) {
		i->second.lostAt = 0;
	}
}

void MarkGoodRoute(const QString &name) {
	const auto guard = std::lock_guard(BadRoutesMutex);
	const auto i = BadRoutes.find(name);
	if (i != end(BadRoutes)) {
		i->second = { .frozeAt = i->second.frozeAt };
	}
}

[[nodiscard]] bool IsBadRoute(const QString &name) {
	const auto guard = std::lock_guard(BadRoutesMutex);
	const auto i = BadRoutes.find(name);
	return (i != end(BadRoutes)) && (i->second.until > crl::now());
}

// The next route is launched right after a doubtful one.
[[nodiscard]] bool IsDoubtfulRoute(const QString &name) {
	const auto guard = std::lock_guard(BadRoutesMutex);
	const auto i = BadRoutes.find(name);
	return (i != end(BadRoutes))
		&& (i->second.times
			|| (i->second.lostAt
				&& crl::now() - i->second.lostAt < kLostRaceMemory));
}

} // namespace

struct WsSocket::Attempt {
	int id = 0;
	Route route;
	QSslSocket socket;
	QByteArray incoming;
	QByteArray secKey;
	crl::time startedAt = 0;
	crl::time triedAt = 0;
	crl::time tcpConnectedAt = 0;
	bool upgradeSent = false;
};

WsSocket::WsSocket(
	not_null<QThread*> thread,
	const QNetworkProxy &proxy,
	bool protocolForFiles,
	int16 protocolDcId)
: AbstractSocket(thread)
, _protocolDcId(protocolDcId)
, _proxy(proxy)
, _protocolForFiles(protocolForFiles)
, _connectTimer([=] { connectTick(); })
, _replyTimer([=] { onNoReply(); })
, _sendTimer([=] { checkSending(); }) {
}

WsSocket::~WsSocket() = default;

int WsSocket::extractDc() const {
	auto dc = (_protocolDcId < 0) ? (-_protocolDcId) : int(_protocolDcId);
	if (dc > kTestModeDcIdShift) {
		dc -= kTestModeDcIdShift;
	}
	return ((dc >= 1 && dc <= 5) || dc == 203) ? dc : 2;
}

bool WsSocket::isTestDc() const {
	const auto dc = (_protocolDcId < 0) ? (-_protocolDcId) : int(_protocolDcId);
	return dc > kTestModeDcIdShift;
}

bool WsSocket::isMediaDc() const {
	return _protocolDcId < 0;
}

QString WsSocket::dcName() const {
	return QString::number(extractDc())
		+ (isMediaDc() ? u"m"_q : QString())
		+ (isTestDc() ? u"t"_q : QString());
}

std::vector<WsSocket::Route> WsSocket::buildRoutes() const {
	const auto dc = extractDc();
	const auto defaultPath = isTestDc() ? u"/apiws_test"_q : u"/apiws"_q;
	const auto primary = u"kws%1.web.telegram.org"_q.arg(dc);
	const auto media = u"kws%1-1.web.telegram.org"_q.arg(dc);

	// DPI lets a hello for a Russian domain through to DC 2 and 4.
	auto front = std::vector<Route>();
	if (!isTestDc() && (dc == 2 || dc == 4)) {
		const auto frontedFirst = FrontingFirst.load();
		const auto names = isMediaDc()
			? std::vector<QString>{ media, primary }
			: std::vector<QString>{ primary };
		for (const auto &name : names) {
			for (const auto fronted : { frontedFirst, !frontedFirst }) {
				const auto sni = fronted
					? QString::fromLatin1(kFrontSni)
					: name;
				front.push_back({
					.name = u"%1 via front, sni %2"_q.arg(name, sni),
					.group = QString::fromLatin1(kFrontIp),
					.host = name,
					.address = QString::fromLatin1(kFrontIp),
					.sni = sni,
					.path = defaultPath,
					.front = true,
					.fronted = fronted,
				});
			}
		}
	}

	auto mirrors = std::vector<Route>();
	const auto hosts = ResolveBypassHosts({
		.dc = dc,
		.isTestDc = isTestDc(),
	});
	const auto plainFirst = MirrorPlainFirst.load();
	const auto addMirror = [&](const BypassHost &host, bool plain) {
		mirrors.push_back({
			.name = host.host + (plain ? u":80"_q : u":443"_q),
			.group = (plain ? u"mirrors:80"_q : u"mirrors:443"_q),
			.host = host.host,
			.address = host.host,
			.sni = host.host,
			.path = host.path.isEmpty() ? defaultPath : host.path,
			.plain = plain,
			.own = host.own,
		});
	};
	for (auto i = 0; i != int(hosts.size()); ++i) {
		// One mirror is enough to notice that the other scheme works.
		if (hosts[i].own || hosts.size() == 1) {
			addMirror(hosts[i], plainFirst);
			addMirror(hosts[i], !plainFirst);
		} else if (i == 1) {
			addMirror(hosts[i], !plainFirst);
			addMirror(hosts[i], plainFirst);
		} else {
			addMirror(hosts[i], plainFirst);
		}
	}

	auto all = std::vector<Route>();
	const auto append = [&](const std::vector<Route> &list, int from, int till) {
		for (auto i = from; i < std::min(till, int(list.size())); ++i) {
			all.push_back(list[i]);
		}
	};
	const auto count = int(front.size() + mirrors.size());
	append(front, 0, 2);
	append(mirrors, 0, 2);
	if (dc != 203) {
		const auto &name = isMediaDc() ? media : primary;
		all.push_back({
			.name = name,
			.group = name,
			.host = name,
			.address = name,
			.sni = name,
			.path = defaultPath,
		});
	}
	append(front, 2, count);
	append(mirrors, 2, count);

	auto good = std::vector<Route>();
	auto bad = std::vector<Route>();
	for (auto &route : all) {
		route.doubtful = IsDoubtfulRoute(route.name)
			|| IsDoubtfulRoute(route.group);
		if (IsBadRoute(route.name)
			|| (route.front && IsBadRoute(route.group))) {
			if (int(bad.size()) < kMaxBadRoutes) {
				bad.push_back(std::move(route));
			}
		} else if (int(good.size()) < kMaxGoodRoutes) {
			good.push_back(std::move(route));
		}
	}
	// A lost network could make the best route bad, so it doesn't wait long.
	const auto best = ranges::find_if(bad, [](const Route &route) {
		return route.front || route.own;
	});
	if (best != end(bad) && int(good.size()) > kGoodRoutesBeforeBad) {
		good.insert(begin(good) + kGoodRoutesBeforeBad, std::move(*best));
		bad.erase(best);
	}
	good.insert(
		end(good),
		std::make_move_iterator(begin(bad)),
		std::make_move_iterator(end(bad)));
	return good;
}

void WsSocket::connectToHost(const QString &address, int port) {
	(void)address;
	(void)port;
	if (_state != State::Idle) {
		return;
	}
	_state = State::Connecting;
	_startedAt = _tickedAt = crl::now();
	_retryDelay = kRetryFailedDelay;
	_connectTimer.callEach(kConnectTick);
	startRound();
}

void WsSocket::startRound() {
	_failures.clear();
	_routes = buildRoutes();
	_nextRoute = 0;
	_roundAt = crl::now();
	launchNext();
}

crl::time WsSocket::connectBudget() const {
	return kConnectBudget;
}

WsSocket::Attempt *WsSocket::findAttempt(int id) const {
	for (const auto &attempt : _attempts) {
		if (attempt->id == id) {
			return attempt.get();
		}
	}
	return nullptr;
}

void WsSocket::launchNext() {
	if (_nextRoute >= int(_routes.size())
		|| int(_attempts.size()) >= kMaxParallelAttempts) {
		return;
	}
	_attempts.push_back(std::make_unique<Attempt>());
	const auto raw = _attempts.back().get();
	raw->route = _routes[_nextRoute++];
	raw->startedAt = _launchedAt = crl::now();
	if (raw->route.doubtful) {
		_launchedAt -= kNextRouteDelay;
	}

	auto &socket = raw->socket;
	socket.setProxy(_proxy);
	// DPI drops a hello of two TCP segments, so no big MLKEM key share.
	auto config = socket.sslConfiguration();
	config.setBackendConfigurationOption(
		QByteArrayLiteral("Groups"),
		QByteArrayLiteral("X25519:P-256:P-384"));
	socket.setSslConfiguration(config);
	if (_protocolForFiles) {
		socket.setSocketOption(
			QAbstractSocket::SendBufferSizeSocketOption,
			kFilesSendBufferSize);
		socket.setSocketOption(
			QAbstractSocket::ReceiveBufferSizeSocketOption,
			kFilesReceiveBufferSize);
	}

	// The id is taken on emit, so a late event can't pass for a new one.
	const auto wrap = [&](void (WsSocket::*handler)(int)) {
		return [=] {
			InvokeQueued(this, [=, id = raw->id] { (this->*handler)(id); });
		};
	};
	connect(
		&socket,
		&QAbstractSocket::connected,
		wrap(&WsSocket::onTcpConnected));
	connect(&socket, &QSslSocket::encrypted, wrap(&WsSocket::onEncrypted));
	connect(&socket, &QSslSocket::readyRead, wrap(&WsSocket::onReadyRead));
	connect(
		&socket,
		&QSslSocket::disconnected,
		wrap(&WsSocket::onDisconnected));
	connect(
		&socket,
		&QAbstractSocket::errorOccurred,
		wrap(&WsSocket::onError));

	startAttempt(*raw);
}

void WsSocket::startAttempt(Attempt &attempt) {
	attempt.id = ++_lastAttemptId;
	attempt.triedAt = crl::now();
	const auto &route = attempt.route;
	auto &socket = attempt.socket;
	if (route.plain) {
		socket.connectToHost(
			route.address,
			kWsPlainPort,
			QIODevice::ReadWrite,
			QAbstractSocket::IPv4Protocol);
		return;
	}
	// The certificate can't match here, MTProto authenticates the server.
	socket.setPeerVerifyMode(route.fronted
		? QSslSocket::VerifyNone
		: QSslSocket::VerifyPeer);
	socket.setPeerVerifyName(route.sni);
	socket.connectToHostEncrypted(
		route.address,
		kWsPort,
		route.sni,
		QIODevice::ReadWrite,
		QAbstractSocket::IPv4Protocol);
}

void WsSocket::connectTick() {
	if (_state != State::Connecting) {
		_connectTimer.cancel();
		return;
	}
	const auto now = crl::now();
	if (now - std::exchange(_tickedAt, now) > kSleptTickGap) {
		_attempts.clear();
		_retryDelay = kRetryFailedDelay;
		startRound();
		return;
	}
	auto failed = std::vector<std::pair<int, QString>>();
	for (const auto &attempt : _attempts) {
		if (const auto since = attempt->tcpConnectedAt) {
			if (now - since >= kHandshakeTimeout) {
				failed.emplace_back(attempt->id, attempt->upgradeSent
					? u"no WebSocket answer"_q
					: u"no TLS answer"_q);
			}
		} else if (now - attempt->startedAt >= kTcpTimeout) {
			failed.emplace_back(attempt->id, u"no TCP answer"_q);
		} else if (attempt->route.front
			&& now - attempt->triedAt >= kFrontTcpTryTimeout) {
			// About every third SYN to the front IP gets dropped.
			attempt->socket.abort();
			startAttempt(*attempt);
		}
	}
	for (const auto &[id, reason] : failed) {
		attemptFailed(id, reason);
	}
	if (_nextRoute < int(_routes.size())) {
		if (now - _launchedAt >= kNextRouteDelay) {
			launchNext();
		}
	} else if (now - _launchedAt >= (_attempts.empty()
		? _retryDelay
		: kRetryAllDelay)) {
		_retryDelay = std::min(_retryDelay * 2, kRetryAllDelay);
		// An error here would make the session wait longer and longer.
		logNoRoute();
		startRound();
		NotifyBypassHostsExhausted();
	}
}

void WsSocket::attemptFailed(int id, const QString &reason) {
	const auto i = ranges::find(_attempts, id, &Attempt::id);
	if (i == end(_attempts) || _state != State::Connecting) {
		return;
	}
	_failures.push_back({ (*i)->route, reason, (*i)->tcpConnectedAt != 0 });
	_attempts.erase(i);
	launchNext();
}

QString WsSocket::logName(const Route &route) const {
	return route.own ? u"own mirror"_q : route.name;
}

void WsSocket::logNoRoute() const {
	const auto now = crl::now();
	const auto last = NoRouteLoggedAt.load();
	if (last && now - last < kNoRouteLogPeriod) {
		return;
	}
	NoRouteLoggedAt = now;
	auto list = QStringList();
	for (const auto &failure : _failures) {
		list.push_back(logName(failure.route) + u" - "_q + failure.reason);
	}
	for (const auto &attempt : _attempts) {
		list.push_back(logName(attempt->route) + u" - still waiting"_q);
	}
	LOG(("Bypass WS: dc %1, no route in %2 ms: %3"
		).arg(dcName()
		).arg(now - _startedAt
		).arg(list.join(u"; "_q)));
}

void WsSocket::attemptWon(int id) {
	const auto now = crl::now();
	auto winner = std::unique_ptr<Attempt>();
	auto skipped = QStringList();
	const auto lost = [&](const Route &route, bool tcpConnected) {
		MarkLostRoute(route.name, _roundAt);
		if (!route.front || !tcpConnected) {
			MarkLostRoute(route.group, _roundAt);
		}
	};
	for (const auto &failure : _failures) {
		if (failure.tcpConnected) {
			MarkBadRoute(failure.route.name);
		} else {
			lost(failure.route, false);
		}
		skipped.push_back(logName(failure.route) + u" - "_q + failure.reason);
	}
	for (auto &attempt : _attempts) {
		if (attempt->id == id) {
			winner = std::move(attempt);
		} else if (now - attempt->startedAt >= kNextRouteDelay) {
			lost(attempt->route, attempt->tcpConnectedAt != 0);
			skipped.push_back(logName(attempt->route) + u" - slow"_q);
		}
	}
	_attempts.clear();
	_failures.clear();
	_connectTimer.cancel();
	_incoming = base::take(winner->incoming);
	_attempts.push_back(std::move(winner));
	_state = State::Connected;
	_connectedAt = _receivedAt = now;

	const auto &route = _attempts.front()->route;
	ForgiveLostRoute(route.name);
	if (route.group != route.name) {
		MarkGoodRoute(route.group);
	}
	LOG(("Bypass WS: dc %1 connected in %2 ms through %3%4"
		).arg(dcName()
		).arg(now - _startedAt
		).arg(logName(route)
		).arg(skipped.isEmpty()
			? QString()
			: (u", skipped: "_q + skipped.join(u"; "_q))));
	if (route.front) {
		FrontingFirst = route.fronted;
	} else if (!route.host.endsWith(u".web.telegram.org"_q)) {
		MirrorPlainFirst = route.plain;
	}
	_connected.fire({});
}

void WsSocket::onTcpConnected(int id) {
	const auto attempt = findAttempt(id);
	if (!attempt || _state != State::Connecting) {
		return;
	}
	attempt->tcpConnectedAt = crl::now();
	if (attempt->route.plain) {
		sendUpgrade(*attempt);
	}
}

void WsSocket::onEncrypted(int id) {
	const auto attempt = findAttempt(id);
	if (attempt && _state == State::Connecting) {
		sendUpgrade(*attempt);
	}
}

void WsSocket::sendUpgrade(Attempt &attempt) {
	auto keyBytes = QByteArray(16, Qt::Uninitialized);
	auto *rng = QRandomGenerator::global();
	for (auto i = 0; i != keyBytes.size(); ++i) {
		keyBytes[i] = char(rng->bounded(256));
	}
	attempt.secKey = keyBytes.toBase64();
	attempt.upgradeSent = true;

	auto request = QByteArray();
	request += "GET " + attempt.route.path.toLatin1() + " HTTP/1.1\r\n";
	request += "Host: " + attempt.route.host.toLatin1() + "\r\n";
	request += "Upgrade: websocket\r\n";
	request += "Connection: Upgrade\r\n";
	request += "Sec-WebSocket-Key: " + attempt.secKey + "\r\n";
	request += "Sec-WebSocket-Version: 13\r\n";
	request += "Sec-WebSocket-Protocol: binary\r\n";
	request += "Origin: https://web.telegram.org\r\n";
	request += "User-Agent: " + QByteArray(kUserAgent) + "\r\n";
	request += "\r\n";
	attempt.socket.write(request);
}

auto WsSocket::consumeUpgradeResponse(
	Attempt &attempt,
	QString &reason) const
-> Upgrade {
	auto &incoming = attempt.incoming;
	const auto end = incoming.indexOf("\r\n\r\n");
	if (end < 0) {
		reason = u"too long answer"_q;
		return (incoming.size() < kMaxUpgradeResponse)
			? Upgrade::Wait
			: Upgrade::Bad;
	}
	const auto lines = incoming.left(end).split('\n');
	const auto status = lines.front().trimmed();
	if (!status.contains(" 101")) {
		reason = u"answered "_q + QString::fromLatin1(status.left(40));
		return Upgrade::Bad;
	}
	const auto expected = QCryptographicHash::hash(
		attempt.secKey + QByteArray(kAcceptGuid),
		QCryptographicHash::Sha1).toBase64();
	for (const auto &line : lines) {
		const auto colon = line.indexOf(':');
		if (colon >= 0
			&& line.left(colon).trimmed().toLower() == "sec-websocket-accept"
			&& line.mid(colon + 1).trimmed() == expected) {
			incoming.remove(0, end + 4);
			return Upgrade::Done;
		}
	}
	reason = u"wrong WebSocket key"_q;
	return Upgrade::Bad;
}

void WsSocket::onReadyRead(int id) {
	const auto attempt = findAttempt(id);
	if (!attempt) {
		return;
	} else if (_state == State::Connecting) {
		if (!attempt->upgradeSent) {
			return;
		}
		attempt->incoming.append(attempt->socket.readAll());
		auto reason = QString();
		const auto upgrade = consumeUpgradeResponse(*attempt, reason);
		if (upgrade == Upgrade::Bad) {
			attemptFailed(id, reason);
			return;
		} else if (upgrade == Upgrade::Wait) {
			return;
		}
		attemptWon(id);
		if (_state != State::Connected) {
			return;
		}
	} else if (_state == State::Connected) {
		_incoming.append(attempt->socket.readAll());
	} else {
		return;
	}
	const auto was = _appData.size();
	const auto alive = parseFrames();
	if (_appData.size() > was) {
		const auto &route = attempt->route;
		if (!_received) {
			NotifyBypassConnected();
			if (!route.host.endsWith(u".web.telegram.org"_q)) {
				NotifyBypassHostWorked(route.host, route.own);
			}
		}
		_replyTimer.cancel();
		_receivedAt = crl::now();
		_received += _appData.size() - was;
		if (!_routeConfirmed && _received >= kConfirmRouteBytes) {
			_routeConfirmed = true;
			MarkGoodRoute(route.name);
		}
		// The last data before a close can carry an error code.
		const auto weak = QPointer<QObject>(this);
		_readyRead.fire({});
		if (!weak || _state != State::Connected) {
			return;
		}
	}
	if (!alive) {
		connectionLost(
			u"closed by the server"_q,
			crl::now() - _connectedAt < kShortConnectionTime);
	}
}

bool WsSocket::parseFrames() {
	auto offset = 0;
	const auto size = _incoming.size();
	const auto data = reinterpret_cast<const uchar*>(_incoming.constData());
	while (true) {
		// A big frame through a slow network must not look like silence.
		if (_frameLeft > 0) {
			const auto part = std::min(_frameLeft, int64(size - offset));
			_appData.append(_incoming.constData() + offset, part);
			_frameLeft -= part;
			offset += int(part);
		}
		if (_frameLeft > 0 || size - offset < 2) {
			break;
		}
		const auto first = data[offset];
		const auto second = data[offset + 1];
		const auto opcode = quint8(first & 0x0F);
		const auto masked = ((second & 0x80) != 0);
		auto length = quint64(second & 0x7F);
		auto header = 2;
		if (length == 126) {
			if (size - offset < 4) {
				break;
			}
			length = (quint64(data[offset + 2]) << 8)
				| quint64(data[offset + 3]);
			header = 4;
		} else if (length == 127) {
			if (size - offset < 10) {
				break;
			}
			length = 0;
			for (auto i = 0; i != 8; ++i) {
				length = (length << 8) | quint64(data[offset + 2 + i]);
			}
			header = 10;
		}
		if (length > kMaxFramePayload) {
			return false;
		}
		if (opcode <= kOpcodeBinary && !masked) {
			_frameLeft = int64(length);
			offset += header;
			continue;
		}
		if (masked) {
			header += 4;
		}
		if (quint64(size - offset) < quint64(header) + length) {
			break;
		}
		auto payload = QByteArray(
			_incoming.constData() + offset + header,
			int(length));
		if (masked) {
			const auto mask = data + offset + header - 4;
			for (auto i = 0; i != int(length); ++i) {
				payload[i] = char(uchar(payload[i]) ^ mask[i % 4]);
			}
		}
		offset += header + int(length);

		switch (opcode) {
		case kOpcodeContinuation:
		case kOpcodeBinary:
		case kOpcodeText:
			if (!payload.isEmpty()) {
				_appData.append(payload);
			}
			break;
		case kOpcodeClose:
			return false;
		case kOpcodePing:
			writeFrame(
				bytes::make_span(
					reinterpret_cast<const bytes::type*>(payload.constData()),
					payload.size()),
				kOpcodePong);
			break;
		case kOpcodePong:
			break;
		default:
			return false;
		}
	}
	if (offset > 0) {
		_incoming.remove(0, offset);
	}
	return true;
}

void WsSocket::writeFrame(bytes::const_span payload, quint8 opcode) {
	const auto length = quint64(payload.size());
	auto frame = QByteArray();
	frame.reserve(int(length) + 14);
	frame.append(char(0x80 | opcode));
	if (length < 126) {
		frame.append(char(0x80 | char(length)));
	} else if (length <= 0xFFFF) {
		frame.append(char(0x80 | 126));
		frame.append(char((length >> 8) & 0xFF));
		frame.append(char(length & 0xFF));
	} else {
		frame.append(char(0x80 | 127));
		for (auto i = 7; i >= 0; --i) {
			frame.append(char((length >> (i * 8)) & 0xFF));
		}
	}
	auto maskBytes = QByteArray(4, Qt::Uninitialized);
	auto *rng = QRandomGenerator::global();
	for (auto i = 0; i != 4; ++i) {
		maskBytes[i] = char(rng->bounded(256));
	}
	frame.append(maskBytes);
	const auto from = reinterpret_cast<const char*>(payload.data());
	for (auto i = 0; i != int(length); ++i) {
		frame.append(char(from[i] ^ maskBytes[i % 4]));
	}
	_attempts.front()->socket.write(frame);
	if (!_sendTimer.isActive()) {
		_confirmedBytes = sending().confirmed;
		_sendTimer.callOnce(kSendCheckPeriod);
	}
}

WsSocket::Sending WsSocket::sending() const {
	auto result = Sending();
#ifdef Q_OS_WIN
	if (_proxy.type() == QNetworkProxy::Socks5Proxy) {
		return result; // It has no real descriptor.
	}
	auto version = DWORD(0);
	auto info = TCP_INFO_v0();
	auto size = DWORD(0);
	const auto failed = WSAIoctl(
		SOCKET(_attempts.front()->socket.socketDescriptor()),
		SIO_TCP_INFO,
		&version,
		sizeof(version),
		&info,
		sizeof(info),
		&size,
		nullptr,
		nullptr);
	if (!failed) {
		result.waiting = info.BytesInFlight;
		result.confirmed = int64(info.BytesOut)
			- int64(info.BytesRetrans)
			- int64(info.BytesInFlight);
	}
#endif // Q_OS_WIN
	return result;
}

// The session gives a minute to a file part, a frozen route is seen sooner.
void WsSocket::checkSending() {
	if (_state != State::Connected) {
		return;
	}
	const auto now = sending();
	if (!now.waiting) {
		return;
	} else if (now.confirmed == std::exchange(_confirmedBytes, now.confirmed)) {
		connectionLost(u"sending is stuck"_q, true);
	} else {
		_sendTimer.callOnce(kSendCheckPeriod);
	}
}

bool WsSocket::isGoodStartNonce(bytes::const_span nonce) {
	Expects(nonce.size() >= 2 * sizeof(uint32));

	const auto bytes = nonce.data();
	const auto zero = *reinterpret_cast<const uchar*>(bytes);
	const auto first = *reinterpret_cast<const uint32*>(bytes);
	const auto second = *(reinterpret_cast<const uint32*>(bytes) + 1);
	const auto reserved01 = 0x000000EFU;
	const auto reserved11 = 0x44414548U;
	const auto reserved12 = 0x54534F50U;
	const auto reserved13 = 0x20544547U;
	const auto reserved14 = 0xEEEEEEEEU;
	const auto reserved15 = 0xDDDDDDDDU;
	const auto reserved16 = 0x02010316U;
	const auto reserved21 = 0x00000000U;
	return (zero != reserved01)
		&& (first != reserved11)
		&& (first != reserved12)
		&& (first != reserved13)
		&& (first != reserved14)
		&& (first != reserved15)
		&& (first != reserved16)
		&& (second != reserved21);
}

void WsSocket::timedOut() {
	if (_state == State::Connected) {
		// Some networks freeze a connection after the first kilobytes.
		const auto &route = _attempts.front()->route;
		if (crl::now() - _receivedAt >= kSilenceToBlame) {
			blameRoute();
		}
		LOG(("Bypass WS: dc %1, no answer through %2 after %3 KB in %4 s"
			).arg(dcName()
			).arg(logName(route)
			).arg(_received / 1024
			).arg((crl::now() - _connectedAt) / 1000));
	} else if (_state == State::Connecting) {
		logNoRoute();
		NotifyBypassHostsExhausted();
	}
}

void WsSocket::onNoReply() {
	if (_state == State::Connected && !_received) {
		NotifyBypassHostsExhausted();
		connectionLost(u"no first answer"_q, true);
	}
}

bool WsSocket::isConnected() {
	// Events are queued, so the last data is read after the socket closes.
	return (_state == State::Connected);
}

bool WsSocket::hasBytesAvailable() {
	return !_appData.isEmpty();
}

int64 WsSocket::read(bytes::span buffer) {
	const auto size = std::min(int64(buffer.size()), int64(_appData.size()));
	if (size <= 0) {
		return 0;
	}
	memcpy(buffer.data(), _appData.constData(), size);
	_appData.remove(0, int(size));
	return size;
}

void WsSocket::write(bytes::const_span prefix, bytes::const_span buffer) {
	Expects(!buffer.empty());

	if (_state != State::Connected) {
		return;
	}
	if (!_received && !_replyTimer.isActive()) {
		_replyTimer.callOnce(kFirstReplyTimeout);
	}
	if (prefix.empty()) {
		writeFrame(buffer, kOpcodeBinary);
		return;
	}
	auto combined = bytes::vector(prefix.size() + buffer.size());
	bytes::copy(bytes::make_span(combined).subspan(0, prefix.size()), prefix);
	bytes::copy(
		bytes::make_span(combined).subspan(prefix.size()),
		buffer);
	writeFrame(bytes::make_span(combined), kOpcodeBinary);
}

int32 WsSocket::debugState() {
	return _attempts.empty()
		? int32(QAbstractSocket::UnconnectedState)
		: int32(_attempts.front()->socket.state());
}

QString WsSocket::debugPostfix() const {
	return u" (wss)"_q;
}

void WsSocket::onDisconnected(int id) {
	if (_state == State::Connected && findAttempt(id)) {
		_state = State::Failed;
		_disconnected.fire({});
	}
}

void WsSocket::onError(int id) {
	const auto attempt = findAttempt(id);
	if (!attempt) {
		return;
	}
	const auto text = attempt->socket.errorString();
	if (_state == State::Connecting) {
		attemptFailed(id, (!attempt->tcpConnectedAt
			? u"TCP: "_q
			: !attempt->upgradeSent
			? u"TLS: "_q
			: u"WebSocket: "_q) + (attempt->route.own
				? u"error %1"_q.arg(int(attempt->socket.error()))
				: text));
	} else if (_state == State::Connected) {
		logError(attempt->socket.error(), text);
		connectionLost(
			attempt->route.own ? u"error"_q : text,
			crl::now() - _connectedAt < kShortConnectionTime);
	}
}

// A route that already carried enough data gets a warning first.
void WsSocket::blameRoute() const {
	const auto &route = _attempts.front()->route;
	if (crl::now() - _receivedAt >= kSleptSilence) {
		return;
	} else if (_routeConfirmed) {
		MarkFrozenRoute(route.name, _connectedAt);
	} else {
		MarkBadRoute(route.name);
	}
}

void WsSocket::connectionLost(const QString &reason, bool blame) {
	const auto &route = _attempts.front()->route;
	if (blame) {
		blameRoute();
	}
	LOG(("Bypass WS: dc %1 lost %2 after %3 KB in %4 s: %5"
		).arg(dcName()
		).arg(logName(route)
		).arg(_received / 1024
		).arg((crl::now() - _connectedAt) / 1000
		).arg(reason));
	fail();
}

void WsSocket::fail() {
	if (_state == State::Failed) {
		return;
	}
	_state = State::Failed;
	_replyTimer.cancel();
	_error.fire({});
}

} // namespace MTP::details
