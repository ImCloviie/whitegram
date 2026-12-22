// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/chess_edit_box.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_location.h"
#include "core/file_utilities.h"
#include "lang_auto.h"
#include "media/audio/media_audio_ffmpeg_loader.h"
#include "media/audio/media_audio_track.h"
#include "media/player/media_player_instance.h"
#include "settings/settings_common.h"
#include "ui/effects/animations.h"
#include "ui/layers/box_content.h"
#include "ui/layers/show.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/painter.h"
#include "ui/vertical_list.h"
#include "white/features/chat_replay/chat_replay_export.h"
#include "white/features/mini_games/mini_games_api.h"
#include "white/ui/utils/track_analysis.h"

#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QFileInfo>
#include <QtGui/QKeyEvent>

#include <al.h>

namespace WhiteFeatures::MiniGames::Chess {
namespace {

constexpr auto kVideoWidth = 1080;
constexpr auto kVideoHeight = 1440;
constexpr auto kPreviewHeight = 440;
constexpr auto kPreviewLeast = 260;
// The title, the slider, the switches and the buttons of the box.
constexpr auto kAroundPreview = 320;
constexpr auto kFps = 60;
constexpr auto kLongest = 60000.;
constexpr auto kSeekStep = crl::time(2000);
constexpr auto kSearches = 4;
constexpr auto kMusicSeconds = 15 * 60;
constexpr auto kMusicRate = 48000.;

using Error = Media::AudioPlayerLoader::ReadError;

// Both channels of a song, up to its first fifteen minutes.
[[nodiscard]] EditSound DecodeSong(const Core::FileLocation &file) {
	auto loader = Media::FFMpegLoader(file, QByteArray(), bytes::vector());
	if (!loader.open(0)) {
		return {};
	}
	const auto rate = loader.samplesFrequency();
	const auto format = loader.format();
	const auto stereo = (format == AL_FORMAT_STEREO16)
		|| (format == AL_FORMAT_STEREO8);
	const auto wide = (format == AL_FORMAT_STEREO16)
		|| (format == AL_FORMAT_MONO16);
	if (rate <= 0) {
		return {};
	}
	// AAC takes no studio rates: several samples become one.
	const auto factor = std::max(int(std::lround(rate / kMusicRate)), 1);
	const auto channels = stereo ? 2 : 1;
	auto result = EditSound{ .rate = rate / factor };
	const auto limit = std::size_t(result.rate) * kMusicSeconds * 2;
	auto sums = std::array{ 0, 0 };
	auto index = 0;
	const auto push = [&](int value) {
		sums[index % channels] += value;
		if (++index == factor * channels) {
			const auto left = sums[0] / factor;
			const auto right = stereo ? (sums[1] / factor) : left;
			result.samples.push_back(int16(left));
			result.samples.push_back(int16(right));
			sums = {};
			index = 0;
		}
	};
	while (result.samples.size() < limit) {
		const auto read = loader.readMore();
		if (const auto error = std::get_if<Error>(&read)) {
			if (*error == Error::Retry) {
				continue;
			}
			break;
		}
		const auto part = std::get<bytes::const_span>(read);
		if (wide) {
			const auto data = reinterpret_cast<const int16*>(part.data());
			const auto count = part.size() / sizeof(int16);
			for (auto i = std::size_t(0); i != count; ++i) {
				push(data[i]);
			}
		} else {
			for (const auto value : part) {
				push((int(uchar(value)) - 128) * 256);
			}
		}
	}
	return result;
}

[[nodiscard]] std::shared_ptr<const EditMusic> LoadSong(
		const QString &path) {
	const auto file = Core::FileLocation(path);
	auto result = std::make_shared<EditMusic>();
	result->sound = DecodeSong(file);
	if (result->sound.samples.empty()) {
		return nullptr;
	}
	const auto found = White::Ui::Analysis::Analyze(file, {}, {});
	if (found.ok) {
		result->beats = found.beats;
		result->bpm = found.bpm;
		if (!found.chorus.empty()) {
			result->chorus = found.chorus.front().startMs;
		}
	}
	return result;
}

// The sound from this moment on, as a file for the player of tracks.
[[nodiscard]] bytes::vector WavFrom(const EditSound &sound, crl::time now) {
	const auto skip = std::size_t(now * sound.rate / 1000) * 2;
	const auto total = sound.samples.size();
	const auto from = std::min(skip, total);
	const auto size = uint32((total - from) * sizeof(int16));
	auto result = bytes::vector();
	result.reserve(size + 44);
	const auto add = [&](const void *data, std::size_t length) {
		const auto begin = static_cast<const bytes::type*>(data);
		result.insert(result.end(), begin, begin + length);
	};
	const auto number = [&](auto value) { add(&value, sizeof(value)); };
	add("RIFF", 4);
	number(uint32(size + 36));
	add("WAVEfmt ", 8);
	number(uint32(16));
	number(uint16(1));
	number(uint16(2));
	number(uint32(sound.rate));
	number(uint32(sound.rate * 4));
	number(uint16(4));
	number(uint16(16));
	add("data", 4);
	number(size);
	add(sound.samples.data() + from, size);
	return result;
}

class EditBox final : public Ui::BoxContent {
public:
	EditBox(QWidget*, EditGame game);
	~EditBox();

protected:
	void prepare() override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	struct Export {
		std::atomic<bool> cancelled = false;
		int percent = -1;
	};
	// What is ready to be shown and saved.
	struct Film {
		std::shared_ptr<const EditPainter> painter;
		EditSound sound;
	};

