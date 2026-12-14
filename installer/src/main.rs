//! Whitegram online installer. One small exe without the client inside:
//! it asks the server for the current version, downloads the signed update
//! package, verifies it and installs it for the current user.
#![windows_subsystem = "windows"]

mod eye;
mod feed;
mod install;
mod job;
mod migrate;
mod net;
mod package;
mod shell;
mod ui;
mod update;
mod util;

use std::os::windows::process::CommandExt;
use std::path::{Path, PathBuf};
use std::process::Command;

const CREATE_NO_WINDOW: u32 = 0x0800_0000;
const TEMP_PREFIX: &str = "WhitegramUninstall-";

/// Exit codes of the silent modes.
const OK: i32 = 0;
const FAILED: i32 = 1;
const RUNNING: i32 = 2;

#[derive(Default)]
pub struct Args {
	pub uninstall: bool,
	pub silent: bool,
	pub remove_data: bool,
	pub dir: Option<PathBuf>,
	pub no_desktop: bool,
	pub no_start_menu: bool,
	pub no_tg: bool,
	pub no_run: bool,
	/// "ru" or "en" instead of the Windows language.
	pub lang: Option<String>,
	/// Install this package file instead of downloading one.
	pub package: Option<PathBuf>,
	/// Silent mode: append the result here.
	pub log: Option<PathBuf>,
	/// Development: save the window as PNG and exit.
	pub screenshot: Option<PathBuf>,
	/// Set by the uninstaller for its temp copy: the process to wait for,
	/// so the folder with the original exe can be deleted.
	pub wait_pid: Option<u32>,
	/// Development, with `screenshot`: press the main button without a click
	/// and also save the window in the middle of the work ("-progress").
	pub auto_start: bool,
	/// Development: write the milliseconds from process start to the first frame and exit.
	pub measure: Option<PathBuf>,
	/// Development, with `screenshot`: one scripted change before the shot
	/// (check, hot, down, lang, tab, news, idle).
	pub poke: Option<String>,
	/// Development: hold every animation at this many milliseconds.
	pub freeze: Option<u32>,
	/// Development: behave as if Windows animations were turned off.
	pub no_motion: bool,
	/// Development: write frame intervals and frame work times here on exit.
	pub frame_log: Option<PathBuf>,
	/// Set by the installer that updated itself for the copy it started:
	/// its own version. The copy does not look for an update again.
	pub updated_from: Option<u32>,
	/// With `updated_from`: the file the user started, to replace with the new one.
	pub origin: Option<PathBuf>,
	/// Copy accounts and settings from the client in this folder (the one
	/// that holds its `tdata`) into the new install.
	pub import: Option<PathBuf>,
	/// Development: do not look for an installed Whitegram.
	pub fresh: bool,
	/// Write the other clients found on this computer to `--log` and exit.
	pub list_clients: bool,
}

impl Args {
	/// Only a strictly newer installer, and never a second time in a row.
	pub fn may_update(&self, setup: &feed::Setup) -> bool {
		self.updated_from.is_none() && setup.version > update::VERSION
	}
}

fn parse_args() -> Args {
	let mut args = Args::default();
	let mut list = std::env::args().skip(1);
	while let Some(arg) = list.next() {
		let mut path = || list.next().map(PathBuf::from);
		match arg.as_str() {
			"--uninstall" => args.uninstall = true,
			"--silent" => args.silent = true,
			"--remove-data" => args.remove_data = true,
			"--no-desktop" => args.no_desktop = true,
			"--no-startmenu" => args.no_start_menu = true,
			"--no-tg" => args.no_tg = true,
			"--no-run" => args.no_run = true,
			"--auto-start" => args.auto_start = true,
			"--dir" => args.dir = path(),
			"--package" => args.package = path(),
			"--log" => args.log = path(),
			"--screenshot" => args.screenshot = path(),
			"--measure-start" => args.measure = path(),
			"--lang" => args.lang = list.next(),
			"--poke" => args.poke = list.next(),
			"--freeze" => args.freeze = list.next().and_then(|ms| ms.parse().ok()),
			"--no-motion" => args.no_motion = true,
			"--frame-log" => args.frame_log = path(),
			"--updated-from" => args.updated_from = list.next().and_then(|version| version.parse().ok()),
			"--origin" => args.origin = path(),
			"--import-tdata" => args.import = path(),
			"--fresh" => args.fresh = true,
			"--list-clients" => args.list_clients = true,
			"--wait-pid" => args.wait_pid = list.next().and_then(|pid| pid.parse().ok()),
			_ => {}
		}
	}
	args
}

