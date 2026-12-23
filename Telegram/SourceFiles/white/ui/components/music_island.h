// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "white/ui/utils/lyrics_engine.h"
#include "white/ui/utils/track_analysis.h"
#include "data/data_audio_msg_id.h"
#include "media/audio/media_audio.h"
#include "ui/effects/animations.h"
#include "ui/rp_widget.h"
#include "ui/text/text.h"
#include "base/timer.h"
#include "base/unique_qptr.h"
#include <QPointer>
#include <QTimer>

namespace Data {
class DocumentMedia;
} // namespace Data

namespace Media::View {
class PlaybackProgress;
} // namespace Media::View

namespace Window {
class SessionController;
} // namespace Window

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace WhiteUi {
class LyricsWindow;
} // namespace AyuUi

namespace WhiteUi {

class MusicIsland final : public Ui::RpWidget {
public:
	MusicIsland(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~MusicIsland();

	[[nodiscard]] bool replacesTopBar(AudioMsgId::Type type) const;
	[[nodiscard]] rpl::producer<bool> shownChanges() const;
	void refresh();

protected:
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void contextMenuEvent(QContextMenuEvent *e) override;
	void enterEventHook(QEnterEvent *e) override;
	void leaveEventHook(QEvent *e) override;

private:
	enum class Part {
		None,
		Body,
		Cover,
		Previous,
		PlayPause,
		Next,
		Close,
		Seek,
		VolumeToggle,
		Volume,
		SaveProfile,
		LyricsButton,
		LyricsZone,
		Repeat,
		Order,
		Speed,
	};

	struct CoverData {
		QPixmap art;
		QPixmap blurred;
		QColor accent;
		QColor tone;
		bool hasArt = false;
	};

	// The second line of the collapsed island: the sung line or the performer.
	struct Caption {
		QString raw;
		Ui::Text::String text;
		bool lyric = false;
	};

	struct Layout {
		QRectF island;
		QRectF cover;
		QRectF previous;
		QRectF playPause;
		QRectF next;
		QRectF repeat;
		QRectF order;
		QRectF speed;
		QRectF close;
		QRectF titleZone;
		QRectF seek;
		QRectF volumeToggle;
		QRectF volume;
		QRectF saveProfile;
		QRectF lyricsButton;
		QRectF lyricsBox;
		QRectF equalizer;
		QRectF collapsedProgress;
		QPointF title;
		QPointF performer;
		int textWidth = 0;
		float64 timesTop = 0.;
		float64 radius = 0.;
	};

	static constexpr auto kOpeningRows = 4;

	// How far the parts are open: 0 is the pill, 1 the card, more is the swing of a spring.
	struct Opening {
		explicit Opening(float64 all) : width(all), height(all), content(all) {
			rows.fill(all);
		}

		float64 width = 0.;
		float64 height = 0.;
		float64 content = 0.; // the cover and the texts
		std::array<float64, kOpeningRows> rows; // controls, volume, seek bar, lyrics
	};

	struct Spring {
		float64 value = 0.;
		float64 speed = 0.;
		float64 target = 0.;
	};

	void setupPlayer();
	void setupSettings();

	void handleTrackChanged();
	void handleStateUpdate(const Media::Player::TrackState &state);
	void checkVisibility();
	void toggleShown(bool shown);
	[[nodiscard]] bool desiredExpanded() const;
	void updateExpanded();
	void updatePosition();
	void updateCursor();
	void updateHovered(QPoint point);
	void checkLiveAnimation();
	void pollHover();

	[[nodiscard]] float64 expandProgress() const;
	[[nodiscard]] float64 shownProgress() const;
	[[nodiscard]] Opening opening() const;
	[[nodiscard]] bool stepOpening(crl::time now);
	void resetOpening();
	void previewOpening();
	[[nodiscard]] QSizeF islandSize(
		const Opening &opening,
		float64 lyricsBox) const;
	// Inside of the place, in screen pixels.
	[[nodiscard]] QRectF islandRect(
		const Opening &opening,
		float64 lyricsBox) const;
	[[nodiscard]] Layout computeLayout(const Opening &opening) const;
	[[nodiscard]] Part partAt(QPoint point) const;
	[[nodiscard]] QPointF savedAnchor(QSize place) const;
	void saveAnchor(QPointF anchor, QSize place);
	// Keeps the grabbed point of the island at the given point of the place.
	[[nodiscard]] QPointF draggedAnchor(QPoint point, QSize place) const;
	void dragTo(QPoint global);
	// The place the island lives in: the main widget, or a screen when it is over all windows.
	[[nodiscard]] QRect area() const;
	void applyOnTop();
	void dropOverWindows(QPoint cursor);
	[[nodiscard]] float64 displayedProgress() const;
	[[nodiscard]] float64 seekProgressFor(QPoint point) const;
	[[nodiscard]] bool fitsInParent() const;
	[[nodiscard]] bool artMode() const;
	[[nodiscard]] float64 artProgress() const;
	[[nodiscard]] float64 coverProgress() const;
	[[nodiscard]] QColor tone() const;
	[[nodiscard]] QColor titleFg() const;
	[[nodiscard]] QColor subFg() const;
	[[nodiscard]] QColor iconFg() const;

	void loadCover();
	void buildCover(QImage source);
	void applyCover(CoverData cover, int generation);
	void startCoverFade();
	void changeTone();
	void refreshCaption(bool across = false);
	void loadCustomBackground();

	void activate(Part part, QPoint onPoint);
	void hintLockedPosition();
	void showTrackMessage();
	void saveToProfile();
	void toggleProfileMusic();
	[[nodiscard]] int profileMusicState() const;
	void applySongVolume(float64 volume);
	void toggleRepeat();
	void showOrderMenu();
	void showSpeedMenu();
	void applySpeed(float64 speed);
	void showMenuBelow(const QRectF &anchor);
	void watchMenu();
	[[nodiscard]] bool hasSpeedControl() const;
	[[nodiscard]] float64 currentSpeed() const;

	[[nodiscard]] bool canSaveToProfile() const;
	[[nodiscard]] float64 songVolume() const;
	[[nodiscard]] float64 volumeProgressFor(QPoint point) const;
	[[nodiscard]] const style::icon &volumeIcon() const;

	void paintShadow(QPainter &p, const Layout &layout) const;
	void paintBackground(QPainter &p, const Layout &layout);
	void paintWash(QPainter &p, const QRectF &rect, const CoverData &cover) const;
	void paintCoverArt(QPainter &p, const Layout &layout) const;
	void paintTexts(QPainter &p, const Layout &layout, float64 expand) const;
	void paintControls(QPainter &p, const Layout &layout, float64 opacity) const;
	void paintSeek(QPainter &p, const Layout &layout, float64 opacity) const;
	void paintVolume(QPainter &p, const Layout &layout, float64 opacity) const;
	void paintModes(QPainter &p, const Layout &layout, float64 opacity) const;
	void paintTimes(QPainter &p, const Layout &layout, float64 opacity) const;
	void paintLyrics(QPainter &p, const Layout &layout, float64 opacity) const;
	void paintFloatingLine(QPainter &p, const Layout &layout) const;
	void paintEqualizer(QPainter &p, const Layout &layout, float64 opacity) const;
	void paintCollapsedProgress(
		QPainter &p,
		const Layout &layout,
		float64 opacity) const;

	const not_null<Window::SessionController*> _controller;
	const QPointer<QWidget> _home;
	QRect _placedIn;
	// The island's place along the free space: 0 at the left or top edge, 1 at the other one.
	QPointF _anchor;
	const std::unique_ptr<Media::View::PlaybackProgress> _playback;

	AudioMsgId _songId;
	FullMsgId _contextId;
	Ui::Text::String _title;
	Ui::Text::String _performer;
	QString _titleRaw;
	QString _performerRaw;
	QString _playedText;
	QString _durationText;
	int64 _durationSeconds = 0;

	std::shared_ptr<Data::DocumentMedia> _mediaView;
	CoverData _cover;
	// The old looks stay on screen until the new ones have faded in.
	CoverData _coverBefore;
	bool _coverPending = false;
	Ui::Animations::Simple _coverFade;
	Ui::Text::String _titleBefore;
	Ui::Text::String _performerBefore;
	Ui::Animations::Simple _trackFade;
	Caption _caption;
	Caption _captionBefore;
	bool _captionAcross = false;
	Ui::Animations::Simple _captionFade;
	QColor _tone;
	QColor _toneBefore;
	Ui::Animations::Simple _toneFade;
	Ui::Animations::Simple _playFade;
	QPixmap _customBackground;
	int _coverGeneration = 0;
	rpl::lifetime _coverLifetime;

	Ui::Animations::Simple _shownAnimation;
	Ui::Animations::Basic _expandAnimation;
	std::array<Spring, 3 + kOpeningRows> _springs; // in the order of Opening
	float64 _openingTime = 0.;
	crl::time _openingStepped = 0;
	bool _openingMoves = false;
	int _openingStyle = 0;
	base::Timer _openingPreview;
	Ui::Animations::Basic _liveAnimation;
	crl::time _liveUpdatedAt = 0;
	QTimer _hoverPoll;

	rpl::event_stream<bool> _shownChanges;

	bool _shown = false;
	bool _expanded = false;
	bool _forceExpanded = false;
	bool _hovered = false;
	bool _playing = false;
	Media::Player::TrackState _trackState;

	Part _hoveredPart = Part::None;
	Part _pressedPart = Part::None;
	bool _down = false;
	bool _mouseGrabbed = false;
	QPoint _downGlobalPoint;
	bool _drag = false;
	QPoint _dragPoint;
	QPointF _grab; // the pressed point, in shares of the island's size
	bool _keepExpandedAfterSeek = false;

	White::Ui::Lyrics::Data _lyrics;
	bool _lyricsLoading = false;
	int _lyricsGeneration = 0;
	int _lyricsActive = -1;
	int _lyricsDirection = 0; // +1 forward, -1 after a seek backwards, 0 for another text
	White::Ui::Lyrics::Data _lyricsBefore; // the last track's lines while they fade out
	int _lyricsBeforeActive = -1;
	float64 _lyricsBeforeProgress = -1.;
	int64 _lyricsBeforePosition = 0;
	Ui::Animations::Simple _lyricsLeave;
	float64 _lyricsProgress = -1.;
	int64 _lyricsPositionMs = 0;
	Ui::Animations::Simple _lyricsFade;
	bool _lyricsBox = false;
	Ui::Animations::Simple _lyricsBoxFade;
	QPointer<LyricsWindow> _lyricsWindow;
	int64 _positionBaseMs = 0;
	std::shared_ptr<const White::Ui::Analysis::Result> _analysis;
	int _analysisGeneration = 0;
	bool _analysisStarted = false;
	bool _analysisWaiting = false;
	rpl::lifetime _analysisLifetime;

	void requestLyrics();
	void applyLyrics(White::Ui::Lyrics::Data data, int generation);
	void updateLyricsPosition();
	void pushLyricsToWindow();
	bool _lyricsAligned = false;
	void pushPlaybackToWindow();
	void resetAnalysis();
	void maybeStartAnalysis();
	void seekToMs(int64 ms);
	[[nodiscard]] int64 playbackPositionMs() const;
	[[nodiscard]] float64 lyricsPulse(int64 position) const;
	[[nodiscard]] bool lyricsPanelVisible(float64 expand) const;
	[[nodiscard]] float64 lyricsBoxProgress() const;
	void refreshLyricsBox();
	[[nodiscard]] bool hasLyrics() const;
	void openLyricsWindow();
	void ensureLyricsWindow();
	void alignLyrics();
	[[nodiscard]] QString floatingLineText() const;

	bool _seeking = false;
	bool _volumeDragging = false;
	float64 _seekProgress = 0.;
	float64 _volumeDragProgress = 0.;

	base::unique_qptr<Ui::PopupMenu> _menu;

	crl::time _marqueeStart = 0;
	crl::time _lockedHintAt = 0;

};

} // namespace AyuUi
