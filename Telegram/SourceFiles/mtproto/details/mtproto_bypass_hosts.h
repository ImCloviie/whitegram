/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"
#include "crl/crl_time.h"

#include <QtCore/QString>

#include <vector>

namespace MTP::details {

struct BypassHostRequest {
	int dc = 2;
	bool isTestDc = false;
};

struct BypassHost {
	QString host;
	QString path; // Empty for the usual /apiws.
	bool own = false; // Entered by the user, must not get to the log.
};

using BypassHostsResolver = Fn<std::vector<BypassHost>(BypassHostRequest)>;
using BypassHostWorkedHandler = Fn<void(const QString &host, bool own)>;
using BypassHostsExhaustedHandler = Fn<void()>;
using DirectStalledHandler = Fn<void(
	const void *instance,
	int shiftedDcId)>;

void SetBypassHostsResolver(BypassHostsResolver resolver);
void SetBypassHostWorkedHandler(BypassHostWorkedHandler handler);
void SetBypassHostsExhaustedHandler(BypassHostsExhaustedHandler handler);
void SetDirectStalledHandler(DirectStalledHandler handler);

// The mirrors in the order they should be tried.
[[nodiscard]] std::vector<BypassHost> ResolveBypassHosts(
	BypassHostRequest request);
void NotifyBypassHostWorked(const QString &host, bool own);
void NotifyBypassHostsExhausted();

// A direct connection was established, but stopped answering.
void NotifyDirectStalled(const void *instance, int shiftedDcId);

void NotifyBypassConnected();
[[nodiscard]] crl::time LastBypassConnectedAt();

[[nodiscard]] std::vector<QString> DefaultBypassMirrors();

} // namespace MTP::details
