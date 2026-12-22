// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

class HistoryItem;

namespace Data {
class Thread;
} // namespace Data

namespace Window {
class SessionController;
} // namespace Window

namespace WhiteFeatures::ChatReplay {

void ShowFrom(
	not_null<Window::SessionController*> window,
	not_null<HistoryItem*> item);
void ShowLast(
	not_null<Window::SessionController*> window,
	not_null<Data::Thread*> thread);
void ShowItems(
	not_null<Window::SessionController*> window,
	std::vector<not_null<HistoryItem*>> items);

} // namespace WhiteFeatures::ChatReplay
