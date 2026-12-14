//! The install itself, shared by the window and the silent mode:
//! download, verify the signature, unpack, write files, register.

use std::path::PathBuf;
use std::sync::atomic::Ordering;
use std::time::{SystemTime, UNIX_EPOCH};

use crate::feed::{self, Release};
use crate::install::{self, Options};
use crate::net::{self, Progress};
use crate::package;

#[derive(Clone, Copy, PartialEq)]
pub enum Stage {
	Download,
	Verify,
	Unpack,
	Install,
	/// Copying accounts and settings from another client.
	Migrate,
}

#[derive(Debug)]
pub enum Fail {
	Net(net::Error),
	/// The feed or the package did not pass a check.
	Package(&'static str),
	/// Whitegram runs from the target folder.
	Running,
	Io(String),
	Cancelled,
}

impl From<net::Error> for Fail {
	fn from(error: net::Error) -> Self {
		match error {
			net::Error::Cancelled => Fail::Cancelled,
			other => Fail::Net(other),
		}
	}
}

/// The current client release and, when the feed has one, the current installer.
pub fn fetch_feed() -> Result<(Release, Option<feed::Setup>), Fail> {
	let json = net::get("/current", 1024 * 1024, None)?;
	Ok((feed::parse(&json).map_err(Fail::Package)?, feed::parse_setup(&json)))
}

/// Optional "what's new" lines of a version, see installer/README.md.
pub fn fetch_news(version: u32, language: &str) -> Vec<String> {
	let path = format!("/updates/whatsnew-{version}-{language}.txt");
	let Ok(bytes) = net::get(&path, 16 * 1024, None) else {
		return Vec::new();
	};
	String::from_utf8_lossy(&bytes)
		.lines()
		.map(|line| line.trim().trim_start_matches(['-', '*', '•']).trim())
		.filter(|line| !line.is_empty())
		.map(|line| line.chars().take(120).collect())
		.take(8)
		.collect()
}

pub struct Job {
	pub options: Options,
	/// What the feed promised; `None` only with a local package.
	pub release: Option<Release>,
	/// A package already on disk instead of a download. It is verified the same way.
	pub package: Option<PathBuf>,
}

/// Returns the installed AppVersion.
pub fn run(job: &Job, progress: &Progress, stage: &dyn Fn(Stage)) -> Result<u32, Fail> {
	let dir = &job.options.dir;
	if install::running_in(dir) {
		return Err(Fail::Running);
	}
	stage(Stage::Download);
	let data = match (&job.package, &job.release) {
		(Some(path), _) => std::fs::read(path).map_err(|error| Fail::Io(error.to_string()))?,
		(None, Some(release)) => net::get(&release.link, package::MAX_PAYLOAD + 1024 * 1024, Some(progress))?,
		(None, None) => return Err(Fail::Package("no release")),
	};

	stage(Stage::Verify);
	let now = SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |time| time.as_secs() as i64);
	let expected = job.release.as_ref().map(|release| release.version);
	let envelope = package::verify(&data, expected, now).map_err(Fail::Package)?;
	let version = envelope.base();

	stage(Stage::Unpack);
	let unpacked = package::decompress(envelope.payload).map_err(Fail::Package)?;
	let files = package::list_files(&unpacked, version).map_err(Fail::Package)?;
	if !files.iter().any(|file| file.name == install::EXE) {
		return Err(Fail::Package("package has no Whitegram.exe"));
	}

	// The last point where closing the window stops the install.
	if progress.cancel.load(Ordering::Relaxed) {
		return Err(Fail::Cancelled);
	}
	if install::running_in(dir) {
		return Err(Fail::Running);
	}
	stage(Stage::Install);
	let io = |error: std::io::Error| Fail::Io(error.to_string());
	install::install_files(dir, &unpacked, &files).map_err(io)?;
	let size_kb = (unpacked.len() / 1024) as u32;
	install::register(&job.options, &feed::display_version(version), size_kb).map_err(io)?;
	Ok(version)
}
