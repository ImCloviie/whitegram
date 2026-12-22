//! What the installer changes on the machine: files in the chosen folder,
//! shortcuts, the tg:// handler and the "Apps & features" entry. Everything
//! lives under the current user, no administrator rights are needed.

use std::ffi::c_void;
use std::fs;
use std::io;
use std::path::{Path, PathBuf};
use std::ptr::{null, null_mut};

use windows_sys::Win32::Foundation::{CloseHandle, ERROR_SUCCESS, INVALID_HANDLE_VALUE};
use windows_sys::Win32::System::Diagnostics::ToolHelp::{
	CreateToolhelp32Snapshot, Process32FirstW, Process32NextW, PROCESSENTRY32W, TH32CS_SNAPPROCESS,
};
use windows_sys::Win32::System::Registry::{
	RegCloseKey, RegDeleteKeyW, RegDeleteTreeW, RegEnumKeyExW, RegGetValueW, RegOpenKeyExW,
	RegSetKeyValueW, HKEY, HKEY_CURRENT_USER, KEY_READ, REG_DWORD, REG_SZ, RRF_RT_REG_SZ,
};
use windows_sys::Win32::System::Threading::{
	OpenProcess, QueryFullProcessImageNameW, PROCESS_QUERY_LIMITED_INFORMATION,
};
use windows_sys::Win32::UI::Shell::{
	FOLDERID_Desktop, FOLDERID_LocalAppData, FOLDERID_Programs, ShellExecuteW,
};
use windows_sys::Win32::UI::WindowsAndMessaging::SW_SHOWNORMAL;

use crate::package::File;
use crate::shell;
use crate::util::{from_wide, is_inside, path_from_wide, path_key, same_path, wide, wide_path};

pub const EXE: &str = "Whitegram.exe";
pub const UNINSTALLER: &str = "Uninstall.exe";
const DATA: &str = "tdata";
const STAGING: &str = ".whitegram-setup";
const UNINSTALL_ROOT: &str = r"Software\Microsoft\Windows\CurrentVersion\Uninstall";
const TG_COMMAND: &str = r"Software\Classes\tg\shell\open\command";
const DESKTOP_LINK: &str = "WhitegramDesktopLink";
const START_LINK: &str = "WhitegramStartLink";

// Everything the package or the running client puts next to the exe,
// except tdata. Uninstall removes these names and nothing else.
const OWNED: &[&str] = &[
	EXE,
	"Updater.exe",
	UNINSTALLER,
	"modules",
	"python",
	"python-runtime",
	"python-runtime.probe",
	"tupdates",
	"DebugLogs",
	"log.txt",
	STAGING,
];

pub struct Options {
	pub dir: PathBuf,
	pub desktop: bool,
	pub start_menu: bool,
	pub tg: bool,
}

pub fn default_dir() -> PathBuf {
	shell::known_folder(&FOLDERID_LocalAppData)
		.or_else(|| std::env::var_os("LOCALAPPDATA").map(PathBuf::from))
		.unwrap_or_else(|| PathBuf::from("C:\\"))
		.join("Whitegram")
}

pub mod reg {
	use super::*;

	fn name_ptr(name: &[u16]) -> *const u16 {
		// An empty name means the default value of the key.
		if name.len() > 1 { name.as_ptr() } else { null() }
	}

	pub fn read(key: &str, name: &str) -> Option<String> {
		read_in(HKEY_CURRENT_USER, key, name)
	}

	pub fn read_in(root: HKEY, key: &str, name: &str) -> Option<String> {
		let (key, name) = (wide(key), wide(name));
		let mut buffer = [0u16; 2048];
		let mut size = (buffer.len() * 2) as u32;
		let result = unsafe {
			RegGetValueW(
				root,
				key.as_ptr(),
				name_ptr(&name),
				RRF_RT_REG_SZ,
				null_mut(),
				buffer.as_mut_ptr() as *mut c_void,
				&mut size,
			)
		};
		(result == ERROR_SUCCESS).then(|| from_wide(&buffer))
	}

	pub fn write(key: &str, name: &str, value: &str) -> bool {
		let (key, name, value) = (wide(key), wide(name), wide(value));
		let result = unsafe {
			RegSetKeyValueW(
				HKEY_CURRENT_USER,
				key.as_ptr(),
				name_ptr(&name),
				REG_SZ,
				value.as_ptr() as *const c_void,
				(value.len() * 2) as u32,
			)
		};
		result == ERROR_SUCCESS
	}

	pub fn write_number(key: &str, name: &str, value: u32) {
		let (key, name) = (wide(key), wide(name));
		unsafe {
			RegSetKeyValueW(
				HKEY_CURRENT_USER,
				key.as_ptr(),
				name.as_ptr(),
				REG_DWORD,
				&value as *const u32 as *const c_void,
				4,
			);
		}
	}

