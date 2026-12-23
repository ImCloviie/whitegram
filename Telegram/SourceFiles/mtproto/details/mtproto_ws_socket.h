/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mtproto/details/mtproto_abstract_socket.h"

#include "base/timer.h"

#include <QtNetwork/QNetworkProxy>

namespace MTP::details {

class WsSocket final : public AbstractSocket {
public:
	WsSocket(
		not_null<QThread*> thread,
		const QNetworkProxy &proxy,
		bool protocolForFiles,
		int16 protocolDcId);
	~WsSocket();

	void connectToHost(const QString &address, int port) override;
	bool isGoodStartNonce(bytes::const_span nonce) override;
	void timedOut() override;
	bool isConnected() override;
	bool hasBytesAvailable() override;
	int64 read(bytes::span buffer) override;
	void write(bytes::const_span prefix, bytes::const_span buffer) override;

	int32 debugState() override;
	QString debugPostfix() const override;

private:
	enum class State {
		Idle,
		Connecting,
		Connected,
		Failed,
	};
	enum class Upgrade {
		Wait,
		Done,
		Bad,
	};

	// One way to reach the data center.
	struct Route {
		QString name; // For the log and for remembering bad routes.
		QString group; // Routes that are usually blocked together.
		QString host;
		QString address;
		QString sni;
		QString path;
		bool front = false;
		bool fronted = false;
		bool plain = false;
		bool own = false;
		bool doubtful = false;
	};
	struct Attempt;
	struct Sending {
		int64 confirmed = 0; // By the other side.
		int64 waiting = 0; // Sent, but not confirmed yet.
	};
	struct Failure {
		Route route;
		QString reason;
		bool tcpConnected = false;
	};

	void startRound();
	void launchNext();
	void startAttempt(Attempt &attempt);
	void connectTick();
	void attemptFailed(int id, const QString &reason);
	void attemptWon(int id);
	[[nodiscard]] Attempt *findAttempt(int id) const;

	void onTcpConnected(int id);
	void onEncrypted(int id);
	void onReadyRead(int id);
	void onDisconnected(int id);
	void onError(int id);
	void onNoReply();
	void sendUpgrade(Attempt &attempt);
	[[nodiscard]] Upgrade consumeUpgradeResponse(
		Attempt &attempt,
		QString &reason) const;
	[[nodiscard]] bool parseFrames();
	void writeFrame(bytes::const_span payload, quint8 opcode);
	void connectionLost(const QString &reason, bool blame);
	void blameRoute() const;
	void checkSending();
	void fail();
	void logNoRoute() const;
	[[nodiscard]] QString logName(const Route &route) const;
	[[nodiscard]] Sending sending() const;

	[[nodiscard]] std::vector<Route> buildRoutes() const;
	[[nodiscard]] crl::time connectBudget() const override;
	[[nodiscard]] int extractDc() const;
	[[nodiscard]] bool isTestDc() const;
	[[nodiscard]] bool isMediaDc() const;
	[[nodiscard]] QString dcName() const;

	const int16 _protocolDcId = 0;
	const QNetworkProxy _proxy;
	const bool _protocolForFiles = false;
	State _state = State::Idle;
	QByteArray _incoming;
	QByteArray _appData;
	int64 _frameLeft = 0;

	std::vector<Route> _routes;
	int _nextRoute = 0;
	int _lastAttemptId = 0;
	// While connecting several attempts race, then only the winner is left.
	std::vector<std::unique_ptr<Attempt>> _attempts;
	std::vector<Failure> _failures;
	crl::time _startedAt = 0;
	crl::time _roundAt = 0;
	crl::time _launchedAt = 0;
	crl::time _tickedAt = 0;
	crl::time _retryDelay = 0;
	crl::time _connectedAt = 0;
	crl::time _receivedAt = 0;
	int64 _received = 0;
	int64 _confirmedBytes = 0;
	bool _routeConfirmed = false;
	base::Timer _connectTimer;
	base::Timer _replyTimer;
	base::Timer _sendTimer;

};

} // namespace MTP::details
