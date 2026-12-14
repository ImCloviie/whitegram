//! The installer window: plain Win32 with standard controls (so Tab, Space,
//! Enter and screen readers work) that are fully custom-drawn. Dark, two
//! columns: the brand panel on the left, the form on the right.

use std::ffi::c_void;
use std::path::{Path, PathBuf};
use std::ptr::{null, null_mut};
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};

use windows_sys::core::GUID;
use windows_sys::Win32::Foundation::{FILETIME, HWND, LPARAM, LRESULT, RECT, SIZE, WPARAM};
use windows_sys::Win32::Globalization::GetUserDefaultUILanguage;
use windows_sys::Win32::Graphics::Dwm::{DwmFlush, DwmSetWindowAttribute};
use windows_sys::Win32::Graphics::Gdi::*;
use windows_sys::Win32::Graphics::GdiPlus::{
	FillModeAlternate, GdipAddPathArc, GdipClosePathFigure, GdipCreateBitmapFromHBITMAP, GdipCreateFromHDC,
	GdipCreatePath, GdipCreatePen1, GdipCreateSolidFill, GdipDeleteBrush, GdipDeleteGraphics,
	GdipDeletePath, GdipDeletePen, GdipDisposeImage, GdipDrawLine, GdipDrawPath, GdipFillPath,
	GdipSaveImageToFile, GdipSetPenEndCap, GdipSetPenStartCap, GdipSetPixelOffsetMode,
	GdipSetSmoothingMode, GdiplusShutdown, GdiplusStartup, GdiplusStartupInput, GpBrush, GpGraphics,
	GpImage, GpPath, LineCapRound, PixelOffsetModeHalf, SmoothingModeAntiAlias, UnitPixel,
};
use windows_sys::Win32::Storage::Xps::PrintWindow;
use windows_sys::Win32::System::LibraryLoader::GetModuleHandleW;
use windows_sys::Win32::System::SystemInformation::GetSystemTimeAsFileTime;
use windows_sys::Win32::System::Threading::{GetCurrentProcess, GetProcessTimes, Sleep};
use windows_sys::Win32::UI::Controls::{
	BST_CHECKED, BST_HOT, EM_SETREADONLY, CDDS_PREERASE, CDDS_PREPAINT, CDRF_SKIPDEFAULT,
	NMCUSTOMDRAW, NM_CUSTOMDRAW,
};
use windows_sys::Win32::UI::HiDpi::GetDpiForWindow;
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{EnableWindow, IsWindowEnabled, SetFocus, VK_TAB};
use windows_sys::Win32::UI::WindowsAndMessaging::*;

use windows_sys::Win32::Foundation::POINT;
use windows_sys::Win32::System::SystemInformation::GetTickCount;

use crate::eye::{self, Look};
use crate::feed::{self, Release};
use crate::install::{self, Options};
use crate::job::{self, Fail, Job, Stage};
use crate::migrate::{self, Source, Stop, Verdict};
use crate::net::{self, Progress};
use crate::util::{backslashes, from_wide, same_path, wide, wide_path};
use crate::{shell, Args};

// The violet of the client's eye background (eye_violet.cpp: kLilac,
// kBright, kWhite) on a near-black window.
const BG: u32 = 0x0B0D12;
const PANEL: u32 = 0x10121A;
const FIELD: u32 = 0x151821;
const BORDER: u32 = 0x2A2E3C;
const HOVER: u32 = 0x1C2030;
const TEXT: u32 = 0xECEAF4;
const DIM: u32 = 0x8A8EA2;
const ACCENT: u32 = 0x9669E1;
const ACCENT_HOT: u32 = 0xA57DEB;
const ACCENT_DOWN: u32 = 0x8357D0;
const BRIGHT: u32 = 0xC8A8FF;
const WHITE: u32 = 0xF4F0FF;
const RED: u32 = 0xFF6B7A;
const CLOSE_HOT: u32 = 0xD9434E;
const CLOSE_DOWN: u32 = 0xB5323D;

// Logical pixels at 96 dpi.
const WIDTH: i32 = 780;
const HEIGHT: i32 = 490;
const LEFT: i32 = 270;
const COLUMN: i32 = 302;
const COLUMN_WIDTH: i32 = 446;
/// The rows of the main button / progress bar and of the message under it.
const ACTION_TOP: i32 = 390;
const NOTE_TOP: i32 = 444;

const ID_INSTALL: i32 = 1; // IDOK, so Enter presses it.
const ID_PATH: i32 = 100;
const ID_BROWSE: i32 = 101;
const ID_DESKTOP: i32 = 102;
const ID_START: i32 = 103;
const ID_TG: i32 = 104;
const ID_RUN: i32 = 105;
const ID_LANG: i32 = 106;
const ID_MIN: i32 = 107;
const ID_CLOSE: i32 = 108;
const ID_UPDATE: i32 = 109;
const ID_NEW: i32 = 110;
const ID_DATA: i32 = 111;
const ID_MIGRATE: i32 = 112;
const ID_SOURCE: i32 = 113;

const WM_FEED: u32 = WM_APP + 1;
const WM_NEWS: u32 = WM_APP + 2;
const WM_STAGE: u32 = WM_APP + 3;
const WM_DONE: u32 = WM_APP + 4;
const WM_REMOVED: u32 = WM_APP + 5;
/// The installer updates itself: 0 - started, 1 - the new copy is on screen.
const WM_SELF: u32 = WM_APP + 6;
/// Other clients with accounts were looked for: a boxed `Vec<Source>`.
const WM_SOURCES: u32 = WM_APP + 7;
const TIMER_PROGRESS: usize = 1;
const TIMER_SHOT: usize = 2;
const TIMER_ANIM: usize = 3;
/// One timer for the eye: it fires at the next blink, shimmer or release.
const TIMER_EYE: usize = 4;
/// Development: a made-up moving cursor for the eye.
const TIMER_GAZE: usize = 5;

// The only durations in the window, milliseconds. One curve: ease-out.
const FAST: u32 = 120;
const NORMAL: u32 = 160;
const SLOW: u32 = 220;
/// Each line of the "what's new" list starts this much after the previous one.
const STAGGER: u32 = 70;

const CONTROLS: [i32; 15] = [
	ID_INSTALL, ID_PATH, ID_BROWSE, ID_DESKTOP, ID_START, ID_TG, ID_RUN, ID_LANG, ID_MIN, ID_CLOSE, ID_UPDATE, ID_NEW,
	ID_DATA, ID_MIGRATE, ID_SOURCE,
];

/// The row of a control in `App::ctl`.
fn slot(id: i32) -> usize {
	if id == ID_INSTALL { 0 } else { (id - 99) as usize }
}

/// Development: every animation stays at this many milliseconds, for screenshots.
static FREEZE: AtomicU32 = AtomicU32::new(u32::MAX);

/// A value that eases to its target. Nothing runs while every track rests:
/// `aim` starts the frame timer and `anim_tick` stops it.
#[derive(Clone, Copy)]
struct Track {
	from: f32,
	to: f32,
	ms: f32,
	start: Option<Instant>,
	known: bool,
}

impl Track {
	const IDLE: Track = Track::at(0.0);

	const fn at(value: f32) -> Track {
		Track { from: value, to: value, ms: 1.0, start: None, known: false }
	}

	/// Linear progress of the run, 0..1.
	fn raw(&self) -> f32 {
		let Some(start) = self.start else { return 1.0 };
		let frozen = FREEZE.load(Ordering::Relaxed);
		let ms = if frozen == u32::MAX { start.elapsed().as_secs_f32() * 1000.0 } else { frozen as f32 };
		(ms / self.ms).min(1.0)
	}

	/// Ease-out: fast at first, no overshoot.
	fn value(&self) -> f32 {
		let left = 1.0 - self.raw();
		self.from + (self.to - self.from) * (1.0 - left * left * left)
	}

	/// Eases to `to`. The first call only records the value, so nothing
	/// moves when the window opens.
	unsafe fn aim(&mut self, to: f32, ms: u32) {
		if self.known && self.to == to {
			return;
		}
		let from = if self.known && app().motion { self.value() } else { to };
		*self = Track { from, to, ms: ms as f32, start: (from != to).then(Instant::now), known: true };
		if self.start.is_some() {
			wake();
		}
	}

	/// Runs 0 -> 1 from the start.
	unsafe fn play(&mut self, ms: u32) {
		*self = Track { known: true, ..Track::at(0.0) };
		self.aim(1.0, ms);
	}

	/// For the frame timer: was it moving. Forgets a finished run.
	fn step(&mut self) -> bool {
		let moving = self.start.is_some();
		if self.raw() >= 1.0 {
			self.start = None;
		}
		moving
	}
}

fn mix(from: u32, to: u32, part: f32) -> u32 {
	let part = part.clamp(0.0, 1.0);
	let channel = |shift: u32| {
		let (a, b) = ((from >> shift & 0xFF) as f32, (to >> shift & 0xFF) as f32);
		((a + (b - a) * part).round() as u32) << shift
	};
	channel(16) | channel(8) | channel(0)
}

static RUSSIAN: AtomicBool = AtomicBool::new(false);

fn tr(ru: &'static str, en: &'static str) -> &'static str {
	if RUSSIAN.load(Ordering::Relaxed) { ru } else { en }
}

#[derive(PartialEq)]
enum Phase {
	/// Asking the server for the current version.
	Loading,
	NoFeed,
	Ready,
	Working,
	Failed,
	Done,
}

enum Note {
	None,
	Running,
	BadPath,
	Fail(Fail),
	/// The version, and how bringing the accounts over went: the client's name or why not.
	Installed(u32, Option<Result<String, Stop>>),
	Removed,
	/// What ticking "bring accounts over" means.
	Migrate,
	/// The client to copy from is running.
	SourceRunning,
	/// The target folder already has accounts.
	HasData,
}

struct Fonts {
	title: HFONT,
	text: HFONT,
	small: HFONT,
	button: HFONT,
	mono: HFONT,
}

struct App {
	hwnd: HWND,
	uninstall: bool,
	dpi: i32,
	fonts: Fonts,
	field_brush: HBRUSH,
	phase: Phase,
	note: Note,
	release: Option<Release>,
	/// "What's new" lines: [ru, en].
	news: [Vec<String>; 2],
	existing: Option<PathBuf>,
	update_mode: bool,
	/// The folder typed for a new install, kept while "update" is selected.
	new_dir: PathBuf,
	/// Uninstall mode: the install being removed.
	target: PathBuf,
	stage: Stage,
	progress: Arc<Progress>,
	speed: f64,
	sample: (Instant, u64),
	package: Option<PathBuf>,
	screenshot: Option<PathBuf>,
	/// Development: one scripted change before the screenshot.
	poke: Option<String>,
	/// Development: draw the main and close buttons hovered (1) or pressed (2).
	force: u8,
	/// Windows "show animations" setting.
	motion: bool,
	ticking: bool,
	tick: Instant,
	/// The last frame made by the message loop, not by the fallback timer.
	loop_tick: Instant,
	/// Development: frame intervals and frame work, milliseconds.
	frame_log: Option<PathBuf>,
	frames: Vec<(f32, f32)>,
	/// Development: counts the steps of the self-running animation test.
	stress: u32,
	/// Per control: hover, press, check, focus ring, enabled.
	ctl: [[Track; 5]; 15],
	/// 0 is the main button, 1 the progress bar.
	morph: Track,
	note_in: Track,
	note_shown: bool,
	lang: Track,
	intro: Track,
	news_in: Track,
	field: Track,
	path_in: Track,
	/// The shown part of the progress bar; it chases the real one.
	bar: f32,
	/// The color under the text being drawn: text fades in from it.
	under: u32,
	/// Development: 1 presses the main button, 2 waits for the middle of the work.
	auto: u8,
	measure: Option<PathBuf>,
	started: Instant,
	/// The cells of `eye_shown`.
	eye: Vec<(i32, i32, u16, u32)>,
	eye_shown: Look,
	/// The drawn eye at the current font size, and whether it is out of date.
	eye_cache: HBITMAP,
	eye_stale: bool,
	/// Where the eye is in the window, pixels, and one character of it.
	eye_area: RECT,
	eye_cell: SIZE,
	/// The eye lives: the window is the active one and animations are on.
	eye_live: bool,
	gaze: [Track; 2],
	pupil: Track,
	smile: Track,
	glow: Track,
	/// A blink since then; true is a double one.
	blink: Option<(Instant, bool)>,
	next_blink: Instant,
	next_breath: Instant,
	breath: u32,
	/// Until then the eye keeps its reaction and does not follow the mouse.
	held: Option<Instant>,
	seed: u32,
	/// Development: a fixed look for the screenshot.
	eye_fixed: Option<Look>,
	/// A newer installer is being downloaded to take over.
	updating: bool,
	may_update: bool,
	log: Option<PathBuf>,
	/// Other clients whose accounts can be brought over, and the chosen one.
	sources: Vec<Source>,
	source: usize,
	source_in: Track,
	/// The search for other clients is over.
	searched: bool,
	import: Option<PathBuf>,
	/// The tooltip window: full paths where the window shortens them.
	tips: HWND,
}

static mut APP: *mut App = null_mut();

/// The window state. Only the UI thread touches it.
fn app() -> &'static mut App {
	unsafe { &mut *APP }
}

fn px(value: i32) -> i32 {
	value * app().dpi / 96
}

fn rect(x: i32, y: i32, w: i32, h: i32) -> RECT {
	RECT { left: px(x), top: px(y), right: px(x + w), bottom: px(y + h) }
}

fn colorref(rgb: u32) -> u32 {
	((rgb & 0xFF) << 16) | (rgb & 0xFF00) | (rgb >> 16)
}

