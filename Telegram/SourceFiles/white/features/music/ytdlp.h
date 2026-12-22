/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "white/features/music/music_service.h"

// Runs the official yt-dlp.exe, downloaded on the user's request.
// yt-dlp is Unlicense, its Windows executable as a whole is GPLv3+:
// https://github.com/yt-dlp/yt-dlp/blob/master/THIRD_PARTY_LICENSES.txt
namespace Whitegram::Music::YtDlp {

[[nodiscard]] bool Enabled();
[[nodiscard]] bool Installed();
[[nodiscard]] bool Wanted(Source source, const QString &query);
[[nodiscard]] bool ValidProxy(const QString &proxy);

// -1 while no install runs, otherwise the percent received.
[[nodiscard]] int InstallProgress();
[[nodiscard]] QString InstallError();
[[nodiscard]] rpl::producer<> InstallChanges();
void Install();

void Search(
	const QString &query,
	Source source,
	Fn<void(SearchResult)> done);
void Download(
	const QString &url,
	const QString &path,
	Fn<void(QString error)> done);

} // namespace Whitegram::Music::YtDlp
