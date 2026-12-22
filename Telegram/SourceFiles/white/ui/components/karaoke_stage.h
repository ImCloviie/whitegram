/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "ui/rp_widget.h"
#include "white/features/music/karaoke_preset.h"
#include "white/ui/components/karaoke_demo.h"

#include <optional>
#include <vector>

namespace WhiteUi {

class LyricsWindow;
class PaintedButton;

[[nodiscard]] QString KaraokePartName(::Whitegram::Music::KaraokeElement part);
// Shows or hides a part; one the automatic layout has no room for gets a place of its own.
void SetKaraokePartShown(
	::Whitegram::Music::KaraokeStyle &style,
	::Whitegram::Music::KaraokeElement part,
	bool shown);

// Edits of the current look with an undo history; a preview is shown without being saved.
class KaraokeEdits final {
public:
	using Style = ::Whitegram::Music::KaraokeStyle;
	using Change = Fn<void(Style&)>;

	~KaraokeEdits();

	void preview(const Change &change);
	// A merged change joins the previous step of the history.
	void commit(const Change &change, bool merge = false);
	// Drops an unfinished preview, the saved look stays.
	void cancel();
	void undo();
	void redo();
	[[nodiscard]] bool canUndo() const { return !_undo.empty(); }
	[[nodiscard]] bool canRedo() const { return !_redo.empty(); }
	// WHY: a finished drag is on the screen already, so the look itself reports no change.
	[[nodiscard]] rpl::producer<> historyChanges() const { return _changes.events(); }

private:
	void step(std::vector<Style> &from, std::vector<Style> &to);

	// The saved look while an unfinished change is on the screen.
	std::optional<Style> _base;
	std::vector<Style> _undo;
	std::vector<Style> _redo;
	rpl::event_stream<> _changes;

};

// The canvas of the editor: the real karaoke on a demo track with frames around its parts.
class KaraokeStage final : public Ui::RpWidget {
public:
	using Part = ::Whitegram::Music::KaraokeElement;

	KaraokeStage(QWidget *parent, not_null<KaraokeEdits*> edits);

	void select(std::optional<Part> part);
	[[nodiscard]] std::optional<Part> selected() const { return _selected.current(); }
	[[nodiscard]] rpl::producer<std::optional<Part>> selectedValue() const {
		return _selected.value();
	}
	// Place of a part in fractions of the karaoke window, empty for a hidden one.
	[[nodiscard]] QRectF place(Part part) const;
	// The place after its edges were shifted, in the same fractions.
	[[nodiscard]] QRectF moved(
		Part part,
		const QRectF &place,
		int edges,
		QPointF shift) const;
	[[nodiscard]] bool handleKey(not_null<QKeyEvent*> e);
	// What lies behind the canvas, a picture of the whole editor.
	void setBackdrop(const QImage &backdrop);
	// The canvas takes the whole widget, as the karaoke will look.
	void setWhole(bool whole);

	[[nodiscard]] const KaraokeDemo &demo() const { return _demo; }
	[[nodiscard]] std::int64_t position() const;
	[[nodiscard]] bool playing() const { return _playing; }
	void setPlaying(bool playing);
	void seek(std::int64_t position);

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	struct Drag {
		Part part = Part::Lyrics;
		// Edges that follow the mouse, none moves the whole part.
		int edges = 0;
		QPointF from;
		QRectF rect;
		QRectF current;
		bool started = false;
	};
	struct Hit {
		std::optional<Part> part;
		int edges = 0;
	};

	void setupOverlay();
	void validateFrame();
	void paintOverlay(QPainter &p);
	void mousePress(not_null<QMouseEvent*> e);
	void mouseMove(not_null<QMouseEvent*> e);
	void mouseRelease(not_null<QMouseEvent*> e);
	void syncPlayback();
	void nudge(QPointF shift);
	void scaleSelected(double by);
	void setupTools();
	void placeCanvas();
	void placeTools();

	// Canvas pixels.
	[[nodiscard]] QRectF partRect(Part part) const;
	[[nodiscard]] QRectF fraction(const QRectF &rect) const;
	[[nodiscard]] Hit hitTest(QPointF point) const;
	[[nodiscard]] QRectF dragged(const Drag &drag, QPointF to, bool snap);
	// Shift that puts the closest of the edges on a guide, which is then drawn.
	[[nodiscard]] double snapShift(
		Part part,
		const std::vector<double> &edges,
		bool vertical);

	const not_null<KaraokeEdits*> _edits;
	const KaraokeDemo _demo;

	Ui::RpWidget *_canvas = nullptr;
	LyricsWindow *_view = nullptr;
	Ui::RpWidget *_overlay = nullptr;
	// The shadow with a hole for the canvas, drawn once for a size.
	QImage _frame;
	QImage _backdrop;
	// Quick actions beside the selected part.
	Ui::RpWidget *_tools = nullptr;
	PaintedButton *_center = nullptr;
	PaintedButton *_home = nullptr;
	bool _whole = false;

	rpl::variable<std::optional<Part>> _selected;
	std::optional<Part> _hovered;
	std::optional<Drag> _drag;
	std::vector<QLineF> _guides;
	crl::time _nudgedAt = 0;

	bool _playing = true;
	std::int64_t _position = 0;
	crl::time _positionAt = 0;

};

} // namespace WhiteUi