	void setupPreview(not_null<Ui::VerticalLayout*> content);
	void setupSlider(not_null<Ui::VerticalLayout*> content);
	void setupToggles(not_null<Ui::VerticalLayout*> content);
	void search();
	void applyLine(int index, Line line);
	void build();
	void applyFilm(std::shared_ptr<const Film> film);
	void chooseSong();
	void applySong(const QString &name, std::shared_ptr<const EditMusic> song);
	void refreshButtons();
	[[nodiscard]] QString summary() const;
	[[nodiscard]] crl::time duration() const;
	void play(crl::time from);
	void pause();
	void toggle();
	void seek(crl::time now);
	void tick();
	void chooseFile();
	void startExport(const QString &path);
	void showProgress(int percent);
	void finishExport(const ChatReplay::Encoded &result);
	void paintPreview();

	const EditGame _game;
	const EditFigures _figures;
	std::vector<std::optional<Line>> _lines;
	std::shared_ptr<std::atomic<bool>> _stop;
	std::vector<Mark> _marks;
	std::shared_ptr<const Film> _film;
	std::shared_ptr<const EditMusic> _song;
	QString _songName;
	bool _loadingSong = false;
	bool _bright = false;
	// Grows with every build, the late ones are dropped.
	int _build = 0;
	std::shared_ptr<Export> _export;
	std::unique_ptr<Media::Audio::Track> _track;
	Ui::RpWidget *_preview = nullptr;
	Ui::MediaSlider *_slider = nullptr;
	Ui::Animations::Basic _animation;
	rpl::variable<QString> _status;
	rpl::event_stream<bool> _songToggles;
	QImage _frame;
	crl::time _now = 0;
	crl::time _started = 0;
	bool _playing = false;
	bool _resume = false;

};

EditBox::EditBox(QWidget*, EditGame game)
: _game(std::move(game))
, _figures(PaintEditFigures())
, _lines(_game.lines)
, _stop(std::make_shared<std::atomic<bool>>(false)) {
	_lines.resize(_game.record.positions.size());
	_animation.init([=] { tick(); });
}

EditBox::~EditBox() {
	_stop->store(true);
	if (_export) {
		_export->cancelled = true;
	}
}

void EditBox::prepare() {
	setTitle(rpl::single(Tr("Эдит из партии", "Edit of the game")));

	auto owned = object_ptr<Ui::VerticalLayout>(this);
	const auto content = owned.data();
	setupPreview(content);
	setupSlider(content);
	content->add(
		object_ptr<Ui::FlatLabel>(
			content,
			_status.value(),
			st::boxDividerLabel),
		st::boxRowPadding);
	setupToggles(content);
	setInnerWidget(std::move(owned));
	Core::App().passcodeLockChanges(
	) | rpl::filter(rpl::mappers::_1) | rpl::on_next([=] {
		pause();
	}, lifetime());
	setDimensionsToContent(st::boxWideWidth, content);
	refreshButtons();
	search();
}

void EditBox::setupPreview(not_null<Ui::VerticalLayout*> content) {
	const auto holder = content->add(object_ptr<Ui::RpWidget>(content));
	const auto button = Ui::CreateChild<Ui::AbstractButton>(holder);
	_preview = button;
	button->setClickedCallback([=] { toggle(); });
	button->paintRequest() | rpl::on_next([=] {
		paintPreview();
	}, button->lifetime());
	const auto room = getDelegate()->outerContainer()->height()
		- style::ConvertScale(kAroundPreview);
	const auto height = std::clamp(
		room,
		style::ConvertScale(kPreviewLeast),
		style::ConvertScale(kPreviewHeight));
	holder->widthValue() | rpl::on_next([=](int width) {
		const auto skip = st::boxRowPadding.left();
		const auto wide = height * kVideoWidth / kVideoHeight;
		const auto inner = std::min(width - 2 * skip, wide);
		const auto tall = inner * kVideoHeight / kVideoWidth;
		button->setGeometry((width - inner) / 2, 0, inner, tall);
		holder->resize(width, tall + skip / 2);
	}, holder->lifetime());
}

void EditBox::setupSlider(not_null<Ui::VerticalLayout*> content) {
	const auto height = st::defaultContinuousSlider.seekSize.height();
	const auto row = content->add(object_ptr<Ui::RpWidget>(content));
	row->resize(st::boxWideWidth, height + st::boxRowPadding.left() / 2);
	_slider = Ui::CreateChild<Ui::MediaSlider>(
		row,
		st::defaultContinuousSlider);
	_slider->setChangeProgressCallback([=](float64 value) {
		_resume = std::exchange(_playing, false) || _resume;
		_track = nullptr;
		seek(crl::time(value * duration()));
	});
	_slider->setChangeFinishedCallback([=](float64 value) {
		seek(crl::time(value * duration()));
		if (std::exchange(_resume, false)) {
			play(_now);
		}
	});
	row->widthValue() | rpl::on_next([=](int width) {
		const auto skip = st::boxRowPadding.left();
		_slider->setGeometry(skip, 0, width - 2 * skip, height);
	}, row->lifetime());
}

void EditBox::setupToggles(not_null<Ui::VerticalLayout*> content) {
	Ui::AddSkip(content);
	Settings::AddButtonWithIcon(
		content,
		rpl::single(Tr("Светлая доска", "Light board")),
		st::settingsButtonNoIcon
	)->toggleOn(rpl::single(_bright))->toggledChanges(
	) | rpl::on_next([=](bool toggled) {
		_bright = toggled;
		build();
	}, content->lifetime());
	Settings::AddButtonWithIcon(
		content,
		rpl::single(Tr("Своя музыка из файла", "Own music from a file")),
		st::settingsButtonNoIcon
	)->toggleOn(_songToggles.events_starting_with(false))->toggledChanges(
	) | rpl::on_next([=](bool toggled) {
		if (toggled && !_song && !_loadingSong) {
			chooseSong();
		} else if (!toggled && (_song || _loadingSong)) {
			applySong(QString(), nullptr);
		}
	}, content->lifetime());
	Ui::AddSkip(content);
}

void EditBox::search() {
	auto tasks = std::make_shared<std::vector<int>>();
	for (auto i = 0; i != int(_lines.size()); ++i) {
		if (!_lines[i]) {
			tasks->push_back(i);
		}
	}
	if (tasks->empty()) {
		_marks = MarksOf(_game.record, _lines
			| ranges::views::transform([](const auto &line) { return *line; })
			| ranges::to_vector);
		build();
		return;
	}
	_status = Tr("Разбираю партию…", "Reviewing the game…");
	const auto next = std::make_shared<std::atomic<int>>(0);
	const auto positions = std::make_shared<std::vector<Position>>(
		_game.record.positions);
	const auto weak = QPointer<EditBox>(this);
	const auto count = std::min(kSearches, int(tasks->size()));
	for (auto i = 0; i != count; ++i) {
		crl::async([=, stop = _stop] {
			auto limits = Limits();
			limits.stop = stop.get();
			while (true) {
				const auto task = next->fetch_add(1);
				if (task >= int(tasks->size())) {
					return;
				}
				const auto index = (*tasks)[task];
				const auto line = Search((*positions)[index], limits);
				if (stop->load()) {
					return;
				}
				crl::on_main(weak, [=] { weak->applyLine(index, line); });
			}
		});
	}
}

void EditBox::applyLine(int index, Line line) {
	_lines[index] = line;
	const auto total = int(_lines.size());
	const auto done = int(ranges::count_if(_lines, [](const auto &line) {
		return line.has_value();
	}));
	if (done == total) {
		search();
		return;
	}
	const auto text = Tr("Разбираю партию…", "Reviewing the game…");
	_status = text + ' ' + QString::number(done * 100 / total) + '%';
}

void EditBox::build() {
	if (_marks.empty() || _loadingSong) {
		return;
	}
	pause();
	const auto id = ++_build;
	_film = nullptr;
	_status = Tr("Собираю эдит…", "Making the edit…");
	refreshButtons();
	const auto weak = QPointer<EditBox>(this);
	const auto &record = _game.record;
	const auto finish = (_game.ending != Ending::Mate)
		? Finish::Quiet
		: _bright
		? Finish::Blast
		: Finish::Sky;
	auto beats = _song ? MusicBeats(*_song, 0) : OwnBeats(_bright);
	const auto limit = kLongest / beats.period();
	const auto plan = PlanEdit(record, _marks, finish, limit);
	const auto from = _song ? MusicStart(*_song, plan.drop) : int64_t(0);
	if (_song) {
		beats = MusicBeats(*_song, from);
	}
	const auto hero = plan.hero;
	const auto &before = record.positions[hero];
	const auto name = NameOf(
		FeatOf(record, _marks, hero),
		before.at(record.moves[hero].from).piece);
	const auto look = EditLook{
		.bright = _bright,
		.flipped = _game.flipped,
		.ending = _game.ending,
		.winner = _game.winner,
		.title = _game.title,
		.score = _game.score,
		.feat = Tr(name.ru.c_str(), name.en.c_str()),
		.font = st::normalFont->f.family(),
	};
	crl::async([=, marks = _marks, song = _song, figures = _figures] {
		auto film = std::make_shared<Film>();
		film->painter = std::make_shared<const EditPainter>(
			MakeEditAssets(figures, look.bright),
			record,
			marks,
			plan,
			beats,
			look);
		const auto length = float64(film->painter->duration());
		film->sound = song
			? CutMusic(*song, from, length)
			: ComposeEdit(plan, look.bright);
		crl::on_main(weak, [=] {
			if (weak->_build == id) {
				weak->applyFilm(film);
			}
		});
	});
}

void EditBox::applyFilm(std::shared_ptr<const Film> film) {
	_film = std::move(film);
	_now = 0;
	_status = summary();
	refreshButtons();
	play(0);
}

void EditBox::chooseSong() {
	const auto weak = QPointer<EditBox>(this);
	const auto reset = crl::guard(this, [=] { _songToggles.fire(false); });
	FileDialog::GetOpenPath(
		this,
		Tr("Музыка для эдита", "Music for the edit"),
		u"Audio (*.mp3 *.m4a *.aac *.ogg *.opus *.flac *.wav);;"_q
			+ FileDialog::AllFilesFilter(),
		crl::guard(this, [=](FileDialog::OpenResult &&result) {
			if (result.paths.isEmpty() || _export) {
				reset();
				return;
			}
			pause();
			const auto id = ++_build;
			_film = nullptr;
			_loadingSong = true;
			_status = Tr("Ищу ритм в музыке…", "Looking for the beat…");
			refreshButtons();
			const auto path = result.paths.front();
			crl::async([=] {
				const auto song = LoadSong(path);
				crl::on_main(weak, [=] {
					if (weak->_build != id) {
						return;
					} else if (!song) {
						weak->showToast(Tr(
							"Не удалось прочитать этот файл.",
							"Could not read this file."));
						reset();
						return;
					}
					weak->applySong(QFileInfo(path).fileName(), song);
				});
			});
		}),
		reset);
}

void EditBox::applySong(
		const QString &name,
		std::shared_ptr<const EditMusic> song) {
	_loadingSong = false;
	_songName = name;
	_song = std::move(song);
	build();
}

QString EditBox::summary() const {
	const auto seconds = int((duration() + 500) / 1000);
	auto result = Tr("%1:%2 · MP4, %3 кадров/с", "%1:%2 · MP4, %3 fps")
		.arg(seconds / 60)
		.arg(seconds % 60, 2, 10, QChar('0'))
		.arg(kFps);
	if (!_songName.isEmpty()) {
		result += u" · "_q + _songName;
	}
	return result;
}

crl::time EditBox::duration() const {
	return _film ? _film->painter->duration() : crl::time(0);
}

void EditBox::refreshButtons() {
	// A stray click or key must not throw a half written video away.
	setCloseByOutsideClick(!_export);
	setCloseByEscape(!_export);
	clearButtons();
	if (_export) {
		addButton(tr::lng_cancel(), [=] {
			if (_export) {
				_export->cancelled = true;
			}
		});
		return;
	}
	if (_film) {
		addButton(
			rpl::single(Tr("Сохранить видео", "Save video")),
			[=] { chooseFile(); });
	}
	addButton(tr::lng_close(), [=] { closeBox(); });
}

void EditBox::play(crl::time from) {
	if (!_film || _export || Core::App().passcodeLocked()) {
		return;
	}
	_now = (from < duration()) ? from : 0;
	_started = crl::now() - _now;
	_playing = true;
	const auto volume = Core::App().settings().songVolume();
	if (volume > 0.) {
		// Two songs at once would be a mess.
		Media::Player::instance()->pause(AudioMsgId::Type::Song);
		_track = Media::Audio::Current().createTrack();
		_track->fillFromData(WavFrom(_film->sound, _now));
		_track->playOnce(volume);
		_started = crl::now() - _now;
	}
	_animation.start();
	_preview->update();
}

void EditBox::pause() {
	_playing = false;
	_track = nullptr;
	_animation.stop();
	_preview->update();
}

void EditBox::toggle() {
	if (_playing) {
		pause();
	} else {
		play(_now);
	}
}

void EditBox::seek(crl::time now) {
	_now = std::clamp(now, crl::time(0), duration());
	_preview->update();
}

void EditBox::tick() {
	if (!_playing || !_film) {
		return;
	}
	_now = crl::now() - _started;
	if (_now >= duration()) {
		_now = duration();
		pause();
	}
	_slider->setValue(float64(_now) / std::max(duration(), crl::time(1)));
	_preview->update();
}

void EditBox::chooseFile() {
	if (_export || !_film) {
		return;
	}
	pause();
	FileDialog::GetWritePath(
		this,
		Tr("Сохранить видео", "Save video"),
		u"MP4 (*.mp4)"_q,
		filedialogDefaultName(u"whitegram_chess"_q, u".mp4"_q),
		crl::guard(this, [=](QString &&path) { startExport(path); }));
}

// The file is written only where the user chose, nothing leaves the device.
void EditBox::startExport(const QString &path) {
	if (_export || !_film || path.isEmpty()) {
		return;
	}
	pause();
	const auto state = std::make_shared<Export>();
	_export = state;
	refreshButtons();
	showProgress(0);

	const auto weak = QPointer<EditBox>(this);
	const auto progress = [=](float value) {
		const auto percent = int(value * 100);
		if (percent != state->percent) {
			state->percent = percent;
			crl::on_main(weak, [=] { weak->showProgress(percent); });
		}
		return !state->cancelled.load();
	};
	crl::async([=, film = _film] {
		const auto size = QSize(kVideoWidth, kVideoHeight);
		auto frames = EditFrames(film->painter, size, kFps);
		const auto result = ChatReplay::Encode({
			.path = path,
			.size = size,
			.fps = kFps,
			.duration = film->painter->duration(),
			.paint = [&](QImage &frame, crl::time) { frames.next(frame); },
			.progress = progress,
			.sound = film->sound.samples,
			.soundRate = film->sound.rate,
		});
		crl::on_main(weak, [=] { weak->finishExport(result); });
	});
}

void EditBox::showProgress(int percent) {
	const auto text = Tr("Сохраняю видео…", "Saving the video…");
	_status = text + ' ' + QString::number(percent) + '%';
}

void EditBox::finishExport(const ChatReplay::Encoded &result) {
	_export = nullptr;
	_status = _film
		? summary()
		: Tr("Собираю эдит…", "Making the edit…");
	refreshButtons();
	if (result.done) {
		showToast(Tr("Видео сохранено.", "Video saved."));
	} else if (!result.cancelled) {
		const auto text = Tr(
			"Не удалось сохранить видео: %1",
			"Could not save the video: %1");
		showToast(text.arg(result.error));
	}
}

void EditBox::paintPreview() {
	auto p = QPainter(_preview);
	auto hq = PainterHighQualityEnabler(p);
	const auto rect = _preview->rect();
	const auto radius = st::boxRadius;
	auto path = QPainterPath();
	path.addRoundedRect(rect, radius, radius);
	p.setClipPath(path);
	if (!_film) {
		p.fillRect(rect, QColor(0x12, 0x12, 0x16));
		return;
	}
	const auto size = _preview->size() * style::DevicePixelRatio();
	if (_frame.size() != size) {
		_frame = QImage(size, QImage::Format_ARGB32_Premultiplied);
	}
	const auto last = duration() - 1;
	_film->painter->paint(_frame, std::min(_now, last));
	p.drawImage(rect, _frame);
	if (_playing || _resume || _export) {
		return;
	}
	const auto center = QRectF(rect).center();
	const auto unit = rect.width() / 40.;
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0, 130));
	p.drawEllipse(center, 4. * unit, 4. * unit);
	p.setBrush(Qt::white);
	p.drawPolygon(QPolygonF({
		center + QPointF(-1.2 * unit, -2. * unit),
		center + QPointF(2. * unit, 0.),
		center + QPointF(-1.2 * unit, 2. * unit),
	}));
}

void EditBox::keyPressEvent(QKeyEvent *e) {
	const auto move = [&](crl::time by) {
		const auto playing = _playing;
		seek(_now + by);
		if (playing) {
			play(_now);
		}
	};
	switch (e->key()) {
	case Qt::Key_Space: toggle(); return;
	case Qt::Key_Left: move(-kSeekStep); return;
	case Qt::Key_Right: move(kSeekStep); return;
	}
	BoxContent::keyPressEvent(e);
}

} // namespace

void ShowEdit(std::shared_ptr<Ui::Show> show, EditGame game) {
	if (!game.record.moves.empty()) {
		show->showBox(Box<EditBox>(std::move(game)));
	}
}

} // namespace WhiteFeatures::MiniGames::Chess