	pub fn delete(key: &str) {
		let key = wide(key);
		unsafe {
			RegDeleteTreeW(HKEY_CURRENT_USER, key.as_ptr());
			RegDeleteKeyW(HKEY_CURRENT_USER, key.as_ptr());
		}
	}

	pub fn subkeys(key: &str) -> Vec<String> {
		subkeys_in(HKEY_CURRENT_USER, key)
	}

	pub fn subkeys_in(root: HKEY, key: &str) -> Vec<String> {
		let key = wide(key);
		let mut result = Vec::new();
		unsafe {
			let mut handle: HKEY = null_mut();
			if RegOpenKeyExW(root, key.as_ptr(), 0, KEY_READ, &mut handle) != ERROR_SUCCESS {
				return result;
			}
			for index in 0.. {
				let mut name = [0u16; 256];
				let mut length = name.len() as u32;
				let status = RegEnumKeyExW(
					handle,
					index,
					name.as_mut_ptr(),
					&mut length,
					null(),
					null_mut(),
					null_mut(),
					null_mut(),
				);
				if status != ERROR_SUCCESS {
					break;
				}
				result.push(from_wide(&name));
			}
			RegCloseKey(handle);
		}
		result
	}
}

/// Folders of every running Whitegram.exe.
pub fn running_dirs() -> Vec<PathBuf> {
	running_named(&[EXE]).iter().filter_map(|exe| exe.parent().map(Path::to_path_buf)).collect()
}

/// The exe that opens tg:// links for this user.
pub fn tg_handler() -> Option<PathBuf> {
	reg::read(TG_COMMAND, "").and_then(|command| command_exe(&command))
}

/// Full paths of the running processes with one of these exe names.
pub fn running_named(names: &[&str]) -> Vec<PathBuf> {
	let mut result = Vec::new();
	unsafe {
		let snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
		if snapshot == INVALID_HANDLE_VALUE {
			return result;
		}
		let mut entry: PROCESSENTRY32W = std::mem::zeroed();
		entry.dwSize = size_of::<PROCESSENTRY32W>() as u32;
		let mut more = Process32FirstW(snapshot, &mut entry);
		while more != 0 {
			let name = from_wide(&entry.szExeFile);
			if names.iter().any(|wanted| name.eq_ignore_ascii_case(wanted)) {
				let process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, entry.th32ProcessID);
				if !process.is_null() {
					let mut buffer = [0u16; 1024];
					let mut length = buffer.len() as u32;
					if QueryFullProcessImageNameW(process, 0, buffer.as_mut_ptr(), &mut length) != 0 {
						result.push(path_from_wide(&buffer));
					}
					CloseHandle(process);
				}
			}
			more = Process32NextW(snapshot, &mut entry);
		}
		CloseHandle(snapshot);
	}
	result
}

pub fn running_in(dir: &Path) -> bool {
	running_dirs().iter().any(|running| same_path(running, dir))
}

fn uninstall_keys() -> Vec<String> {
	reg::subkeys(UNINSTALL_ROOT)
		.into_iter()
		.filter(|name| name.starts_with("Whitegram"))
		.map(|name| format!("{UNINSTALL_ROOT}\\{name}"))
		.collect()
}

/// The exe a registered `"exe" args` command line starts.
fn command_exe(command: &str) -> Option<PathBuf> {
	let rest = command.strip_prefix('"')?;
	Some(PathBuf::from(&rest[..rest.find('"')?]))
}

/// A Whitegram already on this machine: running, installed or handling tg://.
pub fn find_existing() -> Option<PathBuf> {
	let mut candidates = running_dirs();
	candidates.extend(
		uninstall_keys()
			.iter()
			.filter_map(|key| reg::read(key, "InstallLocation"))
			.map(PathBuf::from),
	);
	if let Some(exe) = tg_handler().filter(|exe| exe.file_name().is_some_and(|name| name.eq_ignore_ascii_case(EXE))) {
		candidates.extend(exe.parent().map(Path::to_path_buf));
	}
	candidates.push(default_dir());
	candidates.into_iter().find(|dir| dir.join(EXE).is_file())
}