fn log(args: &Args, line: &str) {
	log_to(&args.log, line);
}

pub fn log_to(path: &Option<PathBuf>, line: &str) {
	if let Some(path) = path {
		use std::io::Write;
		if let Ok(mut file) = std::fs::OpenOptions::new().create(true).append(true).open(path) {
			let _ = writeln!(file, "{line}");
		}
	}
}

fn silent_install(args: &Args) -> i32 {
	let release = match &args.package {
		Some(_) => None,
		None => match job::fetch_feed() {
			Ok((release, setup)) => {
				if let Some(setup) = setup.filter(|setup| args.may_update(setup)) {
					match update::start(&setup, None) {
						// The newer installer does the work; its result is ours.
						Ok(mut child) => {
						log(args, &format!("continuing in installer {}", setup.version));
						return child.wait().ok().and_then(|status| status.code()).unwrap_or(FAILED);
					}
						Err(reason) => log(args, &format!("self-update skipped: {reason}")),
					}
				}
				Some(release)
			}
			Err(error) => {
				log(args, &format!("feed: {error:?}"));
				return FAILED;
			}
		},
	};
	let job = job::Job {
		options: install::Options {
			dir: args.dir.clone().unwrap_or_else(install::default_dir),
			desktop: !args.no_desktop,
			start_menu: !args.no_start_menu,
			tg: !args.no_tg,
		},
		release,
		package: args.package.clone(),
	};
	match job::run(&job, &net::Progress::default(), &|_| {}) {
		Ok(version) => {
			log(args, &format!("installed {version} to {}", job.options.dir.display()));
			if let Some(root) = &args.import {
				// Before the first start: the client must find the accounts.
				let moved = match migrate::inspect(root) {
					None => Err("no client data in that folder".to_owned()),
					Some(source) if migrate::running(&source) => Err(format!("{} is running", source.name)),
					Some(source) => migrate::copy(&source, &job.options.dir, Some(version), &net::Progress::default())
						.map(|()| source)
						.map_err(|stop| format!("{stop:?}")),
				};
				match moved {
					Ok(source) => log(args, &format!("imported {} accounts from {}", source.accounts, source.name)),
					Err(reason) => {
						log(args, &format!("accounts not imported: {reason}"));
						return FAILED;
					}
				}
			}
			if !args.no_run {
				install::launch(&job.options.dir);
			}
			OK
		}
		Err(job::Fail::Running) => {
			log(args, "Whitegram is running from the target folder");
			RUNNING
		}
		Err(error) => {
			log(args, &format!("failed: {error:?}"));
			FAILED
		}
	}
}

/// A running exe cannot delete its own folder, so the uninstaller in the
/// install folder continues from a copy in %TEMP%.
fn relaunch_from_temp(args: &Args, own: &Path, dir: &Path) -> i32 {
	let copy = std::env::temp_dir().join(format!("{TEMP_PREFIX}{}.exe", std::process::id()));
	if std::fs::copy(own, &copy).is_err() {
		return FAILED;
	}
	let mut command = Command::new(&copy);
	command.arg("--uninstall").arg("--dir").arg(dir);
	command.arg("--wait-pid").arg(std::process::id().to_string());
	for (flag, name) in [(args.silent, "--silent"), (args.remove_data, "--remove-data")] {
		if flag {
			command.arg(name);
		}
	}
	if let Some(lang) = &args.lang {
		command.arg("--lang").arg(lang);
	}
	if let Some(path) = &args.log {
		command.arg("--log").arg(path);
	}
	// This process must exit for its exe to be deleted, so it cannot wait
	// for the result: a silent caller reads it from --log.
	if command.spawn().is_ok() { OK } else { FAILED }
}