/// Next to a found Whitegram the window is taller: the block that brings
/// accounts over has its place between the choice and the folder.
fn spare() -> i32 {
	let state = app();
	if state.existing.is_some() && !state.uninstall { 52 } else { 0 }
}

/// Where the block that brings accounts over starts.
fn migrate_top() -> i32 {
	if spare() > 0 { 164 } else { 124 }
}

fn bounds(id: i32) -> (i32, i32, i32, i32) {
	let row = |index: i32| (COLUMN, 256 + spare() + index * 30, COLUMN_WIDTH, 26);
	match id {
		ID_LANG => (636, 12, 40, 28),
		ID_MIN => (682, 12, 38, 28),
		ID_CLOSE => (724, 12, 38, 28),
		ID_UPDATE => (COLUMN, 104, COLUMN_WIDTH, 26),
		ID_MIGRATE => (COLUMN, migrate_top(), COLUMN_WIDTH - 100, 26),
		ID_SOURCE => (COLUMN + COLUMN_WIDTH - 92, migrate_top() - 1, 92, 28),
		ID_NEW => (COLUMN, 132, COLUMN_WIDTH, 26),
		ID_PATH => (COLUMN + 14, 207 + spare(), 372, 20),
		ID_BROWSE => (COLUMN + 406, 196 + spare(), 40, 40),
		ID_DESKTOP | ID_DATA => row(0),
		ID_START => row(1),
		ID_TG => row(2),
		ID_RUN => row(3),
		_ => (COLUMN, 396 + spare(), COLUMN_WIDTH, 44),
	}
}

fn label(id: i32) -> &'static str {
	let state = app();
	match id {
		ID_DESKTOP => tr("Ярлык на рабочем столе", "Desktop shortcut"),
		ID_START => tr("Ярлык в меню «Пуск»", "Start menu shortcut"),
		ID_TG => tr("Открывать ссылки tg:// в Whitegram", "Open tg:// links in Whitegram"),
		ID_RUN => tr("Запустить после установки", "Launch when finished"),
		ID_DATA => tr("Также удалить аккаунты и настройки (tdata)", "Also remove accounts and settings (tdata)"),
		ID_UPDATE => tr("Обновить эту папку", "Update this folder"),
		ID_NEW => tr("Установить рядом, в другую папку", "Install separately, to another folder"),
		ID_BROWSE => tr("Выбрать папку", "Choose folder"),
		ID_LANG => tr("RU", "EN"),
		ID_SOURCE => tr("Другой ›", "Other ›"),
		ID_MIN => tr("Свернуть", "Minimize"),
		ID_CLOSE => tr("Закрыть", "Close"),
		ID_INSTALL => match state.phase {
			Phase::Loading if state.updating => tr("Обновляю установщик…", "Updating the installer…"),
			Phase::Loading => tr("Подключение…", "Connecting…"),
			Phase::NoFeed | Phase::Failed => tr("Повторить", "Try again"),
			Phase::Done => tr("Закрыть", "Close"),
			_ if state.uninstall => tr("Удалить", "Uninstall"),
			_ if state.update_mode => tr("Обновить", "Update"),
			_ => tr("Установить", "Install"),
		},
		_ => "",
	}
}

/// The block is for a new install, also one beside a found Whitegram: an
/// install that is updated keeps its own accounts.
fn block_shown(uninstall: bool, updating: bool, sources: bool) -> bool {
	!uninstall && !updating && sources
}

fn migrate_shown() -> bool {
	let state = app();
	block_shown(state.uninstall, state.existing.is_some() && state.update_mode, !state.sources.is_empty())
}

fn migrate_verdict() -> Verdict {
	let state = app();
	let target = state.release.as_ref().map(|release| release.version);
	state.sources.get(state.source).map_or(Verdict::Fine, |source| migrate::verdict(source.version, target))
}

fn migrate_label() -> String {
	let name = app().sources.get(app().source).map_or("", |source| source.name.as_str());
	format!("{} {name}", tr("Перенести аккаунты и настройки из", "Bring accounts and settings from"))
}

/// The line under the checkbox: what exactly would be copied, or why it cannot be.
fn migrate_detail() -> (String, u32) {
	let state = app();
	let Some(source) = state.sources.get(state.source) else { return (String::new(), DIM) };
	if migrate_verdict() == Verdict::TooNew {
		let text = format!(
			"{} {} {}",
			tr("Данные версии", "Data of version"),
			migrate::version_text(source.version),
			tr("новее Whitegram: перенос невозможен.", "is newer than Whitegram: it cannot be brought over."),
		);
		return (text, RED);
	}
	let size = if source.bytes < 1024 * 1024 {
		tr("меньше 1 МБ", "under 1 MB").to_owned()
	} else {
		amount(source.bytes)
	};
	// A big archive of saved messages is said, so the size is no surprise.
	// Kept short: the folder after it must fit on the line whole.
	let archive = if source.archive >= 100 * 1024 * 1024 {
		format!(" ({} {})", tr("архив", "archive"), amount(source.archive))
	} else {
		String::new()
	};
	let text = format!("{}: {} · {size}{archive} · {}", tr("Аккаунтов", "Accounts"), source.accounts, backslashes(&source.root).display());
	(text, DIM)
}

/// "72 МБ", "1,6 ГБ".
fn amount(bytes: u64) -> String {
	let megabytes = megabytes(bytes);
	if megabytes < 1024 {
		return format!("{megabytes} {}", tr("МБ", "MB"));
	}
	let tenths = (megabytes * 10 + 512) / 1024;
	format!("{}{}{} {}", tenths / 10, tr(",", "."), tenths % 10, tr("ГБ", "GB"))
}

fn megabytes(bytes: u64) -> u64 {
	(bytes + 512 * 1024) / (1024 * 1024)
}

fn note_text() -> (String, u32) {
	let state = app();
	let text = match &state.note {
		Note::None => return (String::new(), DIM),
		Note::Running => tr(
			"Whitegram запущен из этой папки. Закройте его и нажмите кнопку ещё раз.",
			"Whitegram is running from this folder. Close it and press the button again.",
		)
		.to_owned(),
		Note::BadPath => tr(
			"Укажите полный путь к папке, например C:\\Apps\\Whitegram.",
			"Enter a full folder path, for example C:\\Apps\\Whitegram.",
		)
		.to_owned(),
		Note::Installed(version, moved) => {
			let version = feed::display_version(*version);
			return match moved {
				None => (format!("Whitegram {version} {}", tr("установлен.", "is installed.")), BRIGHT),
				Some(Ok(name)) => (
					format!(
						"Whitegram {version} {} {name}. {}",
						tr("установлен, аккаунты и настройки перенесены из", "is installed, accounts and settings came from"),
						tr("Не запускайте оба клиента одновременно: у них одна сессия.", "Do not run both clients at once: they share one session."),
					),
					BRIGHT,
				),
				Some(Err(stop)) => {
					let reason = match stop {
						Stop::HasData => tr("в папке уже есть tdata", "the folder already has tdata").to_owned(),
						Stop::TooNew => tr("данные новее Whitegram", "the data is newer than Whitegram").to_owned(),
						Stop::Cancelled => tr("отменено", "cancelled").to_owned(),
						Stop::Io(error) => error.clone(),
					};
					(
						format!("Whitegram {version} {} {reason}.", tr("установлен, но аккаунты не перенесены:", "is installed, but the accounts were not brought over:")),
						RED,
					)
				}
			};
		}
		Note::Migrate if migrate_verdict() == Verdict::NewerBase => tr(
			"Данные новее основы Whitegram: часть настроек может не перенестись. Не запускайте оба клиента одновременно: у них одна сессия.",
			"The data is newer than the base of Whitegram: some settings may not carry over. Do not run both clients at once: they share one session.",
		)
		.to_owned(),
		Note::Migrate => tr(
			"Копируются ключи входа и настройки, кэш — нет; исходная папка не меняется. Не запускайте оба клиента одновременно: у них одна сессия.",
			"Sign-in keys and settings are copied, the cache is not; the source folder is not changed. Do not run both clients at once: they share one session.",
		)
		.to_owned(),
		Note::SourceRunning => format!(
			"{} {} {}",
			tr("Закройте", "Close"),
			state.sources.get(state.source).map_or("", |source| source.name.as_str()),
			tr("и нажмите кнопку ещё раз: его данные нельзя копировать, пока он работает.", "and press the button again: its data cannot be copied while it runs."),
		),
		Note::HasData => tr(
			"В этой папке уже есть аккаунты Whitegram (tdata), они не перезаписываются. Снимите галочку переноса или выберите другую папку.",
			"This folder already has Whitegram accounts (tdata); they are not overwritten. Untick the transfer or choose another folder.",
		)
		.to_owned(),
		Note::Removed if state.target.exists() => tr(
			"Whitegram удалён. Аккаунты и настройки остались в папке tdata.",
			"Whitegram is removed. Accounts and settings stay in the tdata folder.",
		)
		.to_owned(),
		Note::Removed => return (tr("Whitegram удалён.", "Whitegram is removed.").to_owned(), BRIGHT),
		Note::Fail(Fail::Net(net::Error::Pin)) => tr(
			"Сервер предъявил чужой сертификат. Установка остановлена.",
			"The server presented an unknown certificate. Setup stopped.",
		)
		.to_owned(),
		Note::Fail(Fail::Net(error)) => format!(
			"{} ({error:?})",
			tr("Нет связи с сервером. Проверьте интернет и повторите.", "Cannot reach the server. Check the connection and try again.")
		),
		Note::Fail(Fail::Package(reason)) => format!(
			"{} ({reason})",
			tr("Пакет не прошёл проверку подписи, установка отменена.", "The package failed the signature check, setup cancelled.")
		),
		Note::Fail(Fail::Io(error)) => format!(
			"{} {error}",
			tr("Не удалось записать файлы, выберите другую папку.", "Could not write the files, choose another folder.")
		),
		Note::Fail(_) => String::new(),
	};
	let color = if matches!(state.note, Note::Removed | Note::Migrate) { DIM } else { RED };
	(text, color)
}

// ---- drawing ---------------------------------------------------------

struct Gfx(*mut GpGraphics);

impl Gfx {
	unsafe fn new(hdc: HDC) -> Self {
		let mut graphics = null_mut();
		GdipCreateFromHDC(hdc, &mut graphics);
		GdipSetSmoothingMode(graphics, SmoothingModeAntiAlias);
		GdipSetPixelOffsetMode(graphics, PixelOffsetModeHalf);
		Self(graphics)
	}

	unsafe fn round_path(x: f32, y: f32, w: f32, h: f32, radius: f32) -> *mut GpPath {
		let mut path = null_mut();
		GdipCreatePath(FillModeAlternate, &mut path);
		let d = (radius * 2.0).min(w).min(h);
		GdipAddPathArc(path, x, y, d, d, 180.0, 90.0);
		GdipAddPathArc(path, x + w - d, y, d, d, 270.0, 90.0);
		GdipAddPathArc(path, x + w - d, y + h - d, d, d, 0.0, 90.0);
		GdipAddPathArc(path, x, y + h - d, d, d, 90.0, 90.0);
		GdipClosePathFigure(path);
		path
	}

	unsafe fn fill_round(&self, area: &RECT, radius: i32, rgb: u32) {
		let (w, h) = ((area.right - area.left) as f32, (area.bottom - area.top) as f32);
		self.fill_soft(area.left as f32, area.top as f32, w, h, radius as f32, rgb);
	}

	/// The same in fractions of a pixel, for shapes that move.
	unsafe fn fill_soft(&self, x: f32, y: f32, w: f32, h: f32, radius: f32, rgb: u32) {
		if w < 1.0 || h < 1.0 {
			return;
		}
		let path = Self::round_path(x, y, w, h, radius);
		let mut brush = null_mut();
		GdipCreateSolidFill(0xFF00_0000 | rgb, &mut brush);
		GdipFillPath(self.0, brush as *mut GpBrush, path);
		GdipDeleteBrush(brush as *mut GpBrush);
		GdipDeletePath(path);
	}

	unsafe fn stroke_round(&self, area: &RECT, radius: i32, rgb: u32, width: f32) {
		let (w, h) = ((area.right - area.left) as f32, (area.bottom - area.top) as f32);
		let half = width / 2.0;
		let path = Self::round_path(
			area.left as f32 + half,
			area.top as f32 + half,
			w - width,
			h - width,
			radius as f32 - half,
		);
		let mut pen = null_mut();
		GdipCreatePen1(0xFF00_0000 | rgb, width, UnitPixel, &mut pen);
		GdipDrawPath(self.0, pen, path);
		GdipDeletePen(pen);
		GdipDeletePath(path);
	}

	unsafe fn lines(&self, points: &[(f32, f32)], rgb: u32, width: f32) {
		let mut pen = null_mut();
		GdipCreatePen1(0xFF00_0000 | rgb, width, UnitPixel, &mut pen);
		GdipSetPenStartCap(pen, LineCapRound);
		GdipSetPenEndCap(pen, LineCapRound);
		for pair in points.windows(2) {
			GdipDrawLine(self.0, pen, pair[0].0, pair[0].1, pair[1].0, pair[1].1);
		}
		GdipDeletePen(pen);
	}
}

impl Drop for Gfx {
	fn drop(&mut self) {
		unsafe { GdipDeleteGraphics(self.0) };
	}
}

unsafe fn fill(hdc: HDC, area: &RECT, rgb: u32) {
	let brush = CreateSolidBrush(colorref(rgb));
	FillRect(hdc, area, brush);
	DeleteObject(brush);
}

