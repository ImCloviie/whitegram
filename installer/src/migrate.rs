//! Brings accounts and settings over from another client built on Telegram
//! Desktop (the official one, AyuGram, other forks with the same `tdata`).
//!
//! It is a copy. The source folder is only ever opened for reading. Nothing
//! is decrypted: a local passcode travels with the files. Only what the
//! client needs to sign in and to keep its settings is taken; caches stay.
//!
//! What is what in `tdata` (storage_domain.cpp, storage_account.cpp,
//! localstorage.cpp, storage_file_utilities.cpp of the client):
//!   key_<name>{s,0,1}       the local key and the list of accounts
//!   settings{s,0,1}         application settings
//!   <16 hex>{s,0,1}         an account's authorization keys, and the files
//!                           the settings point to (themes, language pack)
//!   <16 hex>/               an account: its map, settings, drafts, stickers
//!   shortcuts-custom.json, experimental_options.json
//!   ayu_settings.json, ayudata.db*   AyuGram's own settings and saved messages
//! Left behind: user_data* (media cache), emoji, dumps, temp*, tdld, webview*,
//! dictionaries, working, usertag, prefix, countries and anything unknown.

use std::io::{Read, Write};
use std::os::windows::fs::MetadataExt;
use std::path::{Path, PathBuf};
use std::sync::atomic::Ordering;

use crate::install;
use crate::net::Progress;
use crate::util::{path_key, same_path};

/// The Telegram Desktop version Whitegram is built on (AppVersionStr in the
/// client's version.h). Data written by a newer one is read, but settings the
/// older code does not know are dropped.
// shortcut: a constant, the installer does not learn the base from the feed;
// update it when the client is rebased, or put it into the feed.
pub const BASE: u32 = 7_004_007;

/// Exe name, shown name, folder under %APPDATA% (empty: not known).
const CLIENTS: [(&str, &str, &str); 6] = [
	("Telegram.exe", "Telegram Desktop", "Telegram Desktop"),
	("AyuGram.exe", "AyuGram", "AyuGram Desktop"),
	("64Gram.exe", "64Gram", ""),
	("Kotatogram.exe", "Kotatogram", ""),
	("Forkgram.exe", "Forkgram", ""),
	("materialgram.exe", "materialgram", ""),
];

const REPARSE_POINT: u32 = 0x400;
const TEMP_PREFIX: &str = "tdata.import-";

#[derive(Clone, Debug)]
pub struct Source {
	pub name: String,
	/// The folder that holds `tdata`.
	pub root: PathBuf,
	/// Paths under `tdata` that are copied, with sizes.
	pub files: Vec<(PathBuf, u64)>,
	pub bytes: u64,
	/// Of them AyuGram's saved messages (ayudata.db): it can be gigabytes.
	pub archive: u64,
	pub accounts: usize,
	/// The newest client version that wrote these files.
	pub version: u32,
}

#[derive(Debug, PartialEq)]
pub enum Verdict {
	Fine,
	/// Newer than the base of Whitegram: opens, some settings may be dropped.
	NewerBase,
	/// Newer than Whitegram itself: the client would not read it and would
	/// start empty (ReadFile: "version too big").
	TooNew,
}

#[derive(Debug, PartialEq)]
pub enum Stop {
	/// The target already has a `tdata` with something in it.
	HasData,
	TooNew,
	Cancelled,
	Io(String),
}

/// `target` is the AppVersion of the Whitegram being installed, when known.
pub fn verdict(source: u32, target: Option<u32>) -> Verdict {
	if target.is_some_and(|target| source > target) {
		Verdict::TooNew
	} else if source > BASE {
		Verdict::NewerBase
	} else {
		Verdict::Fine
	}
}

/// 7004007 -> "7.4.7".
pub fn version_text(version: u32) -> String {
	format!("{}.{}.{}", version / 1_000_000, version / 1000 % 1000, version % 1000)
}

fn is_key16(name: &str) -> bool {
	name.len() == 16 && name.bytes().all(|byte| byte.is_ascii_digit() || (b'A'..=b'F').contains(&byte))
}

/// A file the client writes in up to three copies: name + 's', '0' or '1'.
fn versioned(name: &str) -> Option<&str> {
	name.strip_suffix(['s', '0', '1'])
}

/// Is this entry of `tdata` itself part of the accounts and settings.
fn wanted(name: &str, is_dir: bool) -> bool {
	if is_dir {
		return is_key16(name);
	}
	let stem = versioned(name).unwrap_or("");
	stem.starts_with("key_")
		|| stem == "settings"
		|| is_key16(stem)
		|| ["shortcuts-custom.json", "experimental_options.json", "ayu_settings.json"].contains(&name)
		|| ["ayudata.db", "ayudata.db-wal", "ayudata.db-shm"].contains(&name)
}

