//! The installer updates itself before it installs anything. The feed may
//! name a newer build; it is downloaded over the connection that is already
//! open, its signature is verified the same way as the client package
//! (`package::verify_setup`), and only then is it written to disk and started
//! with this command line. Any failure means "carry on with this build": the
//! self-update must never stand between the user and the install.

use std::os::windows::io::AsRawHandle;
use std::path::{Path, PathBuf};
use std::process::{Child, Command};
use std::time::{SystemTime, UNIX_EPOCH};

use crate::feed::Setup;
use crate::{net, package};

const fn number(text: &str) -> u32 {
	let bytes = text.as_bytes();
	let (mut index, mut value) = (0, 0);
	while index < bytes.len() {
		value = value * 10 + (bytes[index] - b'0') as u32;
		index += 1;
	}
	value
}

/// The version from Cargo.toml as major * 10000 + minor * 100 + patch.
pub const VERSION: u32 = number(env!("CARGO_PKG_VERSION_MAJOR")) * 10000
	+ number(env!("CARGO_PKG_VERSION_MINOR")) * 100
	+ number(env!("CARGO_PKG_VERSION_PATCH"));

/// The downloaded copy: `%TEMP%\WhitegramSetup-<version>.exe`.
const PREFIX: &str = "WhitegramSetup-";
const MAX_SIZE: usize = 32 * 1024 * 1024;

fn is_copy_name(path: &Path) -> bool {
	path.file_name().is_some_and(|name| name.to_string_lossy().starts_with(PREFIX))
}

/// Is this process the downloaded copy, which removes itself when it exits.
pub fn is_update_copy(own: &Path) -> bool {
	is_copy_name(own) && own.parent().is_some_and(|dir| crate::util::same_path(dir, &std::env::temp_dir()))
}

/// Copies left by earlier updates. The running one is locked and stays.
fn sweep(dir: &Path) {
	for entry in std::fs::read_dir(dir).into_iter().flatten().flatten() {
		let path = entry.path();
		let ours = is_copy_name(&path)
			&& path.extension().is_some_and(|kind| kind.eq_ignore_ascii_case("exe") || kind.eq_ignore_ascii_case("part"));
		if ours {
			let _ = std::fs::remove_file(path);
		}
	}
}

/// Downloads, verifies and starts the installer the feed offers. `russian`
/// is the language chosen in the window, when there is a window.
pub fn start(setup: &Setup, russian: Option<bool>) -> Result<Child, String> {
	let data = net::get(&setup.link, MAX_SIZE, None).map_err(|error| format!("download failed: {error:?}"))?;
	let now = SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |time| time.as_secs() as i64);
	let envelope = package::verify_setup(&data, VERSION, setup.version, now)
		.map_err(|reason| format!("signature check failed: {reason}"))?;

	// Nothing unverified touches the disk, and nothing gets the name of an
	// executable before it is whole.
	let dir = std::env::temp_dir();
	sweep(&dir);
	let path = dir.join(format!("{PREFIX}{}.exe", setup.version));
	let part = path.with_extension("part");
	let written = std::fs::write(&part, envelope.payload).and_then(|()| std::fs::rename(&part, &path));
	if let Err(error) = written {
		let _ = std::fs::remove_file(&part);
		return Err(format!("could not write {}: {error}", path.display()));
	}

	// Started by its full path, with this command line and what the new
	// copy needs to know: where it came from, so it does not update again.
	let mut command = Command::new(&path);
	command.args(std::env::args_os().skip(1));
	command.arg("--updated-from").arg(VERSION.to_string());
	command.arg("--wait-pid").arg(std::process::id().to_string());
	if let Ok(own) = std::env::current_exe() {
		command.arg("--origin").arg(own);
	}
	if let Some(russian) = russian {
		command.arg("--lang").arg(if russian { "ru" } else { "en" });
	}
	command.spawn().map_err(|error| {
		let _ = std::fs::remove_file(&path);
		format!("could not start {}: {error}", path.display())
	})
}

/// Waits until the new copy has its window on screen, so the old window can
/// close under it without a gap.
pub fn wait_shown(child: &Child) {
	use windows_sys::Win32::System::Threading::WaitForInputIdle;
	unsafe { WaitForInputIdle(child.as_raw_handle() as _, 3000) };
}

/// In the new copy: once the old process is gone, the file the user started
/// is replaced, so the next start is already the new version.
pub fn replace_origin(old_pid: u32, origin: PathBuf) {
	std::thread::spawn(move || {
		crate::wait_for_exit(old_pid);
		let Ok(own) = std::env::current_exe() else { return };
		let is_exe = origin.extension().is_some_and(|kind| kind.eq_ignore_ascii_case("exe"));
		if is_exe && origin.is_file() && !crate::util::same_path(&own, &origin) {
			let _ = std::fs::copy(own, origin);
		}
	});
}

#[cfg(test)]
mod tests {
	use super::*;

	#[test]
	fn version_comes_from_cargo() {
		assert_eq!(number("0"), 0);
		assert_eq!(number("12"), 12);
		let text = format!("{}.{}.{}", VERSION / 10000, VERSION / 100 % 100, VERSION % 100);
		assert_eq!(text, env!("CARGO_PKG_VERSION"));
	}

	#[test]
	fn only_named_copies_in_temp_are_update_copies() {
		let temp = std::env::temp_dir();
		assert!(is_update_copy(&temp.join("WhitegramSetup-10200.exe")));
		assert!(!is_update_copy(&temp.join("WhitegramSetup.exe")));
		assert!(!is_update_copy(Path::new("C:\\Downloads\\WhitegramSetup-10200.exe")));
	}
}
