//! The update feed served at `/current`, the same JSON the client reads
//! in `Telegram/SourceFiles/core/update_checker.cpp` (ParseCommonMap).

use serde_json::Value;

#[derive(Clone, Debug, PartialEq)]
pub struct Release {
	/// AppVersion, for example 7030713.
	pub version: u32,
	/// Server path of the signed package, for example `/updates/td-update-win-x64-7030713`.
	pub link: String,
}

pub fn parse(json: &[u8]) -> Result<Release, &'static str> {
	let root: Value = serde_json::from_slice(json).map_err(|_| "feed is not JSON")?;
	let stable = root
		.get("win64")
		.and_then(|platform| platform.get("stable"))
		.ok_or("feed has no win64.stable")?;
	let released = stable.get("released").ok_or("feed has no released version")?;
	// The client accepts a number or a "version[:...]" string.
	let version = match released {
		Value::Number(number) => number.as_u64(),
		Value::String(text) => text.split(':').next().and_then(|v| v.trim().parse().ok()),
		_ => None,
	}
	.filter(|&version| version > 0 && version <= 999_999_999)
	.ok_or("bad released version")? as u32;
	let link = stable.get("link").and_then(Value::as_str).ok_or("feed has no link")?;
	if !safe_link(link) {
		return Err("bad package link");
	}
	Ok(Release { version, link: link.to_owned() })
}

/// A newer build of this installer, the optional `setup` section of the feed:
/// `{"released": 10100, "link": "/updates/WhitegramSetup-10100"}`.
#[derive(Clone, Debug, PartialEq)]
pub struct Setup {
	/// major * 10000 + minor * 100 + patch.
	pub version: u32,
	/// Server path of the signed installer envelope.
	pub link: String,
}

pub fn parse_setup(json: &[u8]) -> Option<Setup> {
	let root: Value = serde_json::from_slice(json).ok()?;
	let setup = root.get("setup")?;
	let version = setup.get("released")?.as_u64().filter(|&v| v > 0 && v <= 999_999_999)? as u32;
	let link = setup.get("link")?.as_str().filter(|link| safe_link(link))?;
	Some(Setup { version, link: link.to_owned() })
}

/// Only a plain path under /updates/ on our own server is followed.
fn safe_link(link: &str) -> bool {
	link.starts_with("/updates/")
		&& link.len() <= 200
		&& !link.contains("..")
		&& link.bytes().all(|b| b.is_ascii_alphanumeric() || b"/-_.".contains(&b))
}

/// 7030713 -> "3.7.13" (the pre-beta numbering of `release.py`).
pub fn display_version(version: u32) -> String {
	format!("{}.{}.{}", version / 10000 % 100, version / 100 % 100, version % 100)
}

#[cfg(test)]
mod tests {
	use super::*;

	const SAMPLE: &str = r#"{
		"win64": {"stable": {"released": 7030713, "link": "/updates/td-update-win-x64-7030713"}},
		"win": {"stable": {"released": 7020001, "link": "/updates/td-update-win-x64-7020001"}},
		"android": {"stable": {"released": 49, "link": "/updates/Whitegram4A-1.4.9.apk"}}
	}"#;

	#[test]
	fn parses_server_feed() {
		let release = parse(SAMPLE.as_bytes()).unwrap();
		assert_eq!(release.version, 7030713);
		assert_eq!(release.link, "/updates/td-update-win-x64-7030713");
		assert_eq!(display_version(release.version), "3.7.13");
	}

	#[test]
	fn accepts_string_version() {
		let json = r#"{"win64":{"stable":{"released":"7030713:x","link":"/updates/a"}}}"#;
		assert_eq!(parse(json.as_bytes()).unwrap().version, 7030713);
	}

	#[test]
	fn setup_section_is_optional_and_checked() {
		assert_eq!(parse_setup(SAMPLE.as_bytes()), None);
		let with = |setup: &str| format!(r#"{{"win64":{{}},"setup":{setup}}}"#);
		let good = with(r#"{"released":10100,"link":"/updates/WhitegramSetup-10100"}"#);
		let setup = parse_setup(good.as_bytes()).unwrap();
		assert_eq!((setup.version, setup.link.as_str()), (10100, "/updates/WhitegramSetup-10100"));
		for bad in [
			r#"{"released":0,"link":"/updates/a"}"#,
			r#"{"released":"10100","link":"/updates/a"}"#,
			r#"{"released":10100,"link":"https://evil.example/a.exe"}"#,
			r#"{"released":10100,"link":"/updates/../a"}"#,
			r#"{"released":10100}"#,
		] {
			assert_eq!(parse_setup(with(bad).as_bytes()), None, "{bad}");
		}
	}

	#[test]
	fn rejects_bad_feeds() {
		for json in [
			"not json",
			r#"{"win":{"stable":{"released":1,"link":"/updates/a"}}}"#,
			r#"{"win64":{"stable":{"released":0,"link":"/updates/a"}}}"#,
			r#"{"win64":{"stable":{"released":7030713}}}"#,
			r#"{"win64":{"stable":{"released":7030713,"link":"https://evil.example/a"}}}"#,
			r#"{"win64":{"stable":{"released":7030713,"link":"/updates/../admin"}}}"#,
			r#"{"win64":{"stable":{"released":7030713,"link":"/updates/a?x=1"}}}"#,
		] {
			assert!(parse(json.as_bytes()).is_err(), "{json}");
		}
	}
}
