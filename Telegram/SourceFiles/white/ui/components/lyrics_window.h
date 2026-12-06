// This is the source code of Whitegram for Desktop.
//
// Copyright @Whitegram, 2026
#pragma once

#include "white/ui/components/lyrics_backdrop_gpu.h"
#include "white/ui/utils/lyrics_engine.h"
#include "white/ui/utils/lyrics_translate.h"
#include "white/ui/utils/track_analysis.h"
#include "white/ui/utils/weather_engine.h"
#include "base/timer.h"
#include "ui/effects/animations.h"
#include "ui/rp_widget.h"

#include <QtCore/QHash>
#include <QtCore/QPointer>

#include <array>
#include <deque>
#include <unordered_map>
#include <vector>

namespace WhiteUi {

[[nodiscard]] std::pair<QColor, QColor> CoverTones(const QImage &cover);

class LyricsWindow final : public Ui::RpWidget {
public:
	explicit LyricsWindow(not_null<QWidget*> parent);

	void setTrack(const QString &artist, const QString &title);
	void setCover(QPixmap art, QPixmap blurred, QColor accent);
	void setLyrics(const White::Ui::Lyrics::Data &data, bool loading);
	void setAnalysis(std::shared_ptr<const White::Ui::Analysis::Result> analysis);
	void setPlayback(
		std::int64_t positionMs,
		std::int64_t durationMs,
		bool playing,
		double speed);
	void setSeekCallback(Fn<void(std::int64_t)> callback);
	void setPositionCallback(Fn<std::int64_t()> callback);
	[[nodiscard]] std::int64_t lyricsOffset() const { return _lyricsOffset; }
	void setSaveCallbacks(Fn<int()> state, Fn<void()> toggle);

	void toggle(bool shown);
	[[nodiscard]] bool shown() const;

