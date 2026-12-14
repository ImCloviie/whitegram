// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/chat_wrapped/chat_wrapped_style.h"

namespace Ui {
class GenericBox;
class VerticalLayout;
} // namespace Ui

namespace WhiteFeatures::ChatWrapped {

struct PanelArgs {
	not_null<Ui::GenericBox*> box;
	not_null<Style*> style;
	not_null<std::vector<Preset>*> presets;
	// The tab shown, kept when the panel is built again.
	not_null<int*> tab;
	bool group = false;
	QString defaultTitle;
	QString defaultCaption;
	// The accent the avatar theme takes, 0 without one.
	Fn<uint32()> avatar;
	// The current slide, rendered to the given height in device pixels.
	Fn<QImage(int)> snapshot;
	// Something in the style changed: draw the card again.
	Fn<void()> changed;
	// A preset replaced the whole style: build the panel again.
	Fn<void()> replaced;
	// Returns false when the picture can't be opened.
	Fn<bool(const QString&)> choosePicture;
	Fn<void()> store;
};

// Tabs of settings; every change is drawn at once, nothing is recounted.
void AddPanel(not_null<Ui::VerticalLayout*> container, PanelArgs args);

} // namespace WhiteFeatures::ChatWrapped