fn wait_for_exit(pid: u32) {
	use windows_sys::Win32::Foundation::CloseHandle;
	use windows_sys::Win32::System::Threading::{OpenProcess, WaitForSingleObject, PROCESS_SYNCHRONIZE};
	unsafe {
		let process = OpenProcess(PROCESS_SYNCHRONIZE, 0, pid);
		if !process.is_null() {
			WaitForSingleObject(process, 10_000);
			CloseHandle(process);
		}
	}
}

/// The temp copy removes itself a moment after it exits.
fn delete_self_later(own: &Path) {
	let is_temp_copy = own
		.file_name()
		.is_some_and(|name| name.to_string_lossy().starts_with(TEMP_PREFIX));
	if is_temp_copy || update::is_update_copy(own) {
		let _ = Command::new("cmd")
			.raw_arg(format!("/c ping -n 3 127.0.0.1 >nul & del /f /q \"{}\"", own.display()))
			.creation_flags(CREATE_NO_WINDOW)
			.spawn();
	}
}

fn uninstall(args: &mut Args, own: &Path) -> i32 {
	let dir = match &args.dir {
		Some(dir) => dir.clone(),
		None => own.parent().map(Path::to_path_buf).unwrap_or_default(),
	};
	if util::is_inside(own, &dir) {
		return relaunch_from_temp(args, own, &dir);
	}
	args.dir = Some(dir.clone());
	if let Some(pid) = args.wait_pid {
		wait_for_exit(pid);
	}
	let code = if !args.silent {
		ui::run(args)
	} else if install::running_in(&dir) {
		log(args, "Whitegram is running from this folder");
		RUNNING
	} else {
		match install::uninstall(&dir, args.remove_data) {
			Ok(()) => {
				log(args, &format!("uninstalled {}", dir.display()));
				OK
			}
			Err(error) => {
				log(args, &format!("failed: {error}"));
				FAILED
			}
		}
	};
	delete_self_later(own);
	code
}

fn main() {
	let mut args = parse_args();
	// A GUI exe has no console: a crash is only visible through --log.
	if let Some(path) = args.log.clone() {
		std::panic::set_hook(Box::new(move |info| {
			let _ = std::fs::write(&path, format!("crash: {info}\n"));
		}));
	}
	let own = std::env::current_exe().unwrap_or_default();
	let named_uninstaller = own
		.file_name()
		.is_some_and(|name| name.eq_ignore_ascii_case(install::UNINSTALLER));
	args.uninstall |= named_uninstaller;
	if let (Some(_), Some(pid), Some(origin)) = (args.updated_from, args.wait_pid, args.origin.clone()) {
		update::replace_origin(pid, origin);
	}
	let code = if args.list_clients {
		// For support: what the transfer block would offer. No file names.
		for source in migrate::find() {
			log(&args, &format!(
				"{} | {} | accounts {} | {} files, {} bytes | data version {}",
				source.name,
				source.root.display(),
				source.accounts,
				source.files.len(),
				source.bytes,
				migrate::version_text(source.version),
			));
		}
		OK
	} else if args.uninstall {
		uninstall(&mut args, &own)
	} else if args.silent {
		silent_install(&args)
	} else {
		ui::run(&args)
	};
	if args.updated_from.is_some() && !args.uninstall {
		delete_self_later(&own);
	}
	std::process::exit(code);
}
