/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/timer.h"
#include "base/unique_qptr.h"
#include "ui/rp_widget.h"
#include "white/ui/components/karaoke_controls.h"

namespace Ui {
class InputField;
class PopupMenu;
class ScrollArea;
class VerticalLayout;
} // namespace Ui

class QScreen;

namespace Window {
class SessionController;
} // namespace Window

namespace WhiteUi {

[[nodiscard]] QString KaraokePresetsFolder();
// Fires when the user's own presets were saved, imported or deleted.
[[nodiscard]] rpl::producer<> KaraokePresetsChanges();
enum class KaraokeNotice {
	Done,
	Failed,
};
// A glass plate that slides in at the top of the parent; with a preset it shows a small picture of it.
void ShowKaraokeNotice(
	not_null<QWidget*> parent,
	KaraokeNotice type,
	const QString &title,
	const QString &text = QString(),
	const ::Whitegram::Music::KaraokePreset *preset = nullptr);
// Both ask for a file and report the result in a notice over the parent.
void ImportKaraokePreset(
	not_null<QWidget*> parent,
	Fn<void(::Whitegram::Music::KaraokePresetFile)> done);
void ExportKaraokePreset(
	not_null<QWidget*> parent,
	const ::Whitegram::Music::KaraokePreset &preset);

// A small picture of a look: its parts as blocks over its background.
void PaintKaraokePreview(
	QPainter &p,
	const ::Whitegram::Music::KaraokeStyle &look,
	const QRectF &rect,
	double radius);

// Opens the only editor window or brings it forward; no music has to play.
void ShowKaraokeEditor(not_null<Window::SessionController*> controller);
// A window of its own over the whole screen, it deletes itself when closed.
[[nodiscard]] QWidget *OpenKaraokeEditorWindow(not_null<QScreen*> screen);

// The whole editor: the library on the left, the canvas in the middle, properties on the right.
class KaraokeEditor final : public Ui::RpWidget {
public:
	KaraokeEditor(QWidget *parent, Fn<void()> close);

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	using Part = ::Whitegram::Music::KaraokeElement;
	using Style = ::Whitegram::Music::KaraokeStyle;
	using PresetFile = ::Whitegram::Music::KaraokePresetFile;
	enum class Tab {
		Presets,
		Layers,
		Effects,
	};
	// A rounded card with scrolled content.
	struct Panel {
		Ui::RpWidget *card = nullptr;
		Ui::ScrollArea *scroll = nullptr;
	};

	void setupTopBar();
	void paintSave(QPainter &p, const QRectF &rect, double over, double active);
	void setupTabs();
	void setupBottomBar();
	void setupPreviewHint();
	// The panels slide away and the canvas takes the whole screen; its parts stay editable.
	void setPreview(bool preview);
	void updateLayout();
	void validateBackdrop();
	[[nodiscard]] Panel makePanel();
	void fillPanel(
		const Panel &panel,
		Fn<void(not_null<Ui::VerticalLayout*>)> fill,
		bool keepScroll);
	void refreshLibrary(bool keepScroll);
	void refreshProperties();
	void tick();

	void fillLayers(not_null<Ui::VerticalLayout*> container);
	void addLayer(not_null<Ui::VerticalLayout*> container, Part part);
	void fillEffects(not_null<Ui::VerticalLayout*> container);
	void fillPresets(not_null<Ui::VerticalLayout*> container);
	void addPresets(
		not_null<Ui::VerticalLayout*> container,
		const std::vector<PresetFile> &presets);
	void showPresetMenu(const PresetFile &file);
	void fillBackground(not_null<Ui::VerticalLayout*> container);
	void fillPart(not_null<Ui::VerticalLayout*> container, Part part);
	void addPlace(not_null<Ui::VerticalLayout*> container, Part part);
	void addWidgetChoice(KaraokeForm &form, int Style::*field);
	void addFontChoice(KaraokeForm &form);

	void loadPresets();
	void openPreset(const PresetFile &file);
	[[nodiscard]] bool changed() const;
	// There is something to write: other edits, another name or a look not kept anywhere.
	[[nodiscard]] bool canSave() const;
	void refreshSave();
	void save(bool asNew);

	const Fn<void()> _close;
	KaraokeEdits _edits;
	KaraokeStage *_stage = nullptr;
	base::unique_qptr<Ui::PopupMenu> _menu;

	Ui::RpWidget *_top = nullptr;
	Ui::InputField *_name = nullptr;
	Panel _library;
	Panel _properties;
	Ui::RpWidget *_tabs = nullptr;
	Ui::RpWidget *_bottom = nullptr;

	Ui::RpWidget *_previewHint = nullptr;
	Ui::Animations::Simple _previewAnimation;
	bool _preview = false;
	QImage _backdrop;

	Tab _tab = Tab::Presets;
	std::vector<PresetFile> _own;
	// The preset the edits belong to; without a path it is not the user's own yet.
	PresetFile _opened;
	rpl::variable<bool> _canSave = false;
	PaintedButton *_save = nullptr;
	PaintedButton *_reset = nullptr;
	Ui::Animations::Simple _savedAnimation;

	base::Timer _tick;
	rpl::variable<QRectF> _place;

};

} // namespace WhiteUi