/// The client version in the header of a file written by the client:
/// "TDF$", then a little-endian int32.
fn tdf_version(path: &Path) -> Option<u32> {
	let mut header = [0u8; 8];
	std::fs::File::open(path).ok()?.read_exact(&mut header).ok()?;
	(&header[..4] == b"TDF$").then(|| u32::from_le_bytes(header[4..].try_into().unwrap()))
}

fn walk(dir: &Path, relative: &Path, top: bool, files: &mut Vec<(PathBuf, u64)>) {
	for entry in std::fs::read_dir(dir).into_iter().flatten().flatten() {
		let Ok(meta) = entry.metadata() else { continue };
		// Links and junctions are not followed: they may lead anywhere.
		if meta.file_attributes() & REPARSE_POINT != 0 {
			continue;
		}
		let name = entry.file_name();
		if top && !wanted(&name.to_string_lossy(), meta.is_dir()) {
			continue;
		}
		let path = relative.join(&name);
		if meta.is_dir() {
			walk(&entry.path(), &path, false, files);
		} else {
			files.push((path, meta.len()));
		}
	}
}

/// Reads what `root\tdata` holds. `None` if it is not a client's data.
pub fn inspect(root: &Path) -> Option<Source> {
	let tdata = root.join("tdata");
	let mut files = Vec::new();
	walk(&tdata, Path::new(""), true, &mut files);
	let top = |path: &PathBuf| path.parent() == Some(Path::new(""));
	let name_of = |path: &PathBuf| path.to_string_lossy().into_owned();
	let versions: Vec<u32> = files.iter().filter(|file| top(&file.0)).filter_map(|file| tdf_version(&tdata.join(&file.0))).collect();
	// Without the key file there is no account to bring.
	let has_key = files.iter().any(|file| top(&file.0) && name_of(&file.0).starts_with("key_") && tdf_version(&tdata.join(&file.0)).is_some());
	if !has_key {
		return None;
	}
	let accounts = files
		.iter()
		.filter_map(|file| file.0.parent().filter(|dir| dir.parent() == Some(Path::new(""))))
		.collect::<std::collections::HashSet<_>>()
		.len();
	let name = CLIENTS
		.iter()
		.find(|client| root.join(client.0).is_file() || root.file_name().is_some_and(|folder| folder.eq_ignore_ascii_case(client.2)))
		.map(|client| client.1.to_owned())
		.or_else(|| root.file_name().map(|folder| folder.to_string_lossy().into_owned()))
		.unwrap_or_else(|| "Telegram".to_owned());
	Some(Source {
		name,
		root: root.to_path_buf(),
		bytes: files.iter().map(|file| file.1).sum(),
		archive: files.iter().filter(|file| name_of(&file.0).starts_with("ayudata.db")).map(|file| file.1).sum(),
		files,
		accounts,
		version: versions.into_iter().max().unwrap_or(0),
	})
}

