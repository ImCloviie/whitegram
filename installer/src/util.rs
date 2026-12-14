use std::ffi::OsString;
use std::os::windows::ffi::{OsStrExt, OsStringExt};
use std::path::{Path, PathBuf};

pub fn wide(text: &str) -> Vec<u16> {
	text.encode_utf16().chain(std::iter::once(0)).collect()
}

pub fn wide_path(path: &Path) -> Vec<u16> {
	path.as_os_str().encode_wide().chain(std::iter::once(0)).collect()
}

pub fn from_wide(buffer: &[u16]) -> String {
	let end = buffer.iter().position(|&c| c == 0).unwrap_or(buffer.len());
	String::from_utf16_lossy(&buffer[..end])
}

pub fn path_from_wide(buffer: &[u16]) -> PathBuf {
	let end = buffer.iter().position(|&c| c == 0).unwrap_or(buffer.len());
	PathBuf::from(OsString::from_wide(&buffer[..end]))
}

/// # Safety
/// `pointer` must be null or point to a null-terminated UTF-16 string.
pub unsafe fn path_from_ptr(pointer: *const u16) -> PathBuf {
	if pointer.is_null() {
		return PathBuf::new();
	}
	let mut length = 0;
	while *pointer.add(length) != 0 {
		length += 1;
	}
	PathBuf::from(OsString::from_wide(std::slice::from_raw_parts(pointer, length)))
}

/// Decodes standard or URL-safe base64, skipping whitespace and padding.
pub fn b64(input: &str) -> Option<Vec<u8>> {
	let mut out = Vec::with_capacity(input.len() * 3 / 4);
	let mut acc = 0u32;
	let mut bits = 0;
	for byte in input.bytes() {
		let value = match byte {
			b'A'..=b'Z' => byte - b'A',
			b'a'..=b'z' => byte - b'a' + 26,
			b'0'..=b'9' => byte - b'0' + 52,
			b'+' | b'-' => 62,
			b'/' | b'_' => 63,
			b'=' | b'\r' | b'\n' | b' ' | b'\t' => continue,
			_ => return None,
		};
		acc = (acc << 6) | value as u32;
		bits += 6;
		if bits >= 8 {
			bits -= 8;
			out.push((acc >> bits) as u8);
		}
	}
	Some(out)
}

/// The base64 body of a single-block PEM text.
pub fn pem_body(pem: &str) -> String {
	pem.lines().filter(|line| !line.starts_with("-----")).collect()
}

/// Case-insensitive path comparison key without a trailing separator.
pub fn path_key(path: &Path) -> String {
	path.to_string_lossy()
		.replace('/', "\\")
		.trim_end_matches('\\')
		.to_lowercase()
}

/// The path as Windows shows it. Some programs register themselves with
/// forward slashes, and the "..." of a long path needs backslashes.
pub fn backslashes(path: &Path) -> PathBuf {
	PathBuf::from(path.to_string_lossy().replace('/', "\\"))
}

pub fn same_path(a: &Path, b: &Path) -> bool {
	path_key(a) == path_key(b)
}

pub fn is_inside(file: &Path, dir: &Path) -> bool {
	file.parent().is_some_and(|parent| same_path(parent, dir))
}

#[cfg(test)]
mod tests {
	use super::*;

	#[test]
	fn base64_both_alphabets() {
		assert_eq!(b64("aGVsbG8=").unwrap(), b"hello");
		assert_eq!(b64("-_8").unwrap(), [0xfb, 0xff]);
		assert_eq!(b64("+/8").unwrap(), [0xfb, 0xff]);
		assert!(b64("a!").is_none());
	}

	#[test]
	fn paths_compare_without_case_and_slash() {
		assert!(same_path(Path::new("C:\\Apps\\Whitegram\\"), Path::new("c:/apps/whitegram")));
		assert!(is_inside(Path::new("C:\\A\\Whitegram.exe"), Path::new("c:\\a")));
	}
}