unsafe fn text(hdc: HDC, value: &str, area: &RECT, font: HFONT, rgb: u32, format: u32) {
	// An empty Vec has no buffer for DrawTextW to read.
	if value.is_empty() {
		return;
	}
	let mut wide: Vec<u16> = value.encode_utf16().collect();
	let mut area = *area;
	// A language switch fades the new text in.
	let rgb = mix(app().under, rgb, app().lang.value());
	let old = SelectObject(hdc, font);
	SetBkMode(hdc, TRANSPARENT as i32);
	SetTextColor(hdc, colorref(rgb));
	DrawTextW(hdc, wide.as_mut_ptr(), wide.len() as i32, &mut area, format | DT_NOPREFIX);
	SelectObject(hdc, old);
}

unsafe fn text_height(hdc: HDC, value: &str, width: i32, font: HFONT) -> i32 {
	if value.is_empty() {
		return 0;
	}
	let mut wide: Vec<u16> = value.encode_utf16().collect();
	let mut area = RECT { left: 0, top: 0, right: width, bottom: 0 };
	let old = SelectObject(hdc, font);
	DrawTextW(hdc, wide.as_mut_ptr(), wide.len() as i32, &mut area, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
	SelectObject(hdc, old);
	area.bottom
}

/// The rows within `open` of the middle one: the eye opens with the window.
unsafe fn draw_eye(hdc: HDC, x: i32, y: i32, cell: SIZE, open: f32) {
	let state = app();
	let old = SelectObject(hdc, state.fonts.mono);
	SetBkMode(hdc, TRANSPARENT as i32);
	for &(column, row, glyph, color) in &state.eye {
		if (row - 6).abs() as f32 > open {
			continue;
		}
		SetTextColor(hdc, colorref(color));
		TextOutW(hdc, x + column * cell.cx, y + row * cell.cy, &glyph, 1);
	}
	SelectObject(hdc, old);
}

/// A few hundred glyphs: drawn when the look changes, copied otherwise.
unsafe fn paint_eye(hdc: HDC) {
	let state = app();
	let area = state.eye_area;
	let (wide, tall) = (area.right - area.left, area.bottom - area.top);
	let memory = CreateCompatibleDC(hdc);
	if state.eye_cache.is_null() {
		state.eye_cache = CreateCompatibleBitmap(hdc, wide, tall);
		state.eye_stale = true;
	}
	let before = SelectObject(memory, state.eye_cache);
	if state.eye_stale {
		state.eye_stale = false;
		fill(memory, &RECT { left: 0, top: 0, right: wide, bottom: tall }, PANEL);
		draw_eye(memory, 0, 0, state.eye_cell, 7.0);
	}
	BitBlt(hdc, area.left, area.top, wide, tall, memory, 0, 0, SRCCOPY);
	SelectObject(memory, before);
	DeleteDC(memory);
}

fn inside(inner: &RECT, outer: &RECT) -> bool {
	inner.left >= outer.left && inner.top >= outer.top && inner.right <= outer.right && inner.bottom <= outer.bottom
}

unsafe fn eye_random() -> u32 {
	let seed = &mut app().seed;
	*seed ^= *seed << 13;
	*seed ^= *seed >> 17;
	*seed ^= *seed << 5;
	*seed
}

/// The lid during a blink that began `ms` ago: it shuts fast and opens
/// slower. None when the blink is over.
fn blink_lid(ms: f32, twice: bool) -> Option<f32> {
	let one = |ms: f32| match ms {
		ms if ms < 70.0 => 1.0 - ms / 70.0,
		ms if ms < 110.0 => 0.0,
		ms => ((ms - 110.0) / 120.0).min(1.0),
	};
	match ms {
		ms if ms < 230.0 => Some(one(ms)),
		ms if twice && ms < 290.0 => Some(1.0),
		ms if twice && ms < 520.0 => Some(one(ms - 290.0)),
		_ => None,
	}
}

unsafe fn eye_look() -> Look {
	let state = app();
	if let Some(fixed) = state.eye_fixed {
		return fixed;
	}
	let lid = state.blink.and_then(|(start, twice)| blink_lid(start.elapsed().as_secs_f32() * 1000.0, twice));
	Look {
		lid: lid.unwrap_or(1.0),
		x: state.gaze[0].value(),
		y: state.gaze[1].value(),
		pupil: state.pupil.value(),
		smile: state.smile.value(),
		breath: state.breath,
		glow: state.glow.value(),
	}
}

/// Redraws the eye if it now looks different.
unsafe fn eye_refresh() {
	let state = app();
	let look = eye_look().snapped();
	if look != state.eye_shown {
		state.eye_shown = look;
		state.eye = eye::cells(&look);
		state.eye_stale = true;
		InvalidateRect(state.hwnd, &state.eye_area, 0);
	}
}

unsafe fn eye_start() {
	let state = app();
	if state.motion && !state.eye_live {
		state.eye_live = true;
		let now = Instant::now();
		state.next_blink = now + Duration::from_millis(1500 + (eye_random() % 2500) as u64);
		state.next_breath = now + Duration::from_millis(1300);
		eye_timer();
	}
}

unsafe fn eye_stop() {
	let state = app();
	if state.eye_live {
		state.eye_live = false;
		KillTimer(state.hwnd, TIMER_EYE);
	}
}

/// The eye's one timer: starts what is due and sleeps until the next thing.
unsafe fn eye_timer() {
	let state = app();
	if !state.eye_live {
		return;
	}
	if IsIconic(state.hwnd) != 0 {
		return eye_stop();
	}
	let now = Instant::now();
	if state.held.is_some_and(|until| now >= until) {
		eye_react(Mood::Calm);
	}
	if now >= state.next_blink {
		let roll = eye_random();
		// Uneven pauses, and now and then a double blink.
		state.blink = Some((now, roll % 5 == 0));
		state.next_blink = now + Duration::from_millis(3000 + (roll >> 8) as u64 % 4000);
		wake();
	}
	if now >= state.next_breath {
		state.breath = (state.breath + 1) % 4;
		state.next_breath = now + Duration::from_millis(1300);
		let (mut point, mut frame): (POINT, RECT) = (std::mem::zeroed(), std::mem::zeroed());
		GetCursorPos(&mut point);
		GetWindowRect(state.hwnd, &mut frame);
		if state.held.is_none() && state.phase != Phase::Working && PtInRect(&frame, point) == 0 {
			// Nobody to look at: back to the middle, sometimes a slow look around.
			let roll = eye_random();
			let (x, y) = if roll % 3 == 0 { (((roll >> 4) % 7) as f32 / 4.5 - 0.67, ((roll >> 9) % 3) as f32 * 0.5 - 0.5) } else { (0.0, 0.0) };
			state.gaze[0].aim(x, 900);
			state.gaze[1].aim(y, 900);
		}
		eye_refresh();
	}
	let next = state.next_blink.min(state.next_breath).min(state.held.unwrap_or(state.next_blink));
	SetTimer(state.hwnd, TIMER_EYE, (next.saturating_duration_since(now).as_millis() as u32).max(10), None);
}

/// The eye follows the mouse inside the window. `point` is in the window.
unsafe fn eye_follow(point: POINT) {
	let state = app();
	if !state.eye_live || state.held.is_some() || state.phase == Phase::Working {
		return;
	}
	let area = state.eye_area;
	let x = (point.x - (area.left + area.right) / 2) as f32 / px(330) as f32;
	let y = (point.y - (area.top + area.bottom) / 2) as f32 / px(180) as f32;
	// The steps the eye can show: a smaller move of the mouse wakes nothing.
	state.gaze[0].aim((x.clamp(-1.0, 1.0) * 9.0).round() / 9.0, 180);
	state.gaze[1].aim((y.clamp(-1.0, 1.0) * 2.0).round() / 2.0, 180);
}

#[derive(Clone, Copy)]
enum Mood {
	/// Work began: a narrow pupil on the progress bar.
	Focus,
	/// It worked: a pleased squint and a flash.
	Pleased,
	/// It failed: a start, and a look at the message.
	Startled,
	Calm,
}

/// Short and restrained; with animations off the eye stays as it is.
unsafe fn eye_react(mood: Mood) {
	let state = app();
	if !state.motion {
		return;
	}
	let now = Instant::now();
	let mut look_at = |x: f32, y: f32, ms: u32| {
		state.gaze[0].aim(x, ms);
		state.gaze[1].aim(y, ms);
	};
	match mood {
		Mood::Focus => {
			look_at(0.8, 0.5, SLOW);
			state.pupil.aim(0.13, SLOW);
			state.smile.aim(0.0, SLOW);
			state.held = None;
		}
		Mood::Pleased => {
			look_at(0.0, 0.0, SLOW);
			state.pupil.aim(eye::PUPIL, SLOW);
			state.smile.aim(0.8, SLOW);
			state.glow = Track { known: true, ..Track::at(1.0) };
			state.glow.aim(0.0, 700);
			state.held = Some(now + Duration::from_millis(1800));
		}
		Mood::Startled => {
			look_at(0.8, 0.5, FAST);
			state.blink = Some((now, false));
			state.pupil = Track { known: true, ..Track::at(0.27) };
			state.pupil.aim(eye::PUPIL, 900);
			state.smile.aim(0.0, FAST);
			state.held = Some(now + Duration::from_millis(1400));
			wake();
		}
		Mood::Calm => {
			state.pupil.aim(eye::PUPIL, SLOW);
			state.smile.aim(0.0, SLOW * 2);
			state.held = None;
		}
	}
	if state.eye_live && state.held.is_some() {
		// Wake in time to let go.
		SetTimer(state.hwnd, TIMER_EYE, 50, None);
	}
}

unsafe fn paint_left(hdc: HDC, height: i32) {
	let state = app();
	state.under = PANEL;
	fill(hdc, &RECT { left: 0, top: 0, right: px(LEFT), bottom: height }, PANEL);
	// The eye opens with the window.
	let open = state.intro.value() * 7.0;

	let old = SelectObject(hdc, state.fonts.mono);
	let mut cell = SIZE { cx: 0, cy: 0 };
	GetTextExtentPoint32W(hdc, [b'0' as u16].as_ptr(), 1, &mut cell);
	SelectObject(hdc, old);
	let (wide, tall) = (cell.cx * 36, cell.cy * 13);
	let origin_x = (px(LEFT) - wide) / 2;
	state.eye_area = RECT { left: origin_x, top: px(44), right: origin_x + wide, bottom: px(44) + tall };
	state.eye_cell = cell;
	if open < 7.0 {
		draw_eye(hdc, origin_x, px(44), cell, open);
	} else {
		paint_eye(hdc);
	}

	let left = 28;
	let width = LEFT - left * 2;
	let single = DT_SINGLELINE | DT_END_ELLIPSIS;
	text(hdc, "Whitegram", &rect(left, 214, width, 34), state.fonts.title, TEXT, single);
	let (line, color) = if state.uninstall {
		(tr("Удаление", "Uninstall").to_owned(), BRIGHT)
	} else if let Some(release) = &state.release {
		(format!("pre-beta {}", feed::display_version(release.version)), BRIGHT)
	} else if state.package.is_some() {
		(tr("локальный пакет", "local package").to_owned(), BRIGHT)
	} else if state.phase == Phase::NoFeed {
		(tr("нет связи с сервером", "server unreachable").to_owned(), DIM)
	} else {
		(tr("узнаём версию…", "checking version…").to_owned(), DIM)
	};
	text(hdc, &line, &rect(left, 250, width, 20), state.fonts.text, color, single);

	let news = &state.news[if RUSSIAN.load(Ordering::Relaxed) { 0 } else { 1 }];
	if news.is_empty() {
		return;
	}
	// The list arrives line by line.
	let since = if state.news_in.start.is_some() { state.news_in.raw() * state.news_in.ms } else { f32::MAX };
	let appear = |index: usize| {
		let left = 1.0 - ((since - (index as u32 * STAGGER) as f32) / NORMAL as f32).clamp(0.0, 1.0);
		1.0 - left * left * left
	};
	text(hdc, tr("ЧТО НОВОГО", "WHAT'S NEW"), &rect(left, 292, width, 16), state.fonts.small, mix(PANEL, DIM, appear(0)), single);
	let mut y = px(316);
	let item_width = px(width - 14);
	let one_line = text_height(hdc, "A", item_width, state.fonts.small);
	for (index, item) in news.iter().enumerate() {
		let shown = appear(index + 1);
		let shift = ((1.0 - shown) * px(8) as f32) as i32;
		// A line wraps only while the lines after it still fit, one row
		// each: a long list is shortened, not cut off.
		let after = (news.len() - index - 1) as i32 * (one_line + px(6));
		let wrapped = text_height(hdc, item, item_width, state.fonts.small);
		let fits = y + wrapped + after <= height - px(20);
		let item_height = if fits { wrapped } else { one_line };
		if y + item_height > height - px(20) {
			break;
		}
		let bullet = RECT { left: px(left) + shift, top: y, right: px(left + 12) + shift, bottom: y + item_height };
		text(hdc, "•", &bullet, state.fonts.small, mix(PANEL, ACCENT, shown), 0);
		let area = RECT { left: px(left + 14) + shift, top: y, right: px(left + 14) + item_width + shift, bottom: y + item_height };
		let format = if fits { DT_WORDBREAK } else { DT_SINGLELINE | DT_END_ELLIPSIS };
		text(hdc, item, &area, state.fonts.small, mix(PANEL, TEXT, shown), format);
		y += item_height + px(6);
	}
}

/// The part of the work that is done, 0..1.
fn progress_part() -> f32 {
	let state = app();
	let total = state.progress.total.load(Ordering::Relaxed);
	let counted = state.stage == Stage::Migrate || (state.stage == Stage::Download && state.package.is_none());
	if state.uninstall || !counted {
		1.0
	} else if total > 0 {
		state.progress.received.load(Ordering::Relaxed) as f32 / total as f32
	} else {
		0.0
	}
}

/// The line above the progress bar: what is going on, and the speed.
fn progress_text() -> (String, String) {
	let state = app();
	let received = state.progress.received.load(Ordering::Relaxed);
	let total = state.progress.total.load(Ordering::Relaxed);
	if state.uninstall {
		return (tr("Удаление…", "Removing…").to_owned(), String::new());
	}
	if state.stage == Stage::Download && state.package.is_none() {
		let caption = if total > 0 {
			format!("{} {} {} {}", megabytes(received), tr("из", "of"), megabytes(total), tr("МБ", "MB"))
		} else {
			tr("Загрузка…", "Downloading…").to_owned()
		};
		let speed = if state.speed > 0.0 {
			format!("{:.1} {}", state.speed / (1024.0 * 1024.0), tr("МБ/с", "MB/s"))
		} else {
			String::new()
		};
		return (caption, speed);
	}
	let caption = match state.stage {
		Stage::Verify | Stage::Download => tr("Проверка подписи…", "Verifying signature…"),
		Stage::Unpack => tr("Распаковка…", "Unpacking…"),
		Stage::Install => tr("Установка…", "Installing…"),
		Stage::Migrate => {
			let moving = tr("Перенос аккаунтов", "Bringing accounts over");
			let caption = if total >= 1024 * 1024 {
				format!("{moving}: {} {} {} {}", megabytes(received), tr("из", "of"), megabytes(total), tr("МБ", "MB"))
			} else {
				format!("{moving}…")
			};
			return (caption, String::new());
		}
	};
	(caption.to_owned(), String::new())
}

/// The main button, the progress bar, and the morph between them. The
/// button draws it while it is shown, the window while the work hides it.
unsafe fn paint_action(hdc: HDC, x: i32, y: i32, width: i32, height: i32) {
	let state = app();
	let [hot, down, _, focus, on] = state.ctl[0].map(|track| track.value());
	let morph = state.morph.value();
	let button = mix(mix(mix(BORDER, ACCENT, on), ACCENT_HOT, hot * on), ACCENT_DOWN, down * on);
	let shape = mix(button, FIELD, morph);
	let (w, h) = (width as f32, height as f32);
	// The button sinks a little under the press; the bar is the 6 px strip at 32 of 44.
	let sink = down * (1.0 - morph) * px(2) as f32;
	let top = y as f32 + h * 32.0 / 44.0 * morph;
	let tall = h + (h * 6.0 / 44.0 - h) * morph;
	let radius = px(10) as f32 + (px(3) - px(10)) as f32 * morph;
	let all = RECT { left: x, top: y, right: x + width, bottom: y + height };
	{
		let graphics = Gfx::new(hdc);
		graphics.fill_soft(x as f32 + sink, top + sink / 2.0, w - sink * 2.0, tall - sink, radius, shape);
		let filled = w * state.bar.clamp(0.0, 1.0) * morph;
		if filled >= px(6) as f32 {
			graphics.fill_soft(x as f32, top, filled, tall, radius, mix(shape, ACCENT, morph));
		}
		if focus > 0.01 && morph == 0.0 {
			graphics.stroke_round(&all, px(10), mix(button, WHITE, focus), px(2) as f32);
		}
	}
	if morph < 0.5 {
		state.under = shape;
		let ink = mix(mix(DIM, 0xFFFFFF, on), shape, morph * 2.0);
		text(hdc, label(ID_INSTALL), &all, state.fonts.button, ink, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
	} else {
		state.under = BG;
		let shown = (morph - 0.5) * 2.0;
		let (caption, speed) = progress_text();
		let single = DT_SINGLELINE | DT_END_ELLIPSIS;
		let split = x + width - px(110);
		let line = RECT { right: split, bottom: y + px(22), ..all };
		text(hdc, &caption, &line, state.fonts.text, mix(BG, TEXT, shown), single);
		let line = RECT { left: split, bottom: y + px(22), ..all };
		text(hdc, &speed, &line, state.fonts.text, mix(BG, DIM, shown), single | DT_RIGHT);
	}
	state.under = BG;
}

unsafe fn paint_right(hdc: HDC, dirty: &RECT) {
	let state = app();
	state.under = BG;
	let band = |top: i32, bottom: i32| dirty.top < px(bottom) && dirty.bottom > px(top);
	if band(0, ACTION_TOP + spare()) {
		paint_form(hdc);
	}
	if state.phase == Phase::Working && band(ACTION_TOP + spare(), NOTE_TOP + spare()) {
		let (x, y, w, h) = bounds(ID_INSTALL);
		paint_action(hdc, px(x), px(y), px(w), px(h));
	}
	let (note, color) = note_text();
	if !note.is_empty() && band(NOTE_TOP + spare(), HEIGHT + spare()) {
		let shown = state.note_in.value();
		let area = rect(COLUMN, 446 + spare() + ((1.0 - shown) * 6.0) as i32, COLUMN_WIDTH, 36);
		text(hdc, &note, &area, state.fonts.small, mix(BG, color, shown), DT_WORDBREAK | DT_END_ELLIPSIS);
	}
}

/// The heading and the folder field.
unsafe fn paint_form(hdc: HDC) {
	let state = app();
	let single = DT_SINGLELINE | DT_END_ELLIPSIS;
	let small = state.fonts.small;
	// The heading slides up into place as the window appears.
	let intro = state.intro.value();
	let slide = ((1.0 - intro) * 8.0) as i32;
	let (heading, quiet) = (mix(BG, TEXT, intro), mix(BG, DIM, intro));
	if state.uninstall {
		text(hdc, tr("Удаление Whitegram", "Uninstall Whitegram"), &rect(COLUMN, 58 + slide, COLUMN_WIDTH, 34), state.fonts.title, heading, single);
		let hint = tr(
			"Программа и ярлыки будут удалены с этого компьютера.",
			"The app and its shortcuts will be removed from this computer.",
		);
		text(hdc, hint, &rect(COLUMN, 98 + slide, COLUMN_WIDTH, 20), state.fonts.text, quiet, single);
		text(hdc, tr("Папка", "Folder"), &rect(COLUMN, 174, COLUMN_WIDTH, 16), small, DIM, single);
		{
			let graphics = Gfx::new(hdc);
			let field = rect(COLUMN, 196, COLUMN_WIDTH, 40);
			graphics.fill_round(&field, px(8), FIELD);
			graphics.stroke_round(&field, px(8), BORDER, 1.0);
		}
		let path = state.target.to_string_lossy();
		let area = rect(COLUMN + 14, 196, COLUMN_WIDTH - 28, 40);
		text(hdc, &path, &area, state.fonts.text, TEXT, DT_SINGLELINE | DT_VCENTER | DT_PATH_ELLIPSIS);
		let keep = tr(
			"Без этой галочки аккаунты и настройки останутся в папке tdata.",
			"Without it your accounts and settings stay in the tdata folder.",
		);
		text(hdc, keep, &rect(COLUMN + 30, 284, COLUMN_WIDTH - 30, 36), small, DIM, DT_WORDBREAK);
	} else {
		if let Some(existing) = &state.existing {
			let found = tr("Whitegram уже есть на этом компьютере", "Whitegram is already on this computer");
			text(hdc, found, &rect(COLUMN, 56 + slide, COLUMN_WIDTH - 130, 16), small, quiet, single);
			let path = existing.to_string_lossy();
			text(hdc, &path, &rect(COLUMN, 76 + slide, COLUMN_WIDTH, 22), state.fonts.text, heading, DT_SINGLELINE | DT_PATH_ELLIPSIS);
		} else {
			text(hdc, tr("Установка", "Setup"), &rect(COLUMN, 58 + slide, COLUMN_WIDTH - 130, 34), state.fonts.title, heading, single);
			let hint = tr("Свежая версия скачивается с сервера Whitegram.", "The latest version is downloaded from the Whitegram server.");
			text(hdc, hint, &rect(COLUMN, 98 + slide, COLUMN_WIDTH, 20), state.fonts.text, quiet, single);
		}
		let line = rect(COLUMN + 28, migrate_top() + 26 + ((1.0 - state.source_in.value()) * 6.0) as i32, COLUMN_WIDTH - 28, 18);
		if migrate_shown() {
			// What exactly the checkbox above it would copy.
			let shown = state.source_in.value();
			let (detail, color) = migrate_detail();
			// A long folder keeps its drive and its last part.
			text(hdc, &detail, &line, small, mix(BG, color, shown), DT_SINGLELINE | DT_PATH_ELLIPSIS);
		} else if spare() > 0 && state.searched {
			// The place of the block is not left empty: why there is none.
			let why = if state.update_mode {
				tr("Аккаунты и настройки этой установки сохранятся.", "This install keeps its accounts and settings.")
			} else {
				tr("Других клиентов с аккаунтами не найдено: вход с нуля.", "No other client with accounts was found: you will sign in anew.")
			};
			let area = RECT { left: px(COLUMN), top: line.top - px(16), ..line };
			text(hdc, why, &area, small, mix(BG, DIM, state.source_in.value()), single);
		}
		text(hdc, tr("Папка установки", "Install folder"), &rect(COLUMN, 174 + spare(), COLUMN_WIDTH, 16), small, DIM, single);
		let graphics = Gfx::new(hdc);
		let field = rect(COLUMN, 196 + spare(), 400, 40);
		graphics.fill_round(&field, px(8), FIELD);
		graphics.stroke_round(&field, px(8), mix(BORDER, ACCENT, state.field.value()), 1.0);
	}
}

/// Runs `draw` on an off-screen bitmap of `area` and copies it over.
unsafe fn buffered(target: HDC, area: &RECT, draw: impl FnOnce(HDC, i32, i32)) {
	let (width, height) = (area.right - area.left, area.bottom - area.top);
	let memory = CreateCompatibleDC(target);
	let bitmap = CreateCompatibleBitmap(target, width, height);
	let old = SelectObject(memory, bitmap);
	draw(memory, width, height);
	BitBlt(target, area.left, area.top, width, height, memory, 0, 0, SRCCOPY);
	SelectObject(memory, old);
	DeleteObject(bitmap);
	DeleteDC(memory);
}

/// `dirty` is the part to repaint: a frame of the progress bar draws the bar
/// and nothing else.
unsafe fn paint_window(hdc: HDC, height: i32, dirty: &RECT) {
	fill(hdc, dirty, BG);
	if dirty.left < px(LEFT) {
		paint_left(hdc, height);
	}
	if dirty.right > px(LEFT) {
		paint_right(hdc, dirty);
	}
}

/// Draws a button, checkbox or radio in its current, possibly moving, state.
/// The state is read from the control: custom draw may ask for an old one.
unsafe fn draw_control(id: i32, target: HDC, area: &RECT) {
	let state = app();
	let handle = item(id);
	let bits = SendMessageW(handle, BM_GETSTATE, 0, 0) as u32;
	let (mut hot, mut down) = (bits & BST_HOT != 0, bits & BST_PUSHED != 0);
	if state.force != 0 && (id == ID_CLOSE || id == ID_INSTALL) {
		// Development: the screenshot cannot hover or press.
		(hot, down) = (true, state.force == 2);
	}
	// The focus ring shows only for keyboard navigation.
	let cues = SendMessageW(state.hwnd, WM_QUERYUISTATE, 0, 0) as u32 & UISF_HIDEFOCUS == 0;
	let tracks = &mut state.ctl[slot(id)];
	tracks[0].aim(hot as u8 as f32, NORMAL);
	tracks[1].aim(down as u8 as f32, FAST);
	tracks[2].aim((bits & BST_CHECKED != 0) as u8 as f32, SLOW);
	tracks[3].aim((bits & BST_FOCUS != 0 && cues) as u8 as f32, NORMAL);
	tracks[4].aim((IsWindowEnabled(handle) != 0) as u8 as f32, NORMAL);
	let [hot, down, check, focus, on] = tracks.map(|track| track.value());
	let center = DT_SINGLELINE | DT_CENTER | DT_VCENTER;

	buffered(target, area, |hdc, width, height| {
		let state = app();
		let all = RECT { left: 0, top: 0, right: width, bottom: height };
		let (w, h) = (width as f32, height as f32);
		fill(hdc, &all, BG);
		state.under = BG;
		match id {
			ID_INSTALL => paint_action(hdc, 0, 0, width, height),
			ID_BROWSE => {
				let color = mix(FIELD, HOVER, hot.max(down));
				{
					let graphics = Gfx::new(hdc);
					let sink = down * px(1) as f32;
					graphics.fill_soft(sink, sink, w - sink * 2.0, h - sink * 2.0, px(8) as f32, color);
					graphics.stroke_round(&all, px(8), mix(BORDER, BRIGHT, focus), 1.0);
				}
				state.under = color;
				text(hdc, "…", &all, state.fonts.button, mix(DIM, TEXT, on), center);
			}
			ID_LANG | ID_MIN | ID_CLOSE | ID_SOURCE => {
				let lit = hot.max(down);
				let (over, pressed) = if id == ID_CLOSE { (CLOSE_HOT, CLOSE_DOWN) } else { (HOVER, BORDER) };
				let color = mix(BG, mix(over, pressed, down), lit);
				let graphics = Gfx::new(hdc);
				let sink = down * px(1) as f32;
				graphics.fill_soft(sink, sink, w - sink * 2.0, h - sink * 2.0, px(6) as f32, color);
				if focus > 0.01 {
					graphics.stroke_round(&all, px(6), mix(color, BRIGHT, focus), 1.0);
				}
				let ink = mix(DIM, 0xFFFFFF, lit);
				let (cx, cy) = (w / 2.0, h / 2.0);
				let arm = px(5) as f32;
				let stroke = px(1) as f32 * 1.3;
				match id {
					ID_MIN => graphics.lines(&[(cx - arm, cy), (cx + arm, cy)], ink, stroke),
					ID_CLOSE => {
						graphics.lines(&[(cx - arm, cy - arm), (cx + arm, cy + arm)], ink, stroke);
						graphics.lines(&[(cx - arm, cy + arm), (cx + arm, cy - arm)], ink, stroke);
					}
					_ => {
						drop(graphics);
						state.under = color;
						text(hdc, label(id), &all, state.fonts.small, ink, center);
					}
				}
			}
			_ => {
				// Checkboxes and the update / new install choice.
				let radio = id == ID_UPDATE || id == ID_NEW;
				let size = px(18);
				let top = (height - size) / 2;
				let mark = RECT { left: 0, top, right: size, bottom: top + size };
				let radius = if radio { size / 2 } else { px(5) };
				let thin = px(1) as f32 * 1.5;
				let edge = mix(mix(0x41465A, DIM, hot), ACCENT, check);
				{
					let graphics = Gfx::new(hdc);
					let rim = if radio {
						graphics.fill_round(&mark, radius, FIELD);
						graphics.stroke_round(&mark, radius, edge, thin);
						// The dot grows from the middle.
						let dot = px(4) as f32 * check;
						let middle = size as f32 / 2.0;
						graphics.fill_soft(middle - dot, top as f32 + middle - dot, dot * 2.0, dot * 2.0, dot, ACCENT);
						edge
					} else {
						// The box fills, then the tick is drawn from its start.
						let full = mix(BORDER, ACCENT, on);
						graphics.fill_round(&mark, radius, mix(FIELD, full, check));
						graphics.stroke_round(&mark, radius, mix(edge, full, check), thin);
						let unit = size as f32 / 18.0;
						let at = |x: f32, y: f32| (x * unit, top as f32 + y * unit);
						let (a, b, c) = (at(4.5, 9.5), at(7.8, 12.6), at(13.5, 5.8));
						let span = |p: (f32, f32), q: (f32, f32)| ((q.0 - p.0).powi(2) + (q.1 - p.1).powi(2)).sqrt();
						let along = |p: (f32, f32), q: (f32, f32), part: f32| (p.0 + (q.0 - p.0) * part, p.1 + (q.1 - p.1) * part);
						let drawn = ((check - 0.35) / 0.65).clamp(0.0, 1.0) * (span(a, b) + span(b, c));
						if drawn > span(a, b) {
							graphics.lines(&[a, b, along(b, c, (drawn - span(a, b)) / span(b, c))], 0xFFFFFF, 2.0 * unit);
						} else if drawn > 0.0 {
							graphics.lines(&[a, along(a, b, drawn / span(a, b))], 0xFFFFFF, 2.0 * unit);
						}
						mix(edge, full, check)
					};
					if focus > 0.01 {
						graphics.stroke_round(&mark, radius, mix(rim, WHITE, focus), thin);
					}
				}
				let area = RECT { left: size + px(10), ..all };
				let caption = if id == ID_MIGRATE { migrate_label() } else { label(id).to_owned() };
				let appear = if id == ID_MIGRATE { state.source_in.value() } else { 1.0 };
				text(hdc, &caption, &area, state.fonts.text, mix(BG, mix(DIM, TEXT, on), appear), DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
			}
		}
	});
}

/// The system button animates its own state changes between two custom
/// draws, which would fight these animations: paint the buttons here.
static mut BUTTON_PROC: WNDPROC = None;

unsafe extern "system" fn button_proc(hwnd: HWND, message: u32, wparam: WPARAM, lparam: LPARAM) -> LRESULT {
	match message {
		WM_ERASEBKGND => return 1,
		WM_PAINT => {
			let mut paint: PAINTSTRUCT = std::mem::zeroed();
			let hdc = BeginPaint(hwnd, &mut paint);
			let mut client: RECT = std::mem::zeroed();
			GetClientRect(hwnd, &mut client);
			draw_control(GetDlgCtrlID(hwnd), hdc, &client);
			EndPaint(hwnd, &paint);
			return 0;
		}
		_ => {}
	}
	CallWindowProcW(BUTTON_PROC, hwnd, message, wparam, lparam)
}

// ---- animation -------------------------------------------------------

unsafe fn wake() {
	let state = app();
	if !state.ticking && !state.hwnd.is_null() {
		state.ticking = true;
		state.tick = Instant::now();
		// The message loop makes the frames, one per screen refresh. This
		// timer covers the time when Windows runs its own loop (dragging
		// the window, the folder dialog).
		SetTimer(state.hwnd, TIMER_ANIM, 15, None);
	}
}

/// One frame: repaints what moves, now, and stops when nothing does.
unsafe fn anim_tick(from_timer: bool) {
	let state = app();
	let hwnd = state.hwnd;
	if from_timer && state.loop_tick.elapsed() < Duration::from_millis(50) {
		return;
	}
	let began = Instant::now();
	let elapsed = state.tick.elapsed().as_secs_f32();
	state.tick = began;
	if !from_timer {
		state.loop_tick = began;
	}
	let mut busy = false;
	for id in CONTROLS {
		let moving = state.ctl[slot(id)].iter_mut().fold(false, |any, track| track.step() | any);
		if moving {
			RedrawWindow(item(id), null(), null_mut(), RDW_INVALIDATE | RDW_UPDATENOW);
			busy = true;
		}
	}
	let mut eye_moving = state.blink.is_some();
	for track in state.gaze.iter_mut().chain([&mut state.pupil, &mut state.smile, &mut state.glow]) {
		eye_moving |= track.step();
	}
	if eye_moving {
		if state.blink.is_some_and(|(start, twice)| blink_lid(start.elapsed().as_secs_f32() * 1000.0, twice).is_none()) {
			state.blink = None;
		}
		eye_refresh();
		busy = true;
	}
	let mut dirty = |area: RECT| {
		InvalidateRect(hwnd, &area, 0);
		busy = true;
	};
	if state.intro.step() {
		SetLayeredWindowAttributes(hwnd, 0, (state.intro.value() * 255.0) as u8, LWA_ALPHA);
		dirty(rect(0, 0, WIDTH, HEIGHT + spare()));
	}
	if state.news_in.step() {
		dirty(rect(0, 280, LEFT, (HEIGHT + spare()) - 280));
	}
	if state.note_in.step() {
		dirty(rect(COLUMN, NOTE_TOP + spare(), COLUMN_WIDTH, (HEIGHT + spare()) - NOTE_TOP + spare()));
	}
	if state.field.step() {
		dirty(rect(COLUMN - 2, 194 + spare(), 404, 44));
	}
	if state.source_in.step() {
		dirty(rect(COLUMN, migrate_top(), COLUMN_WIDTH, 52));
		RedrawWindow(item(ID_MIGRATE), null(), null_mut(), RDW_INVALIDATE | RDW_UPDATENOW);
	}
	let (x, y, w, h) = bounds(ID_INSTALL);
	if state.morph.step() {
		dirty(rect(x, y, w, h));
		RedrawWindow(item(ID_INSTALL), null(), null_mut(), RDW_INVALIDATE | RDW_UPDATENOW);
	}
	if state.phase == Phase::Working {
		// The bar closes 63% of the gap to the real progress every 70 ms.
		let gap = progress_part() - state.bar;
		if gap.abs() > 0.0005 {
			state.bar += gap * (1.0 - (-elapsed / 0.07).exp());
			dirty(rect(x, y, w, h));
		}
	}
	if state.path_in.step() {
		RedrawWindow(item(ID_PATH), null(), null_mut(), RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
		busy = true;
	}
	if state.lang.step() {
		RedrawWindow(hwnd, null(), null_mut(), RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
		busy = true;
	}
	UpdateWindow(hwnd);
	if state.frame_log.is_some() && busy {
		state.frames.push((elapsed * 1000.0, began.elapsed().as_secs_f32() * 1000.0));
	}
	if !busy {
		KillTimer(hwnd, TIMER_ANIM);
		state.ticking = false;
	}
}

/// Development: the window animates by itself for six seconds, then the
/// frame times go to `--frame-log`.
unsafe fn stress_step() {
	let state = app();
	state.stress += 1;
	SendMessageW(item(ID_TG), BM_SETCHECK, (state.stress % 2) as WPARAM, 0);
	SendMessageW(item(ID_DESKTOP), BM_SETCHECK, (state.stress / 2 % 2) as WPARAM, 0);
	state.force = (state.stress % 3) as u8;
	state.eye_live = true;
	eye_follow(POINT { x: (state.stress * 97 % 780) as i32, y: (state.stress * 53 % 490) as i32 });
	if state.stress % 5 == 0 {
		state.blink = Some((Instant::now(), state.stress % 10 == 0));
		wake();
	}
	if state.stress % 4 == 0 {
		command(ID_LANG);
	}
	if state.stress % 6 == 0 {
		state.note = if state.note_shown { Note::None } else { Note::Running };
		sync();
	}
	for id in [ID_INSTALL, ID_CLOSE] {
		InvalidateRect(item(id), null(), 0);
	}
	if state.stress > 24 {
		DestroyWindow(state.hwnd);
	}
}

unsafe fn write_frame_log() {
	let state = app();
	let Some(path) = &state.frame_log else { return };
	// The first frame after a rest measures the rest, not the frame.
	let frames: Vec<(f32, f32)> = state.frames.iter().copied().filter(|&(gap, _)| gap < 100.0).collect();
	let count = frames.len().max(1) as f32;
	let worst = |pick: fn(&(f32, f32)) -> f32| frames.iter().map(pick).fold(0.0f32, f32::max);
	let mean = |pick: fn(&(f32, f32)) -> f32| frames.iter().map(pick).sum::<f32>() / count;
	let late = frames.iter().filter(|&&(gap, _)| gap > mean(|f| f.0) * 1.5).count();
	let mut work: Vec<f32> = frames.iter().map(|frame| frame.1).collect();
	work.sort_by(f32::total_cmp);
	let percentile = |part: f32| work.get(((work.len() as f32 * part) as usize).min(work.len().saturating_sub(1))).copied().unwrap_or(0.0);
	let report = format!(
		"frames {}\ninterval ms: mean {:.2} worst {:.2}\nwork ms: mean {:.2} p95 {:.2} p99 {:.2} worst {:.2}\nframes later than 1.5 intervals: {}\n",
		frames.len(),
		mean(|f| f.0),
		worst(|f| f.0),
		mean(|f| f.1),
		percentile(0.95),
		percentile(0.99),
		worst(|f| f.1),
		late,
	);
	let _ = std::fs::write(path, report);
}

// ---- controls --------------------------------------------------------

unsafe fn item(id: i32) -> HWND {
	GetDlgItem(app().hwnd, id)
}

unsafe fn checked(id: i32) -> bool {
	SendMessageW(item(id), BM_GETCHECK, 0, 0) == BST_CHECKED as isize
}

unsafe fn set_text(id: i32, value: &str) {
	SetWindowTextW(item(id), wide(value).as_ptr());
}

unsafe fn path_text() -> String {
	let mut buffer = [0u16; 1024];
	GetWindowTextW(item(ID_PATH), buffer.as_mut_ptr(), buffer.len() as i32);
	from_wide(&buffer).trim().trim_matches('"').to_owned()
}

unsafe fn create(class: &str, id: i32, style: u32, check: bool) {
	let state = app();
	let (x, y, w, h) = bounds(id);
	let handle = CreateWindowExW(
		0,
		wide(class).as_ptr(),
		wide(label(id)).as_ptr(),
		WS_CHILD | WS_VISIBLE | style,
		px(x),
		px(y),
		px(w),
		px(h),
		state.hwnd,
		id as isize as HMENU,
		GetModuleHandleW(null()),
		null(),
	);
	SendMessageW(handle, WM_SETFONT, state.fonts.text as WPARAM, 0);
	if class == "BUTTON" {
		let old = SetWindowLongPtrW(handle, GWLP_WNDPROC, button_proc as *const () as isize);
		BUTTON_PROC = std::mem::transmute::<isize, WNDPROC>(old);
	}
	if check {
		SendMessageW(handle, BM_SETCHECK, BST_CHECKED as WPARAM, 0);
	}
}

unsafe fn create_controls(args: &Args) {
	let state = app();
	let button = WS_TABSTOP | BS_PUSHBUTTON as u32;
	let checkbox = WS_TABSTOP | BS_AUTOCHECKBOX as u32;
	let radio = BS_AUTORADIOBUTTON as u32;
	if state.uninstall {
		create("BUTTON", ID_DATA, checkbox, args.remove_data);
	} else {
		if state.existing.is_some() {
			create("BUTTON", ID_UPDATE, radio | WS_TABSTOP | WS_GROUP, state.update_mode);
			create("BUTTON", ID_NEW, radio, !state.update_mode);
		}
		// Shown when another client with accounts is found.
		create("BUTTON", ID_MIGRATE, checkbox, false);
		create("BUTTON", ID_SOURCE, button, false);
		create("EDIT", ID_PATH, WS_TABSTOP | WS_GROUP | ES_AUTOHSCROLL as u32, false);
		create("BUTTON", ID_BROWSE, button, false);
		create("BUTTON", ID_DESKTOP, checkbox, !args.no_desktop);
		create("BUTTON", ID_START, checkbox, !args.no_start_menu);
		create("BUTTON", ID_TG, checkbox, !args.no_tg);
		create("BUTTON", ID_RUN, checkbox, !args.no_run);
		show_path();
	}
	create("BUTTON", ID_INSTALL, WS_TABSTOP | BS_DEFPUSHBUTTON as u32, false);
	create("BUTTON", ID_LANG, button, false);
	create("BUTTON", ID_MIN, button, false);
	create("BUTTON", ID_CLOSE, button, false);
	sync();
	SetFocus(item(ID_INSTALL));
	// A plain window starts with focus rings on; a dialog hides them until Tab.
	SendMessageW(state.hwnd, WM_CHANGEUISTATE, (UIS_INITIALIZE | (UISF_HIDEFOCUS | UISF_HIDEACCEL) << 16) as WPARAM, 0);
}

/// The folder field follows the update / new install choice.
unsafe fn show_path() {
	let state = app();
	let path = match (&state.existing, state.update_mode) {
		(Some(existing), true) => existing.clone(),
		_ => state.new_dir.clone(),
	};
	// A new path fades in instead of blinking.
	if IsWindowVisible(state.hwnd) != 0 && path_text() != path.to_string_lossy() {
		state.path_in.play(NORMAL);
	}
	SetWindowTextW(item(ID_PATH), wide_path(&path).as_ptr());
	SendMessageW(item(ID_PATH), EM_SETREADONLY, state.update_mode as WPARAM, 0);
	EnableWindow(item(ID_BROWSE), !state.update_mode as i32);
}

/// Full paths as tooltips over the places that shorten them.
unsafe fn sync_tips() {
	use windows_sys::Win32::UI::Controls::{
		TTF_IDISHWND, TTF_SUBCLASS, TTM_ADDTOOLW, TTM_DELTOOLW, TTM_GETTOOLCOUNT, TTM_SETMAXTIPWIDTH, TTS_ALWAYSTIP,
		TTS_NOPREFIX, TTTOOLINFOW,
	};
	let state = app();
	if state.tips.is_null() {
		let class = wide("tooltips_class32");
		state.tips = CreateWindowExW(
			WS_EX_TOPMOST,
			class.as_ptr(),
			null(),
			WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
			0,
			0,
			0,
			0,
			state.hwnd,
			null_mut(),
			GetModuleHandleW(null()),
			null(),
		);
	}
	// A long path wraps inside the tooltip.
	SendMessageW(state.tips, TTM_SETMAXTIPWIDTH, 0, px(560) as isize);
	let (found, found_area) = match &state.existing {
		_ if state.uninstall => (state.target.to_string_lossy().into_owned(), rect(COLUMN, 196, COLUMN_WIDTH, 40)),
		Some(existing) => (existing.to_string_lossy().into_owned(), rect(COLUMN, 76, COLUMN_WIDTH, 22)),
		None => (String::new(), rect(0, 0, 0, 0)),
	};
	let source = match state.sources.get(state.source) {
		Some(source) if migrate_shown() => backslashes(&source.root.join("tdata")).to_string_lossy().into_owned(),
		_ => String::new(),
	};
	let field = item(ID_PATH);
	let typed = if field.is_null() { String::new() } else { path_text() };
	let none = TTF_SUBCLASS;
	for (id, flags, area, value) in [
		(1, none, found_area, &found),
		(2, none, rect(COLUMN + 28, migrate_top() + 26, COLUMN_WIDTH - 28, 18), &source),
		(field as usize, none | TTF_IDISHWND, rect(0, 0, 0, 0), &typed),
	] {
		let mut value_wide = wide(value);
		let tool = TTTOOLINFOW {
			cbSize: size_of::<TTTOOLINFOW>() as u32,
			uFlags: flags,
			hwnd: state.hwnd,
			uId: id,
			rect: area,
			hinst: null_mut(),
			lpszText: value_wide.as_mut_ptr(),
			lParam: 0,
			lpReserved: null_mut(),
		};
		SendMessageW(state.tips, TTM_DELTOOLW, 0, &tool as *const TTTOOLINFOW as isize);
		if !value.is_empty() {
			SendMessageW(state.tips, TTM_ADDTOOLW, 0, &tool as *const TTTOOLINFOW as isize);
		}
	}
	if state.poke.as_deref() == Some("tips") {
		// Development: a screenshot cannot hover.
		let count = SendMessageW(state.tips, TTM_GETTOOLCOUNT, 0, 0);
		crate::log_to(&state.log, &format!("tips {count}: [{found}] [{source}] [{typed}]"));
	}
}

/// Brings labels, enabled states and visibility in line with the state.
unsafe fn sync() {
	let state = app();
	let working = state.phase == Phase::Working;
	let locked = working || state.phase == Phase::Done;
	for id in [ID_PATH, ID_DESKTOP, ID_START, ID_TG, ID_RUN, ID_UPDATE, ID_NEW, ID_DATA] {
		EnableWindow(item(id), !locked as i32);
	}
	EnableWindow(item(ID_BROWSE), (!locked && !state.update_mode) as i32);
	let movable = migrate_verdict() != Verdict::TooNew;
	if !movable && checked(ID_MIGRATE) {
		SendMessageW(item(ID_MIGRATE), BM_SETCHECK, 0, 0);
		if matches!(state.note, Note::Migrate) {
			state.note = Note::None;
		}
	}
	EnableWindow(item(ID_MIGRATE), (!locked && movable) as i32);
	EnableWindow(item(ID_SOURCE), !locked as i32);
	ShowWindow(item(ID_MIGRATE), if migrate_shown() { SW_SHOW } else { SW_HIDE });
	ShowWindow(item(ID_SOURCE), if migrate_shown() && state.sources.len() > 1 { SW_SHOW } else { SW_HIDE });
	set_text(ID_MIGRATE, &migrate_label());
	EnableWindow(item(ID_INSTALL), (state.phase != Phase::Loading) as i32);
	ShowWindow(item(ID_INSTALL), if working { SW_HIDE } else { SW_SHOW });
	state.morph.aim(working as u8 as f32, SLOW);
	let noted = !matches!(state.note, Note::None);
	if noted && !state.note_shown {
		state.note_in.play(SLOW);
	}
	state.note_shown = noted;
	for id in [ID_INSTALL, ID_DESKTOP, ID_START, ID_TG, ID_RUN, ID_UPDATE, ID_NEW, ID_DATA, ID_BROWSE, ID_LANG, ID_MIN, ID_CLOSE, ID_SOURCE] {
		set_text(id, label(id));
	}
	sync_tips();
	RedrawWindow(state.hwnd, null(), null_mut(), RDW_INVALIDATE | RDW_ALLCHILDREN);
}

unsafe fn make_fonts(dpi: i32) -> Fonts {
	let font = |size: i32, weight: i32, face: &str| {
		CreateFontW(
			-(size * dpi / 96),
			0,
			0,
			0,
			weight,
			0,
			0,
			0,
			DEFAULT_CHARSET as _,
			0,
			0,
			CLEARTYPE_QUALITY as _,
			0,
			wide(face).as_ptr(),
		)
	};
	Fonts {
		title: font(26, 600, "Segoe UI"),
		text: font(14, 400, "Segoe UI"),
		small: font(12, 400, "Segoe UI"),
		button: font(15, 600, "Segoe UI"),
		mono: font(10, 700, "Consolas"),
	}
}

unsafe fn relayout() {
	let state = app();
	for id in CONTROLS {
		let handle = item(id);
		if !handle.is_null() {
			let (x, y, w, h) = bounds(id);
			MoveWindow(handle, px(x), px(y), px(w), px(h), 0);
			SendMessageW(handle, WM_SETFONT, state.fonts.text as WPARAM, 0);
		}
	}
}

// ---- actions ---------------------------------------------------------

fn post(hwnd: isize, message: u32, wparam: usize, lparam: isize) {
	unsafe { PostMessageW(hwnd as HWND, message, wparam, lparam) };
}

unsafe fn load_feed() {
	let state = app();
	state.phase = Phase::Loading;
	state.note = Note::None;
	let hwnd = state.hwnd as isize;
	let (may_update, log) = (state.may_update, state.log.clone());
	std::thread::spawn(move || {
		let (result, setup) = match job::fetch_feed() {
			Ok((release, setup)) => (Ok(release), setup),
			Err(error) => (Err(error), None),
		};
		// A newer installer takes over before anything is offered to the
		// user. If that fails for any reason, this one carries on.
		if let Some(setup) = setup.filter(|setup| may_update && setup.version > crate::update::VERSION) {
			post(hwnd, WM_SELF, 0, 0);
			match crate::update::start(&setup, Some(RUSSIAN.load(Ordering::Relaxed))) {
				Ok(child) => {
					crate::log_to(&log, &format!("continuing in installer {}", setup.version));
					crate::update::wait_shown(&child);
					return post(hwnd, WM_SELF, 1, 0);
				}
				Err(reason) => crate::log_to(&log, &format!("self-update skipped: {reason}")),
			}
		}
		let version = result.as_ref().ok().map(|release| release.version);
		post(hwnd, WM_FEED, 0, Box::into_raw(Box::new(result)) as isize);
		if let Some(version) = version {
			for (index, language) in ["ru", "en"].into_iter().enumerate() {
				let news = job::fetch_news(version, language);
				post(hwnd, WM_NEWS, index, Box::into_raw(Box::new(news)) as isize);
			}
		}
	});
}

/// A folder that already holds something else gets a Whitegram subfolder.
fn target_dir(typed: &Path) -> PathBuf {
	// An empty folder, or one left by an uninstall that kept tdata, is used as is.
	let foreign = !typed.join(install::EXE).exists()
		&& !typed.join("tdata").is_dir()
		&& !typed.file_name().is_some_and(|name| name.eq_ignore_ascii_case("Whitegram"))
		&& std::fs::read_dir(typed).is_ok_and(|mut entries| entries.next().is_some());
	if foreign { typed.join("Whitegram") } else { typed.to_path_buf() }
}

unsafe fn begin_work() {
	let state = app();
	state.phase = Phase::Working;
	state.note = Note::None;
	state.stage = Stage::Download;
	state.progress = Arc::new(Progress::default());
	state.speed = 0.0;
	state.bar = 0.0;
	state.sample = (Instant::now(), 0);
	SetTimer(state.hwnd, TIMER_PROGRESS, 120, None);
	eye_react(Mood::Focus);
	sync();
}

unsafe fn start_install() {
	let state = app();
	let typed = PathBuf::from(path_text());
	if !typed.is_absolute() || typed.parent().is_none() {
		state.note = Note::BadPath;
		return sync();
	}
	let dir = target_dir(&typed);
	SetWindowTextW(item(ID_PATH), wide_path(&dir).as_ptr());
	if install::running_in(&dir) {
		state.note = Note::Running;
		return sync();
	}
	let source = (migrate_shown() && checked(ID_MIGRATE)).then(|| state.sources[state.source].clone());
	if let Some(source) = &source {
		// Checked before anything is downloaded; the copy checks again.
		if migrate::running(source) {
			state.note = Note::SourceRunning;
			return sync();
		}
		if migrate::has_data(&dir) {
			state.note = Note::HasData;
			return sync();
		}
	}
	let job = Job {
		options: Options {
			dir,
			desktop: checked(ID_DESKTOP),
			start_menu: checked(ID_START),
			tg: checked(ID_TG),
		},
		release: state.release.clone(),
		package: state.package.clone(),
	};
	begin_work();
	let hwnd = state.hwnd as isize;
	let progress = state.progress.clone();
	std::thread::spawn(move || {
		let result = job::run(&job, &progress, &|stage| post(hwnd, WM_STAGE, stage as usize, 0));
		// Before the first start, so the client finds the accounts.
		let moved = match (&result, source) {
			(Ok(version), Some(source)) => {
				post(hwnd, WM_STAGE, Stage::Migrate as usize, 0);
				Some(migrate::copy(&source, &job.options.dir, Some(*version), &progress).map(|()| source.name))
			}
			_ => None,
		};
		post(hwnd, WM_DONE, 0, Box::into_raw(Box::new((result, job.options.dir, moved))) as isize);
	});
}

unsafe fn start_uninstall() {
	let state = app();
	if install::running_in(&state.target) {
		state.note = Note::Running;
		return sync();
	}
	let (dir, data) = (state.target.clone(), checked(ID_DATA));
	begin_work();
	state.stage = Stage::Install;
	let hwnd = state.hwnd as isize;
	std::thread::spawn(move || {
		let result = install::uninstall(&dir, data).map_err(|error| Fail::Io(error.to_string()));
		post(hwnd, WM_REMOVED, 0, Box::into_raw(Box::new(result)) as isize);
	});
}

unsafe fn finish_work(phase: Phase, note: Note) {
	let state = app();
	KillTimer(state.hwnd, TIMER_PROGRESS);
	state.phase = phase;
	state.note = note;
	eye_react(match (&state.phase, &state.note) {
		(Phase::Done, _) => Mood::Pleased,
		(_, Note::None) => Mood::Calm,
		_ => Mood::Startled,
	});
	sync();
	SetFocus(item(ID_INSTALL));
}

unsafe fn command(id: i32) {
	let state = app();
	match id {
		ID_INSTALL => match state.phase {
			Phase::Done => {
				DestroyWindow(state.hwnd);
			}
			Phase::NoFeed => {
				load_feed();
				sync();
			}
			Phase::Ready | Phase::Failed if state.uninstall => start_uninstall(),
			Phase::Ready | Phase::Failed => start_install(),
			_ => {}
		},
		ID_BROWSE => {
			let _com = shell::Apartment::enter();
			if let Some(folder) = shell::pick_folder(state.hwnd) {
				state.new_dir = target_dir(&folder);
				show_path();
			}
		}
		ID_UPDATE | ID_NEW => {
			if !state.update_mode {
				state.new_dir = PathBuf::from(path_text());
			}
			let was = migrate_shown();
			state.update_mode = id == ID_UPDATE;
			if migrate_shown() != was {
				// The block comes and goes with the choice.
				state.source_in.play(SLOW);
				if !migrate_shown() && matches!(state.note, Note::Migrate | Note::SourceRunning | Note::HasData) {
					state.note = Note::None;
				}
			}
			show_path();
			sync();
		}
		ID_MIGRATE | ID_SOURCE => {
			if id == ID_SOURCE {
				state.source = (state.source + 1) % state.sources.len().max(1);
				state.source_in.play(NORMAL);
			}
			let explained = matches!(state.note, Note::Migrate | Note::SourceRunning | Note::HasData);
			if checked(ID_MIGRATE) {
				state.note = Note::Migrate;
			} else if explained {
				state.note = Note::None;
			}
			sync();
		}
		ID_LANG => {
			RUSSIAN.fetch_xor(true, Ordering::Relaxed);
			state.lang.play(NORMAL);
			sync();
		}
		ID_MIN => {
			ShowWindow(state.hwnd, SW_MINIMIZE);
		}
		ID_CLOSE => {
			SendMessageW(state.hwnd, WM_CLOSE, 0, 0);
		}
		_ => {}
	}
}

unsafe fn progress_tick() {
	let state = app();
	let received = state.progress.received.load(Ordering::Relaxed);
	let elapsed = state.sample.0.elapsed().as_secs_f64();
	if elapsed >= 0.5 {
		let now = (received - state.sample.1.min(received)) as f64 / elapsed;
		state.speed = if state.speed > 0.0 { state.speed * 0.6 + now * 0.4 } else { now };
		state.sample = (Instant::now(), received);
	}
	// The frame timer moves the bar; without animations it jumps here.
	if state.motion {
		wake();
	} else {
		state.bar = progress_part();
	}
	let (x, y, w, h) = bounds(ID_INSTALL);
	InvalidateRect(state.hwnd, &rect(x, y, w, h), 0);
}

/// Milliseconds since this process was created.
unsafe fn process_age_ms() -> u64 {
	let zero = FILETIME { dwLowDateTime: 0, dwHighDateTime: 0 };
	let (mut created, mut exited, mut kernel, mut user, mut now) = (zero, zero, zero, zero, zero);
	GetProcessTimes(GetCurrentProcess(), &mut created, &mut exited, &mut kernel, &mut user);
	GetSystemTimeAsFileTime(&mut now);
	let ticks = |time: FILETIME| ((time.dwHighDateTime as u64) << 32) | time.dwLowDateTime as u64;
	ticks(now).saturating_sub(ticks(created)) / 10_000
}

unsafe fn save_png(hwnd: HWND, path: &Path) -> bool {
	const PNG_ENCODER: GUID = GUID {
		data1: 0x557CF406,
		data2: 0x1A04,
		data3: 0x11D3,
		data4: [0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E],
	};
	const PW_RENDERFULLCONTENT: u32 = 2;
	// Off-screen children paint lazily: make them draw before the capture.
	RedrawWindow(hwnd, null(), null_mut(), RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
	let mut client: RECT = std::mem::zeroed();
	GetClientRect(hwnd, &mut client);
	let screen = GetDC(hwnd);
	let memory = CreateCompatibleDC(screen);
	let bitmap = CreateCompatibleBitmap(screen, client.right, client.bottom);
	let old = SelectObject(memory, bitmap);
	let printed = PrintWindow(hwnd, memory, PW_RENDERFULLCONTENT) != 0;
	// The compositor may not have a frame yet: a black pixel means "try again".
	// The window clips its children, so a child that has not painted yet is black too.
	let painted = |id: i32| {
		let child = item(id);
		let mut area: RECT = std::mem::zeroed();
		if child.is_null() || GetWindowRect(child, &mut area) == 0 {
			return true;
		}
		let mut corner = windows_sys::Win32::Foundation::POINT { x: area.left, y: area.top };
		ScreenToClient(hwnd, &mut corner);
		GetPixel(memory, corner.x + 1, corner.y + 1) != 0
	};
	let ready = printed && GetPixel(memory, 24, 24) != 0 && CONTROLS.into_iter().all(painted);
	SelectObject(memory, old);
	if ready {
		let mut image = null_mut();
		GdipCreateBitmapFromHBITMAP(bitmap, null_mut(), &mut image);
		GdipSaveImageToFile(image as *mut GpImage, wide_path(path).as_ptr(), &PNG_ENCODER, null());
		GdipDisposeImage(image as *mut GpImage);
	}
	DeleteObject(bitmap);
	DeleteDC(memory);
	ReleaseDC(hwnd, screen);
	ready
}

unsafe extern "system" fn window_proc(hwnd: HWND, message: u32, wparam: WPARAM, lparam: LPARAM) -> LRESULT {
	if APP.is_null() || app().hwnd.is_null() {
		return DefWindowProcW(hwnd, message, wparam, lparam);
	}
	let state = app();
	match message {
		WM_ERASEBKGND => return 1,
		WM_PAINT => {
			let mut paint: PAINTSTRUCT = std::mem::zeroed();
			let hdc = BeginPaint(hwnd, &mut paint);
			let mut client: RECT = std::mem::zeroed();
			GetClientRect(hwnd, &mut client);
			if !state.eye_cache.is_null() && inside(&paint.rcPaint, &state.eye_area) {
				// Only the eye changed: its bitmap is the buffer.
				paint_eye(hdc);
			} else {
				buffered(hdc, &client, |memory, _, height| paint_window(memory, height, &paint.rcPaint));
			}
			EndPaint(hwnd, &paint);
			if let Some(path) = state.measure.take() {
				let _ = std::fs::write(path, process_age_ms().to_string());
				DestroyWindow(hwnd);
			}
			return 0;
		}
		WM_NCHITTEST => {
			// The whole background drags the window.
			let hit = DefWindowProcW(hwnd, message, wparam, lparam);
			return if hit == HTCLIENT as isize { HTCAPTION as isize } else { hit };
		}
		WM_NOTIFY => {
			let header = &*(lparam as *const NMCUSTOMDRAW);
			// The tooltip window sends NM_CUSTOMDRAW too, with ids that are not controls.
			let id = header.hdr.idFrom as i32;
			if header.hdr.code == NM_CUSTOMDRAW && CONTROLS.contains(&id) && header.hdr.hwndFrom == item(id) {
				// Skipping the first stage skips the rest of the default
				// painting, so the control is drawn whole on whichever comes.
				if matches!(header.dwDrawStage, CDDS_PREERASE | CDDS_PREPAINT) {
					draw_control(header.hdr.idFrom as i32, header.hdc, &header.rc);
					return CDRF_SKIPDEFAULT as isize;
				}
			}
		}
		WM_CTLCOLOREDIT | WM_CTLCOLORSTATIC => {
			let hdc = wparam as HDC;
			let readonly = message == WM_CTLCOLORSTATIC;
			let ink = mix(FIELD, if readonly { DIM } else { TEXT }, state.path_in.value());
			SetTextColor(hdc, colorref(ink));
			SetBkColor(hdc, colorref(FIELD));
			return state.field_brush as isize;
		}
		WM_COMMAND => {
			// Only clicks: 0 is BN_CLICKED, and the edit box sends other codes.
			let (id, code) = ((wparam & 0xFFFF) as i32, ((wparam >> 16) & 0xFFFF) as u32);
			if code == 0 {
				command(id);
			} else if id == ID_PATH && code == EN_CHANGE && !state.tips.is_null() {
				sync_tips();
			} else if id == ID_PATH && (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
				state.field.aim((code == EN_SETFOCUS) as u8 as f32, NORMAL);
			}
			return 0;
		}
		WM_TIMER if wparam == TIMER_PROGRESS => progress_tick(),
		WM_TIMER if wparam == TIMER_ANIM => anim_tick(true),
		WM_TIMER if wparam == TIMER_EYE => eye_timer(),
		WM_TIMER if wparam == TIMER_GAZE => {
			let (area, turn) = (state.eye_area, state.started.elapsed().as_secs_f32());
			let wave = |turn: f32| (turn % 2.0 - 1.0).abs() * 2.0 - 1.0;
			let x = (area.left + area.right) / 2 + (wave(turn * 0.8) * px(330) as f32) as i32;
			let y = (area.top + area.bottom) / 2 + (wave(turn * 0.5) * px(180) as f32) as i32;
			eye_follow(POINT { x, y });
		}
		// The window is not the active one or is minimized: the eye rests.
		WM_ACTIVATE => {
			if wparam & 0xFFFF != 0 && wparam >> 16 == 0 {
				eye_start();
			} else {
				eye_stop();
			}
		}
		// Comes for every move of the mouse, over the controls too.
		WM_SETCURSOR if state.eye_live => {
			let mut point: POINT = std::mem::zeroed();
			GetCursorPos(&mut point);
			ScreenToClient(hwnd, &mut point);
			eye_follow(point);
		}
		WM_TIMER if wparam == TIMER_SHOT && state.stress > 0 => stress_step(),
		WM_TIMER if wparam == TIMER_SHOT => {
			let waited = state.started.elapsed().as_millis();
			let frozen = FREEZE.load(Ordering::Relaxed) != u32::MAX;
			let received = state.progress.received.load(Ordering::Relaxed);
			let half = received > 0 && received * 2 >= state.progress.total.load(Ordering::Relaxed);
			match (state.auto, &state.phase) {
				(1, Phase::Ready) => {
					state.auto = 2;
					command(ID_INSTALL);
				}
				(2, Phase::Working) if half || state.uninstall || frozen => {
					if let Some(path) = &state.screenshot {
						let name = format!("{}-progress.png", path.file_stem().unwrap_or_default().to_string_lossy());
						if save_png(hwnd, &path.with_file_name(name)) {
							state.auto = 3;
							// A frozen frame of the morph is all that was wanted.
							state.progress.cancel.store(frozen, Ordering::Relaxed);
						}
					}
				}
				(0, phase) if *phase != Phase::Loading && state.poke.is_some() => {
					match state.poke.take().as_deref() {
						Some("check") => {
							SendMessageW(item(ID_TG), BM_SETCHECK, !checked(ID_TG) as WPARAM, 0);
						}
						// As with one other client found.
						Some("one") => {
							state.sources.truncate(1);
							sync();
						}
						Some("hot") => state.force = 1,
						Some("down") => state.force = 2,
						Some("lang") => command(ID_LANG),
						Some("tab") => {
							PostMessageW(item(ID_INSTALL), WM_KEYDOWN, VK_TAB as WPARAM, 0);
						}
						Some("news") => {
							let lines = ["Первая строка списка", "Вторая строка, подлиннее первой", "Третья строка"];
							state.news[0] = lines.map(str::to_owned).to_vec();
							state.news[1] = state.news[0].clone();
							state.news_in.play(NORMAL + STAGGER * 3);
						}
						// Stay open and idle, to measure the CPU at rest.
						Some("idle") => {
							KillTimer(hwnd, TIMER_SHOT);
						}
						// The same with the eye alive, though the window is not active.
						Some("eye") => {
							KillTimer(hwnd, TIMER_SHOT);
							eye_start();
						}
						// And with a made-up cursor that never stops.
						Some("gaze") => {
							KillTimer(hwnd, TIMER_SHOT);
							eye_start();
							SetTimer(hwnd, TIMER_GAZE, 16, None);
						}
						// look:lid,x,y,pupil,smile,glow in hundredths - one fixed look of the eye.
						Some(look) if look.starts_with("look:") => {
							// In hundredths: parsing fractions would cost 30 KB of exe.
							let part: Vec<f32> = look[5..].split(',').filter_map(|value| value.parse::<i32>().ok()).map(|value| value as f32 / 100.0).collect();
							if let [lid, x, y, pupil, smile, glow] = part[..] {
								state.eye_fixed = Some(Look { lid, x, y, pupil, smile, breath: 0, glow });
								eye_refresh();
							}
						}
						_ => {}
					}
					RedrawWindow(hwnd, null(), null_mut(), RDW_INVALIDATE | RDW_ALLCHILDREN);
					state.started = Instant::now() - Duration::from_millis(1100);
				}
				// The press was refused (Whitegram is running): shoot the message.
				(2, Phase::Ready) => state.auto = 4,
				(1..=3, Phase::Loading | Phase::Ready | Phase::Working) if waited < 300_000 => {}
				(_, phase) if (*phase != Phase::Loading && waited > 1500) || waited > 12_000 => {
					let saved = state.screenshot.as_deref().is_some_and(|path| save_png(hwnd, path));
					if saved || waited > 20_000 {
						KillTimer(hwnd, TIMER_SHOT);
						DestroyWindow(hwnd);
					}
				}
				_ => {}
			}
		}
		WM_SELF if wparam == 0 => {
			state.updating = true;
			sync();
			InvalidateRect(item(ID_INSTALL), null(), 0);
		}
		WM_SELF => {
			DestroyWindow(hwnd);
		}
		WM_SOURCES => {
			state.sources = *Box::from_raw(lparam as *mut Vec<Source>);
			state.source = 0;
			state.searched = true;
			state.source_in.play(SLOW);
			if migrate_shown() {
				// Asked for on the command line: ticked, and said what it means.
				if state.import.is_some() && migrate_verdict() != Verdict::TooNew && state.phase != Phase::Working {
					SendMessageW(item(ID_MIGRATE), BM_SETCHECK, BST_CHECKED as WPARAM, 0);
					state.note = Note::Migrate;
				}
			}
			sync();
		}
		WM_FEED => {
			state.updating = false;
			match *Box::from_raw(lparam as *mut Result<Release, Fail>) {
				Ok(release) => {
					state.release = Some(release);
					state.phase = Phase::Ready;
				}
				Err(error) => {
					state.phase = Phase::NoFeed;
					state.note = Note::Fail(error);
					eye_react(Mood::Startled);
				}
			}
			sync();
		}
		WM_NEWS => {
			let index = wparam.min(1);
			state.news[index] = *Box::from_raw(lparam as *mut Vec<String>);
			if index == !RUSSIAN.load(Ordering::Relaxed) as usize && !state.news[index].is_empty() {
				state.news_in.play(NORMAL + STAGGER * state.news[index].len() as u32);
			}
			InvalidateRect(hwnd, null(), 0);
		}
		WM_STAGE => {
			state.stage = [Stage::Download, Stage::Verify, Stage::Unpack, Stage::Install, Stage::Migrate][wparam.min(4)];
			InvalidateRect(hwnd, null(), 0);
		}
		WM_DONE => {
			type Done = (Result<u32, Fail>, PathBuf, Option<Result<String, Stop>>);
			let (result, dir, moved) = *Box::from_raw(lparam as *mut Done);
			match result {
				// The window was closed while the accounts were being copied.
				Ok(_) if moved == Some(Err(Stop::Cancelled)) => {
					DestroyWindow(hwnd);
				}
				Ok(version) => {
					// A transfer that failed is said before the client starts.
					let run = checked(ID_RUN) && !matches!(moved, Some(Err(_)));
					finish_work(Phase::Done, Note::Installed(version, moved));
					if run {
						install::launch(&dir);
						DestroyWindow(hwnd);
					}
				}
				Err(Fail::Cancelled) => {
					DestroyWindow(hwnd);
				}
				Err(Fail::Running) => finish_work(Phase::Ready, Note::Running),
				Err(error) => finish_work(Phase::Failed, Note::Fail(error)),
			}
		}
		WM_REMOVED => match *Box::from_raw(lparam as *mut Result<(), Fail>) {
			Ok(()) => finish_work(Phase::Done, Note::Removed),
			Err(error) => finish_work(Phase::Failed, Note::Fail(error)),
		},
		WM_DPICHANGED => {
			state.dpi = (wparam & 0xFFFF) as i32;
			for font in [state.fonts.title, state.fonts.text, state.fonts.small, state.fonts.button, state.fonts.mono] {
				DeleteObject(font);
			}
			state.fonts = make_fonts(state.dpi);
			DeleteObject(state.eye_cache);
			state.eye_cache = null_mut();
			let suggested = &*(lparam as *const RECT);
			SetWindowPos(
				hwnd,
				null_mut(),
				suggested.left,
				suggested.top,
				suggested.right - suggested.left,
				suggested.bottom - suggested.top,
				SWP_NOZORDER | SWP_NOACTIVATE,
			);
			relayout();
			RedrawWindow(hwnd, null(), null_mut(), RDW_INVALIDATE | RDW_ALLCHILDREN);
			return 0;
		}
		WM_CLOSE => {
			if state.phase != Phase::Working {
				DestroyWindow(hwnd);
			} else if state.stage != Stage::Install {
				// The worker stops at its next check and reports Cancelled.
				state.progress.cancel.store(true, Ordering::Relaxed);
			}
			return 0;
		}
		WM_DESTROY => {
			state.ticking = false;
			write_frame_log();
			PostQuitMessage(0);
			return 0;
		}
		_ => {}
	}
	DefWindowProcW(hwnd, message, wparam, lparam)
}

pub fn run(args: &Args) -> i32 {
	unsafe {
		let russian = match args.lang.as_deref() {
			Some(lang) => lang.eq_ignore_ascii_case("ru"),
			// Russian, Ukrainian, Belarusian, Kazakh: primary language ids.
			None => [0x19, 0x22, 0x23, 0x3F].contains(&(GetUserDefaultUILanguage() & 0x3FF)),
		};
		RUSSIAN.store(russian, Ordering::Relaxed);

		let mut token = 0usize;
		let input = GdiplusStartupInput {
			GdiplusVersion: 1,
			DebugEventCallback: 0,
			SuppressBackgroundThread: 0,
			SuppressExternalCodecs: 0,
		};
		GdiplusStartup(&mut token, &input, null_mut());

		let existing = if args.uninstall { None } else { install::find_existing().map(|found| backslashes(&found)) };
		let default = install::default_dir();
		// "Next to" an install in the default folder needs another name.
		let new_dir = match &existing {
			Some(found) if same_path(found, &default) => default.with_file_name("Whitegram 2"),
			_ => default,
		};
		// Accounts are brought into a new install only.
		// Development: as on a computer without Whitegram.
		let existing = existing.filter(|_| !args.fresh);
		let now = Instant::now();
		let state = Box::new(App {
			hwnd: null_mut(),
			uninstall: args.uninstall,
			dpi: 96,
			fonts: Fonts { title: null_mut(), text: null_mut(), small: null_mut(), button: null_mut(), mono: null_mut() },
			field_brush: CreateSolidBrush(colorref(FIELD)),
			phase: if args.uninstall || args.package.is_some() { Phase::Ready } else { Phase::Loading },
			note: Note::None,
			release: None,
			news: [Vec::new(), Vec::new()],
			update_mode: existing.is_some(),
			existing,
			new_dir: backslashes(&args.dir.clone().filter(|_| !args.uninstall).unwrap_or(new_dir)),
			target: backslashes(&args.dir.clone().unwrap_or_default()),
			stage: Stage::Download,
			progress: Arc::new(Progress::default()),
			speed: 0.0,
			sample: (now, 0),
			package: args.package.clone(),
			screenshot: args.screenshot.clone(),
			poke: args.poke.clone(),
			force: 0,
			motion: false,
			ticking: false,
			tick: now,
			loop_tick: now,
			frame_log: args.frame_log.clone(),
			frames: Vec::new(),
			stress: (args.poke.as_deref() == Some("stress")) as u32,
			ctl: [[Track::IDLE; 5]; 15],
			morph: Track::IDLE,
			note_in: Track::at(1.0),
			note_shown: false,
			lang: Track::at(1.0),
			intro: Track::at(1.0),
			news_in: Track::at(1.0),
			field: Track { known: true, ..Track::IDLE },
			path_in: Track::at(1.0),
			bar: 0.0,
			under: BG,
			auto: (args.auto_start && (args.dir.is_some() || args.uninstall)) as u8,
			measure: args.measure.clone(),
			started: now,
			eye: eye::cells(&Look::REST),
			eye_shown: Look::REST.snapped(),
			eye_cache: null_mut(),
			eye_stale: true,
			eye_area: rect(0, 0, 0, 0),
			eye_cell: SIZE { cx: 0, cy: 0 },
			eye_live: false,
			gaze: [Track { known: true, ..Track::at(0.0) }, Track { known: true, ..Track::at(0.0) }],
			pupil: Track { known: true, ..Track::at(eye::PUPIL) },
			smile: Track { known: true, ..Track::at(0.0) },
			glow: Track { known: true, ..Track::at(0.0) },
			blink: None,
			next_blink: Instant::now(),
			next_breath: Instant::now(),
			breath: 0,
			held: None,
			seed: GetTickCount() | 1,
			eye_fixed: None,
			updating: args.poke.as_deref() == Some("updating"),
			// The development measurements stay with this build.
			may_update: args.updated_from.is_none() && args.measure.is_none() && args.frame_log.is_none(),
			log: args.log.clone(),
			sources: Vec::new(),
			source: 0,
			source_in: Track::at(1.0),
			searched: false,
			import: args.import.clone(),
			tips: null_mut(),
		});
		APP = Box::into_raw(state);
		let state = app();
		// A folder passed on the command line means a new install there.
		if args.dir.is_some() || args.import.is_some() {
			state.update_mode = false;
		}
		let mut animations = 1i32;
		SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &mut animations as *mut i32 as *mut c_void, 0);
		state.motion = animations != 0 && !args.no_motion;
		FREEZE.store(args.freeze.unwrap_or(u32::MAX), Ordering::Relaxed);
		// The window fades in. Not for the screenshot: PrintWindow wants a plain window.
		// Nor for the copy that takes over from an older installer: it
		// appears in place of that window, at once.
		let fade = state.motion && args.screenshot.is_none() && args.updated_from.is_none();

		let instance = GetModuleHandleW(null());
		let class_name = wide("WhitegramSetup");
		let class = WNDCLASSEXW {
			cbSize: size_of::<WNDCLASSEXW>() as u32,
			style: CS_DROPSHADOW,
			lpfnWndProc: Some(window_proc),
			cbClsExtra: 0,
			cbWndExtra: 0,
			hInstance: instance,
			hIcon: LoadIconW(instance, 1 as *const u16),
			hCursor: LoadCursorW(null_mut(), IDC_ARROW),
			hbrBackground: null_mut(),
			lpszMenuName: null(),
			lpszClassName: class_name.as_ptr(),
			hIconSm: null_mut(),
		};
		RegisterClassExW(&class);
		let title = wide(if args.uninstall { "Whitegram Uninstall" } else { "Whitegram Setup" });
		let hwnd = CreateWindowExW(
				WS_EX_APPWINDOW | if fade { WS_EX_LAYERED } else { 0 },
			class_name.as_ptr(),
			title.as_ptr(),
			WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
			0,
			0,
			0,
			0,
			null_mut(),
			null_mut(),
			instance,
			null(),
		);
		if hwnd.is_null() {
			return 1;
		}
		state.hwnd = hwnd;
		state.dpi = (GetDpiForWindow(hwnd) as i32).max(96);
			state.fonts = make_fonts(state.dpi);
		if fade {
			SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
			state.intro.play(SLOW);
		}

		let mut work: RECT = std::mem::zeroed();
		SystemParametersInfoW(SPI_GETWORKAREA, 0, &mut work as *mut RECT as *mut c_void, 0);
		let (width, height) = (px(WIDTH), px(HEIGHT + spare()));
		// The development screenshot is taken off-screen.
		let x = if args.screenshot.is_some() { -30_000 } else { work.left + (work.right - work.left - width) / 2 };
		let y = work.top + (work.bottom - work.top - height) / 2;
		SetWindowPos(hwnd, null_mut(), x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);

		// Windows 11: rounded corners and a quiet border. Older systems ignore both.
		const DWMWA_WINDOW_CORNER_PREFERENCE: u32 = 33;
		const DWMWA_BORDER_COLOR: u32 = 34;
		let round = 2u32;
		DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &round as *const u32 as *const c_void, 4);
		let border = colorref(BORDER);
		DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border as *const u32 as *const c_void, 4);

		create_controls(args);
		if state.phase == Phase::Loading && !state.updating {
			load_feed();
		}
		if state.screenshot.is_some() || state.frame_log.is_some() {
			SetTimer(hwnd, TIMER_SHOT, 250, None);
		}
		let quiet = state.screenshot.is_some() || state.measure.is_some() || state.frame_log.is_some();
		ShowWindow(hwnd, if quiet { SW_SHOWNOACTIVATE } else { SW_SHOW });
		UpdateWindow(hwnd);
		// After the first frame, so the search does not hold it back.
		if !state.uninstall {
			// Off the UI thread: the registry and the folders take a moment.
			let (window, import) = (hwnd as isize, args.import.clone());
			std::thread::spawn(move || {
				let mut sources = migrate::find();
				if let Some(source) = import.as_deref().and_then(migrate::inspect) {
					sources.retain(|other| !same_path(&other.root, &source.root));
					sources.insert(0, source);
				}
				post(window, WM_SOURCES, 0, Box::into_raw(Box::new(sources)) as isize);
			});
		}

		let mut message: MSG = std::mem::zeroed();
		let handle = |message: &MSG| {
			if message.message == WM_LBUTTONDOWN {
				// The mouse hides the focus rings again; Tab brings them back.
				SendMessageW(hwnd, WM_CHANGEUISTATE, (UIS_SET | UISF_HIDEFOCUS << 16) as WPARAM, 0);
			}
			if IsDialogMessageW(hwnd, message) == 0 {
				TranslateMessage(message);
				DispatchMessageW(message);
			}
		};
		'run: loop {
			if state.ticking {
				// While something moves: one frame per screen refresh, in
				// step with the compositor.
				while PeekMessageW(&mut message, null_mut(), 0, 0, PM_REMOVE) != 0 {
					if message.message == WM_QUIT {
						break 'run;
					}
					handle(&message);
				}
				anim_tick(false);
				if DwmFlush() != 0 {
					Sleep(8);
				}
			} else {
				// At rest the thread sleeps in GetMessage.
				if GetMessageW(&mut message, null_mut(), 0, 0) <= 0 {
					break;
				}
				handle(&message);
			}
		}
		GdiplusShutdown(token);
		0
	}
}

#[cfg(test)]
mod tests {
	#[test]
	fn accounts_are_offered_only_to_a_new_install() {
		// (uninstall, updating a found install, other clients found)
		assert!(super::block_shown(false, false, true), "a new install, also beside a found one");
		assert!(!super::block_shown(false, true, true), "an update keeps its own accounts");
		assert!(!super::block_shown(false, false, false), "nothing to bring");
		assert!(!super::block_shown(true, false, true), "uninstall");
	}

	#[test]
	fn sizes_are_short() {
		// Tests run in English.
		assert_eq!(super::amount(72 * 1024 * 1024), "72 MB");
		assert_eq!(super::amount(1024 * 1024 * 1024), "1.0 GB");
		assert_eq!(super::amount(1_670_000_000), "1.6 GB");
	}

	use super::mix;

	#[test]
	fn colors_mix_by_channel() {
		assert_eq!(mix(0x102030, 0x304050, 0.0), 0x102030);
		assert_eq!(mix(0x102030, 0x304050, 1.0), 0x304050);
		assert_eq!(mix(0x000000, 0xFF8000, 0.5), 0x804000);
		assert_eq!(mix(0x102030, 0x304050, 7.0), 0x304050);
	}
}