	// Scene cards the settings can pin or hide: id, names and group.
	struct WidgetInfo {
		int id = 0;
		const char *ru = nullptr;
		const char *en = nullptr;
		int group = 0;
	};
	[[nodiscard]] static const std::vector<WidgetInfo> &Widgets();

protected:
	void paintEvent(QPaintEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;
	void closeEvent(QCloseEvent *e) override;

private:
	enum class Control {
		None,
		Close,
		Previous,
		PlayPause,
		Next,
		Repeat,
		Order,
		Save,
		Seek,
		VolumeIcon,
		Volume,
		Line,
		PillPrevious,
		PillPlay,
		PillNext,
		Pill,
	};

	enum class ToastKind {
		Health,
		Music,
		Calm,
		Saved,
		Removed,
		Pills,
		Message,
		Weather,
		Clock,
		Focus,
		Photo,
		Recorder,
		Search,
		Map,
		Phone,
		Reminder,
	};

	enum class PillMode {
		Track,
		Timer,
		Alert,
	};

	struct PillButtons {
		QRectF previous;
		QRectF play;
		QRectF next;
	};

	enum class Theme {
		Default,
		Health,
		Love,
		Night,
		Rain,
		Fire,
		Sad,
		Dark,
		Gold,
		Calm,
	};

	enum class Widget {
		None,
		Pulse,
		Lines,
		Pills,
		Messages,
		Weather,
		Sleep,
		Radar,
		Clock,
		Friends,
		Battery,
		Paleness,
		Emblem,
		FaceId,
		Recorder,
		Ring,
		Spectrum,
		Rhythm,
		Rings,
		ScreenTime,
		Target,
		Block,
		Counter,
		Route,
		Infinity,
		StoppedClock,
		Alarm,
		Reminders,
		Geo,
		Compass,
		Search,
		MissedList,
		Phone,
		Steps,
		Dots,
		Stopwatch,
		Calendar,
		Wallet,
		Speed,
		Moon,
		Heat,
		Lock,
		Note,
	};

	struct LineLayout {
		double top = 0.;
		double height = 0.;
		std::vector<White::Ui::Lyrics::Word> words;
		std::vector<QRectF> boxes;
		std::vector<std::pair<int, int>> stickers;
		std::vector<int> fx;
		std::vector<int> numbers;
		std::vector<int> icons;
		QString translationHtml;
		double translationTop = 0.;
		double translationTextTop = 0.;
		QPixmap translation;
		QPixmap sharp;
		QPixmap blurred;
	};

	struct Geometry {
		double unit = 1.;
		bool wide = false;
		bool cards = false;
		QRectF close;
		QRectF pill;
		QRectF more;
		QRectF nowCard;
		QRectF playerCard;
		QRectF leftCard;
		QRectF rightCard;
		QRectF wideCard;
		QRectF lyrics;
		QRectF seek;
		QRectF previous;
		QRectF playPause;
		QRectF next;
		QRectF repeat;
		QRectF order;
		QRectF save;
		QRectF volumeIcon;
		QRectF volume;
	};

	struct Toast {
		ToastKind kind = ToastKind::Music;
		QString label;
		QString title;
		QString text;
		crl::time shownAt = 0;
	};

	struct Particle {
		double x = 0.;
		double y = 0.;
		double radius = 0.;
		double speed = 0.;
		double phase = 0.;
		double alpha = 0.;
	};

	[[nodiscard]] std::int64_t position() const;
	[[nodiscard]] int activeIndex(std::int64_t position) const;
	[[nodiscard]] bool interludeAt(std::int64_t position, double *progress, int *next) const;
	void paintInterlude(QPainter &p, double anchor);
	[[nodiscard]] QFont lyricFont() const;
	[[nodiscard]] double anchorY() const;
	[[nodiscard]] int lineAt(QPoint point) const;
	[[nodiscard]] Control controlAt(QPoint point) const;
	[[nodiscard]] QColor wordColor(const White::Ui::Lyrics::Word &word, double lit) const;
	[[nodiscard]] float pulse(std::int64_t position) const;
	[[nodiscard]] bool inChorus(std::int64_t position) const;
	[[nodiscard]] bool alarm() const;
	[[nodiscard]] QFont makeFont(double size, int weight = 400) const;
	[[nodiscard]] std::int64_t nextChorusStart(std::int64_t position) const;
	[[nodiscard]] QString chorusLine(std::int64_t start) const;
	void detectTheme();
	void paintStatusBar(QPainter &p);
	void paintGlyph(QPainter &p, Control control, const QRectF &rect, QColor color) const;

	void computeGeometry();
	void relayout();
	void ensureCache(int index);
	void tick(crl::time now);
	void tickHeart(double dt, std::int64_t position);
	void tickParticles(double dt, std::int64_t position);
	void showToast(ToastKind kind, QString label, QString title, QString text);
	void activate(Control control, QPoint point);
	void updateDrag(QPoint point);

	void paintFrame(QPainter &p);
	void paintContent(QPainter &p);
	void paintBackground(QPainter &p, std::int64_t position);
	[[nodiscard]] LyricsBackdropState backdropState(std::int64_t position) const;
	void createGpu();
	void syncGpu();
	void requestFrame();
	void paintParticles(QPainter &p, bool front);
	void paintGlass(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintPill(QPainter &p, std::int64_t position);
	void paintPillExpanded(QPainter &p, const QRectF &rect, std::int64_t position);
	[[nodiscard]] QRectF pillRect() const;
	[[nodiscard]] PillButtons pillButtons(const QRectF &rect) const;
	void paintWeatherChip(QPainter &p);
	void paintNowCard(QPainter &p, std::int64_t position);
	void buildCardArt();
	void paintCardContent(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintPlayerCard(QPainter &p, std::int64_t position);
	void paintWidget(QPainter &p, Widget kind, const QRectF &rect, std::int64_t position);
	void paintPulseWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintLinesWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintPillsWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintMessagesWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintWeatherWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintSleepWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintWidgetHeader(
		QPainter &p,
		const QRectF &rect,
		const QString &glyph,
		QColor glyphColor,
		const QString &title,
		const QString &corner) const;
	void paintGeneratedArt(QPainter &p, const QRectF &rect) const;
	void paintArt(QPainter &p, const QRectF &rect, double zoom, QPointF drift) const;
	void paintLyrics(QPainter &p, std::int64_t position);
	void paintToast(QPainter &p);
	void paintToastContent(QPainter &p, const QRectF &rect);
	[[nodiscard]] QPixmap snapshotWidget(Widget kind, const QRectF &rect, std::int64_t position);
	void paintActiveLine(
		QPainter &p,
		int index,
		QPointF origin,
		double emphasis,
		std::int64_t position);
	void paintBleedingWord(
		QPainter &p,
		const QString &text,
		QPointF baseline,
		double width,
		QColor color,
		double strength,
		double age,
		int seed) const;
	void paintIconButton(
		QPainter &p,
		const QRectF &rect,
		const style::icon &icon,
		Control control,
		QColor color) const;
	void paintStar(QPainter &p, const QRectF &rect, bool filled) const;
	void paintModeIcon(QPainter &p, Control control, const QRectF &rect, QColor color, bool one) const;
	void paintEqualizer(QPainter &p, const QRectF &rect, std::int64_t position) const;
	void loadCustomCover(const QString &path);
	void updateTone();
	void requestWeather(bool force);
	void requestTranslation();
	void prepareTransition();
	void prewarm();
	void requestBackdrop(bool sync);
	void scheduleHiddenLayout();
	void setLyricsOffset(std::int64_t offset, bool announce);
	void applyBackdrop(std::uint64_t key, QImage background, QImage frost, QImage glow, QImage light);
	[[nodiscard]] std::uint64_t backdropKey() const;
	[[nodiscard]] QString translationTarget() const;
	void renderTranslation(QPainter &p, const LineLayout &line, QPointF at, QColor color) const;
	void buildScenes();
	void updateScene(crl::time now, std::int64_t position);
	void paintSceneWidget(QPainter &p, bool left, const QRectF &rect, std::int64_t position);
	void paintSticker(QPainter &p, int sticker, QPointF anchor, double scale) const;
	void paintBloom(QPainter &p, const QString &text, QPointF baseline, QColor color, double strength, int seed) const;
	struct TextSprite {
		QPixmap pixmap;
		QPointF offset;
		int used = 0;
	};
	const TextSprite &textSprite(const QFont &font, QRgb rgb, const QString &text) const;
	void drawText(QPainter &p, QPointF baseline, const QString &text) const;
	void drawText(QPainter &p, const QRectF &rect, int flags, const QString &text) const;
	void paintRadarWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintClockWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintFriendsWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintBatteryWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintPalenessWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintEmblemWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintFaceWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintRecorderWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintRingWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintSpectrumWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	[[nodiscard]] int wordFx(const QString &normalized, int &number) const;
	bool paintFxWord(QPainter &p, int fx, const QString &text, QPointF baseline, const QRectF &box, double emphasis, double progress, double age, int seed) const;
	void paintFxOverlay(QPainter &p, int fx, int number, const QString &text, const QRectF &box, double age, double opacity, int seed) const;
	void paintWidgetFooter(QPainter &p, const QRectF &rect, const QString &title, const QString &subtitle, double size) const;
	void paintToggle(QPainter &p, const QRectF &rect, double on) const;
	void paintAvatar(QPainter &p, QPointF center, double radius, QColor color) const;
	[[nodiscard]] QString sceneTitle(const QString &fallback) const;
	void paintTargetWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintBlockWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintCounterWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintRouteWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintInfinityWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintStoppedClockWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintAlarmWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintRemindersWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintGeoWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintCompassWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintSearchWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintMissedListWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintPhoneWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintStepsWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintDotsWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintStopwatchWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintRhythmWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintRingsWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintScreenTimeWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintCalendarWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintWalletWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintSpeedWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintMoonWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintHeatWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintLockWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void paintNoteWidget(QPainter &p, const QRectF &rect, std::int64_t position);
	void applyStyle();
	[[nodiscard]] double sceneProgress(std::int64_t position, std::int64_t span) const;
	[[nodiscard]] QString sceneWord() const;
	[[nodiscard]] int pillsTaken(std::int64_t position) const;

	White::Ui::Lyrics::Data _data;
	std::shared_ptr<const White::Ui::Analysis::Result> _analysis;
	QString _artist;
	QString _title;
	QPixmap _art;
	QPixmap _blurred;
	QColor _accent;
	QColor _tone;
	QColor _toneSecond;
	bool _toneMono = false;
	bool _loading = false;
	double _interlude = 0.;
	double _interludeProgress = 0.;
	int _interludeNext = -1;

	Geometry _geometry;
	std::vector<LineLayout> _lines;
	std::vector<double> _emphasis;
	QFont _font;
	double _rowHeight = 0.;
	double _ascent = 0.;
	QSize _layoutSize;
	double _contentHeight = 0.;
	QPixmap _frost;
	QImage _frostImage;
	QImage _customBlurred;
	QPixmap _customCover;
	std::vector<float> _eqLevels;
	QPixmap _backgroundCache;
	QPixmap _glowCache;
	QPixmap _lightCache;
	std::vector<std::pair<QRectF, QPixmap>> _glassCache;
	// The video card draws the background layers; the transparent overlay above them carries everything painted.
	std::unique_ptr<LyricsBackdrop> _gpu;
	QPointer<Ui::RpWidget> _gpuOverlay;
	bool _gpuActive = false;

	std::int64_t _basePosition = 0;
	Fn<std::int64_t()> _positionCallback;
	double _moodEnergy = 0.;
	double _moodRain = 0.;
	double _moodDark = 0.;
	crl::time _baseAt = 0;
	std::int64_t _duration = 0;
	bool _playing = false;
	double _speed = 1.;

	double _scroll = 0.;
	double _velocity = 0.;
	double _manualOffset = 0.;
	crl::time _manualUntil = 0;
	crl::time _lastTick = 0;
	crl::time _statsAt = 0;
	crl::time _paintTime = 0;
	int _paintFrames = 0;
	double _avgPaint = 0.;
	bool _lowQuality = false;
	// Second step down for machines that stay slow in the low mode.
	bool _minimalQuality = false;
	crl::time _lowQualityAt = 0;
	crl::time _lowQualityHold = 8000;
	crl::time _nextFrameAt = 0;
	base::Timer _frameTimer;
	std::array<double, 5> _sectionTime = {};
	// Counters of one "Karaoke:" log interval.
	struct FrameStats {
		crl::time lastPaintAt = 0;
		double maxPaint = 0.;
		crl::time maxGap = 0;
		int slowGaps = 0;
		double tick = 0.;
		double maxTick = 0.;
		int ticks = 0;
		crl::time maxTickGap = 0;
		double flush = 0.;
		double maxFlush = 0.;
		int flushes = 0;
		double rebuild = 0.;
		int rebuilds = 0;
		int lowFrames = 0;
		int lightFrames = 0;
		int tintFrames = 0;
		int glowFrames = 0;
	};
	mutable FrameStats _stats;
	QPixmap _cardArt;
	QImage _cardFrame;
	QPixmap _cardMask;
	int _active = -1;
	int _hoveredLine = -1;
	Control _hovered = Control::None;
	Control _pressed = Control::None;
	double _dragValue = -1.;

	double _heart = 74.;
	int _heartMin = 0;
	int _heartMax = 0;
	std::vector<float> _ecg;
	int _ecgHead = 0;
	double _ecgClock = 0.;
	std::int64_t _lastBeatMs = -1;
	std::deque<std::pair<crl::time, int>> _heartHistory;
	std::deque<crl::time> _kicks;
	double _pulseAverage = 0.;
	float _lastPulse = 0.f;
	crl::time _lastKickAt = 0;
	double _baselinePhase = 0.;
	crl::time _syntheticBeatAt = 0;
	std::vector<float> _ecgPattern;
	int _ecgPatternAt = -1;
	double _redBoost = 0.;
	double _pillWidth = 0.;
	double _pillExpand = 0.;
	double _pillVelocity = 0.;
	bool _pillHovered = false;
	PillMode _pillMode = PillMode::Track;

	std::vector<Particle> _particles;
	bool _wasChorus = false;
	bool _wasAlarm = false;
	Toast _toast;
	QPixmap _toastCache;
	QPixmap _transitionSharp;
	QPixmap _transitionBlur;
	crl::time _toastCacheAt = 0;
	std::array<QPixmap, 4> _snapshots;
	crl::time _snapshotsAt = -1;
	std::array<QImage, 2> _widgetFrames;
	mutable std::unordered_map<int, QFont> _fontCache;
	mutable std::unordered_map<std::uint64_t, QPixmap> _blooms;
	mutable QHash<QString, TextSprite> _textSprites;
	mutable int _textFrame = 0;
	std::uint64_t _backdropKey = 0;
	std::uint64_t _backdropPending = 0;
	double _paintCpu = 0.;
	bool _everShown = false;
	QPointer<QWidget> _home;
	std::int64_t _lyricsOffset = 0;
	bool _hiddenLayoutScheduled = false;
	std::array<crl::time, 2> _widgetFrameAt = {};
	std::array<Widget, 2> _widgetFrameKind = { Widget::None, Widget::None };
	crl::time _widgetRefreshFrame = 0;
	crl::time _themeToastAt = 0;
	crl::time _alarmToastAt = 0;
	int _lastPillsTaken = -1;
	std::vector<int> _lineCategory;
	std::vector<int> _lineMoods;
	std::vector<int> _categoryCounts;
	int _sceneCategory = 0;
	int _sceneLine = -1;
	std::int64_t _sceneStartMs = 0;
	crl::time _sceneSwitchAt = 0;
	Widget _prevLeftWidget = Widget::None;
	Widget _prevRightWidget = Widget::None;
	std::uint32_t _sceneToasts = 0;
	bool _bluePalette = false;
	bool _purplePalette = false;
	QString _sceneStatus;
	double _listenedSeconds = 0.;
	White::Ui::Weather::Data _weather;
	crl::time _weatherAt = 0;
	bool _weatherLoading = false;
	crl::time _weatherRequestedAt = 0;
	int _rotationStep = 0;
	int _rotationLine = -2;
	crl::time _rotationAt = 0;
	bool _hasPills = false;
	White::Ui::Lyrics::Translation _translation;
	int _translationGeneration = 0;
	QFont _translationFont;
	double _translationChip = 0.;
	int _weatherGeneration = 0;
	double _energySmooth = 0.;
	Theme _theme = Theme::Default;
	Widget _leftWidget = Widget::Pulse;
	Widget _rightWidget = Widget::Sleep;
	Widget _wideWidget = Widget::Lines;

	Fn<void(std::int64_t)> _seek;
	Fn<int()> _profileState;
	Fn<void()> _toggleProfile;
	bool _shown = false;
	Ui::Animations::Simple _showAnimation;
	Ui::Animations::Basic _animation;
};

} // namespace AyuUi