/// Writes the package next to the old files first and swaps them in only
/// when all of it is on disk, so a failed write leaves the old install whole.
pub fn install_files(dir: &Path, unpacked: &[u8], files: &[File]) -> io::Result<()> {
	fs::create_dir_all(dir)?;
	let staging = dir.join(STAGING);
	let _ = fs::remove_dir_all(&staging);
	for file in files {
		let path = staging.join(&file.name);
		fs::create_dir_all(path.parent().unwrap_or(&staging))?;
		fs::write(&path, &unpacked[file.start..file.start + file.length])?;
	}
	// The exe goes first: if a running client locks it, nothing has changed yet.
	let mut order: Vec<&File> = files.iter().collect();
	order.sort_by_key(|file| file.name != EXE);
	for file in order {
		let target = dir.join(&file.name);
		fs::create_dir_all(target.parent().unwrap_or(dir))?;
		fs::rename(staging.join(&file.name), &target)?;
	}
	let _ = fs::remove_dir_all(&staging);
	Ok(())
}

/// The registry key of the install in `dir`, or a free one for a new install.
fn uninstall_key(dir: &Path, create: bool) -> Option<String> {
	let keys = uninstall_keys();
	let own = keys.iter().find(|key| {
		reg::read(key, "InstallLocation").is_some_and(|location| same_path(Path::new(&location), dir))
	});
	if own.is_some() || !create {
		return own.cloned();
	}
	let plain = format!("{UNINSTALL_ROOT}\\Whitegram");
	if !keys.contains(&plain) {
		return Some(plain);
	}
	// A second install next to another one: FNV-1a of the folder keeps keys apart.
	let hash = path_key(dir).bytes().fold(0x811c9dc5u32, |hash, byte| (hash ^ byte as u32).wrapping_mul(0x01000193));
	Some(format!("{plain}-{hash:08x}"))
}

/// "Whitegram.lnk", or a numbered name when that one belongs to another install.
fn free_link(folder: &Path, dir: &Path) -> PathBuf {
	let mut link = folder.join("Whitegram.lnk");
	for number in 2..10 {
		let foreign = link.exists()
			&& !shell::shortcut_target(&link).is_some_and(|target| is_inside(&target, dir));
		if !foreign {
			break;
		}
		link = folder.join(format!("Whitegram ({number}).lnk"));
	}
	link
}

fn tg_command(dir: &Path) -> String {
	// The exact string the client writes in base_url_scheme_win.cpp
	// (empty arguments leave two spaces), so its own check finds it valid.
	format!("\"{}\"  -- \"%1\"", dir.join(EXE).display())
}

/// Shortcuts, tg://, the uninstaller and its registry entry.
pub fn register(options: &Options, version: &str, size_kb: u32) -> io::Result<()> {
	let dir = &options.dir;
	let exe = dir.join(EXE);
	let uninstaller = dir.join(UNINSTALLER);
	let own = std::env::current_exe()?;
	if !same_path(&own, &uninstaller) {
		fs::copy(&own, &uninstaller)?;
	}
	let key = uninstall_key(dir, true).ok_or_else(|| io::Error::other("no registry key"))?;

	let _com = shell::Apartment::enter();
	let links = [
		(options.desktop, FOLDERID_Desktop, DESKTOP_LINK),
		(options.start_menu, FOLDERID_Programs, START_LINK),
	];
	for (wanted, folder, value) in links {
		if !wanted {
			continue;
		}
		let Some(folder) = shell::known_folder(&folder) else {
			continue;
		};
		let link = reg::read(&key, value).map(PathBuf::from).unwrap_or_else(|| free_link(&folder, dir));
		if shell::create_shortcut(&link, &exe, dir) {
			reg::write(&key, value, &link.to_string_lossy());
		}
	}

	if options.tg {
		reg::write(r"Software\Classes\tg", "URL Protocol", "");
		reg::write(r"Software\Classes\tg", "", "URL:Telegram Link");
		reg::write(r"Software\Classes\tg\DefaultIcon", "", &format!("\"{},1\"", exe.display()));
		reg::write(TG_COMMAND, "", &tg_command(dir));
	}

	let quoted = format!("\"{}\"", uninstaller.display());
	if !reg::write(&key, "DisplayName", "Whitegram") {
		return Err(io::Error::other("could not write the uninstall entry"));
	}
	reg::write(&key, "DisplayVersion", version);
	reg::write(&key, "Publisher", "Whitegram");
	reg::write(&key, "InstallLocation", &dir.to_string_lossy());
	reg::write(&key, "DisplayIcon", &exe.to_string_lossy());
	reg::write(&key, "UninstallString", &format!("{quoted} --uninstall"));
	reg::write(&key, "QuietUninstallString", &format!("{quoted} --uninstall --silent"));
	reg::write_number(&key, "NoModify", 1);
	reg::write_number(&key, "NoRepair", 1);
	reg::write_number(&key, "EstimatedSize", size_kb);
	Ok(())
}

