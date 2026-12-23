/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mtproto/details/mtproto_bypass_hosts.h"

#include <atomic>

namespace MTP::details {
namespace {

BypassHostsResolver Resolver;
BypassHostWorkedHandler WorkedHandler;
BypassHostsExhaustedHandler ExhaustedHandler;
DirectStalledHandler StalledHandler;
std::atomic<crl::time> LastConnectedAt = 0;

constexpr const char *kCfBases[] = {
	"pclead.co.uk",
	"offshor.co.uk",
	"cakeisalie.co.uk",
	"noskomnadzor.co.uk",
	"lovetrue.co.uk",
	"sorokdva.co.uk",
	"pyatdesyatdva.co.uk",
	"kartoshka.co.uk",
	"sorokodin.co.uk",
	"pyatdesyatodin.co.uk",
	"notelega.co.uk",
	"ebally.co.uk",
	"nebally.co.uk",
	"havegreatday.co.uk",
	"pomogite.co.uk",
	"fixtelega.co.uk",
	"sadnews.co.uk",
	"onedaychamp.co.uk",
	"stopblocking.co.uk",
	"nothingthere.co.uk",
};

} // namespace

void SetBypassHostsResolver(BypassHostsResolver resolver) {
	Resolver = std::move(resolver);
}

void SetBypassHostWorkedHandler(BypassHostWorkedHandler handler) {
	WorkedHandler = std::move(handler);
}

void SetBypassHostsExhaustedHandler(BypassHostsExhaustedHandler handler) {
	ExhaustedHandler = std::move(handler);
}

void SetDirectStalledHandler(DirectStalledHandler handler) {
	StalledHandler = std::move(handler);
}

std::vector<QString> DefaultBypassMirrors() {
	auto result = std::vector<QString>();
	for (const auto base : kCfBases) {
		result.push_back(QString::fromLatin1(base));
	}
	return result;
}

std::vector<BypassHost> ResolveBypassHosts(BypassHostRequest request) {
	return Resolver ? Resolver(request) : std::vector<BypassHost>();
}

void NotifyBypassHostWorked(const QString &host, bool own) {
	if (WorkedHandler) {
		WorkedHandler(host, own);
	}
}

void NotifyBypassConnected() {
	LastConnectedAt = crl::now();
}

crl::time LastBypassConnectedAt() {
	return LastConnectedAt.load();
}

void NotifyBypassHostsExhausted() {
	if (ExhaustedHandler) {
		ExhaustedHandler();
	}
}

void NotifyDirectStalled(const void *instance, int shiftedDcId) {
	if (StalledHandler) {
		StalledHandler(instance, shiftedDcId);
	}
}

} // namespace MTP::details