fn registry_folders() -> Vec<PathBuf> {
	use windows_sys::Win32::System::Registry::{HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE};
	let mut result = Vec::new();
	for (root, key) in [
		(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall"),
		(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall"),
		(HKEY_LOCAL_MACHINE, "Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"),
	] {
		for entry in install::reg::subkeys_in(root, key) {
			let entry = format!("{key}\\{entry}");
			let Some(shown) = install::reg::read_in(root, &entry, "DisplayName") else { continue };
			let shown = shown.to_lowercase();
			if CLIENTS.iter().any(|client| shown.contains(&client.1.to_lowercase())) {
				result.extend(install::reg::read_in(root, &entry, "InstallLocation").map(|folder| PathBuf::from(folder.trim_matches('"'))));
			}
		}
	}
	result
}

/// Where shortcuts point: the desktop, the Start menu and the taskbar. A
/// portable client that is not running is found only this way.
fn shortcut_folders() -> Vec<PathBuf> {
	use windows_sys::Win32::UI::Shell::{FOLDERID_CommonPrograms, FOLDERID_Desktop, FOLDERID_Programs, FOLDERID_PublicDesktop};
	let _com = crate::shell::Apartment::enter();
	let mut places: Vec<PathBuf> = [FOLDERID_Desktop, FOLDERID_PublicDesktop, FOLDERID_Programs, FOLDERID_CommonPrograms]
		.iter()
		.filter_map(crate::shell::known_folder)
		.collect();
	places.extend(std::env::var_os("APPDATA").map(|appdata| PathBuf::from(appdata).join("Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar")));
	let mut links = Vec::new();
	for place in places {
		// The Start menu keeps shortcuts one folder down.
		for entry in std::fs::read_dir(&place).into_iter().flatten().flatten() {
			let path = entry.path();
			if path.is_dir() {
				links.extend(std::fs::read_dir(&path).into_iter().flatten().flatten().map(|inner| inner.path()));
			} else {
				links.push(path);
			}
		}
	}
	let exes = client_exes();
	links
		.iter()
		.filter(|link| link.extension().is_some_and(|kind| kind.eq_ignore_ascii_case("lnk")))
		.filter_map(|link| crate::shell::shortcut_target(link))
		.filter(|exe| exe.file_name().is_some_and(|name| exes.iter().any(|known| name.eq_ignore_ascii_case(known))))
		.filter_map(|exe| exe.parent().map(Path::to_path_buf))
		.collect()
}

fn client_exes() -> Vec<&'static str> {
	CLIENTS.iter().map(|client| client.0).collect()
}

/// Other clients with accounts on this computer: their data folders in
/// %APPDATA%, installed ones from the registry, running ones, the one that
/// opens tg:// links, and the ones shortcuts point to. A folder with Whitegram in it is not "another".
pub fn find() -> Vec<Source> {
	let mut folders = Vec::new();
	if let Some(appdata) = std::env::var_os("APPDATA") {
		folders.extend(CLIENTS.iter().filter(|client| !client.2.is_empty()).map(|client| PathBuf::from(&appdata).join(client.2)));
	}
	folders.extend(registry_folders());
	folders.extend(install::running_named(&client_exes()).iter().filter_map(|exe| exe.parent().map(Path::to_path_buf)));
	folders.extend(install::tg_handler().and_then(|exe| exe.parent().map(Path::to_path_buf)));
	folders.extend(shortcut_folders());
	let mut seen = std::collections::HashSet::new();
	folders
		.into_iter()
		.filter(|folder| seen.insert(path_key(folder)) && !folder.join(install::EXE).exists())
		.filter_map(|folder| inspect(&folder))
		.collect()
}

/// Is the client that owns this data running: its files may change or be
/// locked half-way through the copy.
pub fn running(source: &Source) -> bool {
	let has_exe = CLIENTS.iter().any(|client| source.root.join(client.0).is_file());
	install::running_named(&client_exes()).iter().any(|exe| {
		let here = exe.parent().is_some_and(|dir| same_path(dir, &source.root));
		// Data in %APPDATA% with the program elsewhere: go by the name.
		let same_name = CLIENTS.iter().any(|client| client.1 == source.name && exe.file_name().is_some_and(|name| name.eq_ignore_ascii_case(client.0)));
		here || (!has_exe && same_name)
	})
}

/// Does the folder already have a `tdata` with anything in it.
pub fn has_data(dir: &Path) -> bool {
	std::fs::read_dir(dir.join("tdata")).is_ok_and(|mut entries| entries.next().is_some())
}

fn copy_file(from: &Path, to: &Path, progress: &Progress) -> Result<(), Stop> {
	let io = |error: std::io::Error| Stop::Io(error.to_string());
	if let Some(parent) = to.parent() {
		std::fs::create_dir_all(parent).map_err(io)?;
	}
	let mut input = std::fs::File::open(from).map_err(io)?;
	let mut output = std::fs::File::create(to).map_err(io)?;
	let mut buffer = vec![0u8; 256 * 1024];
	loop {
		if progress.cancel.load(Ordering::Relaxed) {
			return Err(Stop::Cancelled);
		}
		let count = input.read(&mut buffer).map_err(io)?;
		if count == 0 {
			return Ok(());
		}
		output.write_all(&buffer[..count]).map_err(io)?;
		progress.received.fetch_add(count as u64, Ordering::Relaxed);
	}
}

/// Copies the accounts and settings of `source` into `dir\tdata`. Either the
/// whole copy is there afterwards or nothing is: the files go to a folder
/// next to it, which gets the name `tdata` at the end. An existing `tdata`
/// with anything in it is never touched.
pub fn copy(source: &Source, dir: &Path, target_version: Option<u32>, progress: &Progress) -> Result<(), Stop> {
	if verdict(source.version, target_version) == Verdict::TooNew {
		return Err(Stop::TooNew);
	}
	if has_data(dir) {
		return Err(Stop::HasData);
	}
	let io = |error: std::io::Error| Stop::Io(error.to_string());
	// Left by a run that was killed.
	for entry in std::fs::read_dir(dir).into_iter().flatten().flatten() {
		if entry.file_name().to_string_lossy().starts_with(TEMP_PREFIX) {
			let _ = std::fs::remove_dir_all(entry.path());
		}
	}
	progress.received.store(0, Ordering::Relaxed);
	progress.total.store(source.bytes, Ordering::Relaxed);
	let temp = dir.join(format!("{TEMP_PREFIX}{}", std::process::id()));
	let (from, target) = (source.root.join("tdata"), dir.join("tdata"));
	let result = std::fs::create_dir_all(&temp)
		.map_err(io)
		.and_then(|()| source.files.iter().try_for_each(|(file, _)| copy_file(&from.join(file), &temp.join(file), progress)))
		.and_then(|()| {
			// Only an empty folder can be in the way here, and only an
			// empty one is removed by this call.
			if target.exists() {
				std::fs::remove_dir(&target).map_err(|_| Stop::HasData)?;
			}
			std::fs::rename(&temp, &target).map_err(io)
		});
	if result.is_err() {
		let _ = std::fs::remove_dir_all(&temp);
	}
	result
}

#[cfg(test)]
mod tests {
	use super::*;

	struct Sandbox(PathBuf);

	impl Sandbox {
		fn new(name: &str) -> Self {
			let path = std::env::temp_dir().join(format!("wg-migrate-test-{}-{name}", std::process::id()));
			let _ = std::fs::remove_dir_all(&path);
			std::fs::create_dir_all(&path).unwrap();
			Self(path)
		}

		fn file(&self, relative: &str, body: &[u8]) {
			let path = self.0.join(relative);
			std::fs::create_dir_all(path.parent().unwrap()).unwrap();
			std::fs::write(path, body).unwrap();
		}

		/// A made-up `tdata` of one account, with caches around it.
		fn client(&self, version: u32) -> PathBuf {
			let tdf = [b"TDF$".as_slice(), &version.to_le_bytes(), b"not a real key"].concat();
			for (name, body) in [
				("key_datas", tdf.as_slice()),
				("settingss", &tdf),
				("D877F783D5D3EF8Cs", &tdf),
				("A7FDF864FBC10B770", &tdf),
				("D877F783D5D3EF8C/maps", &tdf),
				("D877F783D5D3EF8C/0123456789ABCDEFs", b"drafts"),
				("shortcuts-custom.json", b"{}"),
				("experimental_options.json", b"{}"),
				("ayu_settings.json", b"{}"),
				("ayudata.db", b"sqlite"),
				("shortcuts-default.json", b"{}"),
				("user_data/cache/0/big", &[0u8; 4096]),
				("user_data/media_cache/0/big", &[0u8; 4096]),
				("emoji/cache", b"x"),
				("dumps/crash.dmp", b"x"),
				("temp/part", b"x"),
				("working", b"x"),
				("usertag", b"x"),
				("prefix", b"x"),
				("countries", b"x"),
				("unknown-thing", b"x"),
			] {
				self.file(&format!("client/tdata/{name}"), body);
			}
			self.0.join("client")
		}
	}

	impl Drop for Sandbox {
		fn drop(&mut self) {
			let _ = std::fs::remove_dir_all(&self.0);
		}
	}

	fn listing(dir: &Path) -> Vec<String> {
		let mut files = Vec::new();
		walk(dir, Path::new(""), false, &mut files);
		let mut names: Vec<String> = files.iter().map(|file| file.0.to_string_lossy().replace('\\', "/")).collect();
		names.sort();
		names
	}

	const KEPT: [&str; 10] = [
		"A7FDF864FBC10B770",
		"D877F783D5D3EF8C/0123456789ABCDEFs",
		"D877F783D5D3EF8C/maps",
		"D877F783D5D3EF8Cs",
		"ayu_settings.json",
		"ayudata.db",
		"experimental_options.json",
		"key_datas",
		"settingss",
		"shortcuts-custom.json",
	];

	#[test]
	fn accounts_and_settings_are_taken_and_caches_are_not() {
		let sandbox = Sandbox::new("select");
		let source = inspect(&sandbox.client(5_001_007)).unwrap();
		let mut names: Vec<String> = source.files.iter().map(|file| file.0.to_string_lossy().replace('\\', "/")).collect();
		names.sort();
		assert_eq!(names, KEPT);
		assert_eq!((source.accounts, source.version, source.name.as_str()), (1, 5_001_007, "client"));
		assert_eq!(source.bytes, source.files.iter().map(|file| file.1).sum::<u64>());
		assert_eq!(source.archive, 6);
	}

	#[test]
	fn a_folder_without_a_key_is_not_a_client() {
		let sandbox = Sandbox::new("nokey");
		sandbox.file("client/tdata/settingss", b"TDF$\x01\x00\x00\x00");
		sandbox.file("client/tdata/key_datas", b"something else");
		assert!(inspect(&sandbox.0.join("client")).is_none());
		assert!(inspect(&sandbox.0.join("nowhere")).is_none());
	}

	#[test]
	fn newer_data_is_refused_before_anything_is_copied() {
		assert_eq!(verdict(5_001_007, Some(7_030_714)), Verdict::Fine);
		assert_eq!(verdict(BASE, Some(7_030_714)), Verdict::Fine);
		assert_eq!(verdict(BASE + 1, Some(7_030_714)), Verdict::NewerBase);
		assert_eq!(verdict(7_030_715, Some(7_030_714)), Verdict::TooNew);
		assert_eq!(verdict(8_000_000, None), Verdict::NewerBase);
		assert_eq!(version_text(7_004_007), "7.4.7");

		let sandbox = Sandbox::new("toonew");
		let source = inspect(&sandbox.client(8_000_001)).unwrap();
		let target = sandbox.0.join("install");
		std::fs::create_dir_all(&target).unwrap();
		assert_eq!(copy(&source, &target, Some(7_030_714), &Progress::default()), Err(Stop::TooNew));
		assert!(listing(&target).is_empty());
	}

	#[test]
	fn the_copy_is_whole_and_the_source_is_untouched() {
		let sandbox = Sandbox::new("copy");
		let root = sandbox.client(5_001_007);
		let before = listing(&root);
		let source = inspect(&root).unwrap();
		let target = sandbox.0.join("install");
		// An empty tdata in the way is fine.
		std::fs::create_dir_all(target.join("tdata")).unwrap();
		let progress = Progress::default();
		assert_eq!(copy(&source, &target, Some(7_030_714), &progress), Ok(()));
		assert_eq!(listing(&target.join("tdata")), KEPT);
		assert_eq!(listing(&target).len(), KEPT.len());
		assert_eq!(std::fs::read(target.join("tdata/D877F783D5D3EF8C/0123456789ABCDEFs")).unwrap(), b"drafts");
		assert_eq!(progress.received.load(Ordering::Relaxed), source.bytes);
		assert_eq!(listing(&root), before);
		assert_eq!(std::fs::read(root.join("tdata/ayudata.db")).unwrap(), b"sqlite");
	}

	#[test]
	fn an_interrupted_copy_leaves_nothing() {
		let sandbox = Sandbox::new("atomic");
		let root = sandbox.client(5_001_007);
		let source = inspect(&root).unwrap();
		let target = sandbox.0.join("install");
		std::fs::create_dir_all(&target).unwrap();

		let cancelled = Progress::default();
		cancelled.cancel.store(true, Ordering::Relaxed);
		assert_eq!(copy(&source, &target, None, &cancelled), Err(Stop::Cancelled));
		assert!(listing(&target).is_empty());

		// A file that vanishes after the first ones are copied.
		std::fs::remove_file(root.join("tdata/settingss")).unwrap();
		assert!(matches!(copy(&source, &target, None, &Progress::default()), Err(Stop::Io(_))));
		assert!(listing(&target).is_empty());
		assert!(!target.join("tdata").exists());

		// What a killed run left is cleared by the next one.
		sandbox.file("install/tdata.import-1/key_datas", b"half");
		let whole = inspect(&sandbox.client(5_001_007)).unwrap();
		assert_eq!(copy(&whole, &target, None, &Progress::default()), Ok(()));
		assert_eq!(listing(&target), listing(&target.join("tdata")).iter().map(|name| format!("tdata/{name}")).collect::<Vec<_>>());
	}

	#[test]
	fn existing_whitegram_data_is_never_touched() {
		let sandbox = Sandbox::new("keep");
		let source = inspect(&sandbox.client(5_001_007)).unwrap();
		sandbox.file("install/tdata/key_datas", b"mine");
		let target = sandbox.0.join("install");
		assert!(has_data(&target));
		assert_eq!(copy(&source, &target, None, &Progress::default()), Err(Stop::HasData));
		assert_eq!(listing(&target), ["tdata/key_datas"]);
		assert_eq!(std::fs::read(target.join("tdata/key_datas")).unwrap(), b"mine");
	}
}