/// Removes the install from `dir`. Accounts in tdata stay unless asked.
pub fn uninstall(dir: &Path, remove_data: bool) -> io::Result<()> {
	// The exe goes first: if it is locked, the install stays complete.
	let exe = dir.join(EXE);
	if exe.exists() {
		fs::remove_file(&exe)?;
	}
	let key = uninstall_key(dir, false);
	{
		let _com = shell::Apartment::enter();
		let mut links: Vec<PathBuf> = key
			.iter()
			.flat_map(|key| [reg::read(key, DESKTOP_LINK), reg::read(key, START_LINK)])
			.flatten()
			.map(PathBuf::from)
			.collect();
		// The client makes this one itself on its first run.
		links.extend(shell::known_folder(&FOLDERID_Programs).map(|folder| folder.join("Whitegram.lnk")));
		for link in links {
			if shell::shortcut_target(&link).is_some_and(|target| is_inside(&target, dir)) {
				let _ = fs::remove_file(link);
			}
		}
	}
	for class in ["tg", "Whitegram.tg"] {
		let command = reg::read(&format!("Software\\Classes\\{class}\\shell\\open\\command"), "");
		let ours = command
			.and_then(|command| command_exe(&command))
			.is_some_and(|registered| same_path(&registered, &exe));
		if ours {
			reg::delete(&format!("Software\\Classes\\{class}"));
		}
	}

	let mut names: Vec<String> = OWNED.iter().map(|name| name.to_string()).collect();
	if remove_data {
		names.push(DATA.to_owned());
	}
	for entry in fs::read_dir(dir)?.flatten() {
		let name = entry.file_name().to_string_lossy().into_owned();
		let log = name.starts_with("log_start") && name.ends_with(".txt");
		let own = same_path(&entry.path(), &std::env::current_exe().unwrap_or_default());
		if own || !(log || names.iter().any(|owned| owned.eq_ignore_ascii_case(&name))) {
			continue;
		}
		let path = entry.path();
		let _ = if path.is_dir() { fs::remove_dir_all(path) } else { fs::remove_file(path) };
	}
	// Fails, as it should, when tdata or the user's own files remain.
	let _ = fs::remove_dir(dir);
	if let Some(key) = key {
		reg::delete(&key);
	}
	Ok(())
}

pub fn launch(dir: &Path) {
	let (exe, dir, verb) = (wide_path(&dir.join(EXE)), wide_path(dir), wide("open"));
	unsafe {
		ShellExecuteW(null_mut(), verb.as_ptr(), exe.as_ptr(), null(), dir.as_ptr(), SW_SHOWNORMAL);
	}
}

#[cfg(test)]
mod tests {
	use super::*;

	fn file(name: &str, start: usize, length: usize) -> File {
		File { name: name.to_owned(), start, length }
	}

	#[test]
	fn files_replace_old_ones_and_keep_tdata() {
		let dir = std::env::temp_dir().join(format!("wg-setup-test-{}", std::process::id()));
		let _ = fs::remove_dir_all(&dir);
		fs::create_dir_all(dir.join(DATA)).unwrap();
		fs::write(dir.join(DATA).join("key_datas"), b"account").unwrap();
		fs::write(dir.join(EXE), b"old").unwrap();

		let files = [file(EXE, 0, 3), file("modules/x64/d3d/a.dll", 3, 2)];
		install_files(&dir, b"newdl", &files).unwrap();
		assert_eq!(fs::read(dir.join(EXE)).unwrap(), b"new");
		assert_eq!(fs::read(dir.join("modules/x64/d3d/a.dll")).unwrap(), b"dl");
		assert_eq!(fs::read(dir.join(DATA).join("key_datas")).unwrap(), b"account");
		assert!(!dir.join(STAGING).exists());

		// Uninstall without the data flag leaves tdata and foreign files.
		fs::write(dir.join("notes.txt"), b"mine").unwrap();
		fs::write(dir.join("log_start0.txt"), b"log").unwrap();
		uninstall(&dir, false).unwrap();
		assert!(!dir.join(EXE).exists() && !dir.join("modules").exists());
		assert!(!dir.join("log_start0.txt").exists());
		assert!(dir.join(DATA).join("key_datas").exists() && dir.join("notes.txt").exists());

		fs::remove_file(dir.join("notes.txt")).unwrap();
		uninstall(&dir, true).unwrap();
		assert!(!dir.exists());
	}

	#[test]
	fn command_exe_is_extracted() {
		let exe = command_exe(r#""E:\whitegram\Whitegram.exe"  -- "%1""#).unwrap();
		assert_eq!(exe, PathBuf::from(r"E:\whitegram\Whitegram.exe"));
		assert!(command_exe("no quotes").is_none());
	}
}
