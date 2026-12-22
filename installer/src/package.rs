//! The signed update package (`td-update-win-x64-<version>`), a Rust port
//! of the client's checks in `Telegram/SourceFiles/core/update_verify.cpp`
//! and `update_unpack.cpp`. Everything is verified before any byte reaches
//! the LZMA or file-list parsers.
//!
//! Layout: "TDUP", u32 format = 2, u8 channel, u8 os, u8 arch, u64 version,
//! u64 created, manifest, manifest signature, signatures, payload (all
//! little-endian, blobs prefixed by a u32 length). Each signature is
//! Ed25519 over `signed region || SHA-256(payload)`.

use std::collections::HashSet;
use std::io::Read;

use ed25519_dalek::{Signature, VerifyingKey};
use serde_json::Value;
use sha2::{Digest, Sha256};

const ROOT_PEM: &str = include_str!("../../Telegram/Resources/update_whitegram/root-public.pem");
const HELD_MANIFEST: &[u8] =
	include_bytes!("../../Telegram/Resources/update_whitegram/manifest.min.json");
const HELD_SIGNATURE: &[u8] =
	include_bytes!("../../Telegram/Resources/update_whitegram/manifest.sig");

const MAX_MANIFEST: usize = 256 * 1024;
const MAX_MANIFEST_SIGNATURE: usize = 256;
const MAX_SIGNATURES: u32 = 16;
const MAX_KEY_ID: usize = 64;
const MAX_SIGNATURE: usize = 512;
const MAX_KEYS: usize = 64;
const MAX_CHANNELS: usize = 16;
const MAX_GROUPS: usize = 8;
const MAX_GROUP_KEYS: usize = 16;
const MAX_REVOKED: usize = 64;
pub const MAX_PAYLOAD: usize = 256 * 1024 * 1024;
const MAX_UNPACKED: usize = 1024 * 1024 * 1024;

const CHANNEL_STABLE: u8 = 0;
const OS_WINDOWS: u8 = 0;
const ARCH_X64: u8 = 1;

type Error = &'static str;

pub struct Envelope<'a> {
	pub channel: u8,
	pub os: u8,
	pub arch: u8,
	pub version: u64,
	manifest: &'a [u8],
	manifest_signature: &'a [u8],
	signatures: Vec<(&'a [u8], &'a [u8])>,
	pub payload: &'a [u8],
	signed_region: &'a [u8],
}

impl Envelope<'_> {
	/// AppVersion, the high half of the envelope version.
	pub fn base(&self) -> u32 {
		(self.version >> 32) as u32
	}
}

struct Reader<'a> {
	data: &'a [u8],
	offset: usize,
}

impl<'a> Reader<'a> {
	fn bytes(&mut self, count: usize) -> Option<&'a [u8]> {
		let end = self.offset.checked_add(count)?;
		let result = self.data.get(self.offset..end)?;
		self.offset = end;
		Some(result)
	}
	fn u8(&mut self) -> Option<u8> {
		Some(self.bytes(1)?[0])
	}
	fn u32(&mut self) -> Option<u32> {
		Some(u32::from_le_bytes(self.bytes(4)?.try_into().ok()?))
	}
	fn u64(&mut self) -> Option<u64> {
		Some(u64::from_le_bytes(self.bytes(8)?.try_into().ok()?))
	}
	/// A blob with a u32 length in 1..=limit.
	fn blob(&mut self, limit: usize) -> Option<&'a [u8]> {
		let length = self.u32()? as usize;
		if length == 0 || length > limit {
			return None;
		}
		self.bytes(length)
	}
}

/// The client package. The installer's own update has the same layout under
/// another magic: the magic is the first signed bytes, so a signature made
/// for one kind never verifies for the other.
pub const CLIENT: &[u8; 4] = b"TDUP";
pub const SETUP: &[u8; 4] = b"WGSU";

pub fn parse_envelope<'a>(data: &'a [u8], magic: &[u8; 4]) -> Result<Envelope<'a>, Error> {
	let mut reader = Reader { data, offset: 0 };
	if reader.bytes(4) != Some(&magic[..]) {
		return Err("bad envelope magic");
	}
	if reader.u32() != Some(2) {
		return Err("bad envelope format");
	}
	let channel = reader.u8().filter(|&v| v <= 3).ok_or("bad envelope channel")?;
	let os = reader.u8().filter(|&v| v <= 2).ok_or("bad envelope os")?;
	let arch = reader.u8().filter(|&v| v <= 2).ok_or("bad envelope arch")?;
	let version = reader.u64().ok_or("bad envelope version")?;
	reader.u64().ok_or("bad envelope timestamp")?;
	let manifest = reader.blob(MAX_MANIFEST).ok_or("bad envelope manifest")?;
	let signed_region = &data[..reader.offset];
	let manifest_signature = reader
		.blob(MAX_MANIFEST_SIGNATURE)
		.ok_or("bad envelope manifest signature")?;
	let count = reader
		.u32()
		.filter(|&count| count <= MAX_SIGNATURES)
		.ok_or("bad envelope signature count")?;
	let mut signatures = Vec::with_capacity(count as usize);
	for _ in 0..count {
		let id = reader.blob(MAX_KEY_ID).ok_or("bad envelope key id")?;
		let signature = reader.blob(MAX_SIGNATURE).ok_or("bad envelope signature")?;
		signatures.push((id, signature));
	}
	let payload = reader.blob(MAX_PAYLOAD).ok_or("bad envelope payload")?;
	if reader.offset != data.len() {
		return Err("trailing envelope data");
	}
	Ok(Envelope {
		channel,
		os,
		arch,
		version,
		manifest,
		manifest_signature,
		signatures,
		payload,
		signed_region,
	})
}

struct Key {
	id: String,
	x: [u8; 32],
	expires: i64,
}

struct Manifest {
	version: u32,
	keys: Vec<Key>,
	channels: Vec<(String, Vec<Vec<String>>)>,
	revoked: Vec<String>,
}

fn ed25519_valid(key: &[u8; 32], message: &[u8], signature: &[u8]) -> bool {
	let Ok(key) = VerifyingKey::from_bytes(key) else {
		return false;
	};
	let Ok(signature) = Signature::from_slice(signature) else {
		return false;
	};
	key.verify_strict(message, &signature).is_ok()
}

fn key_id(value: &Value) -> Option<String> {
	value
		.as_str()
		.filter(|id| !id.is_empty() && id.len() <= MAX_KEY_ID)
		.map(str::to_owned)
}

/// The root signature is checked before the JSON parser sees the bytes.
fn verified_manifest(json: &[u8], signature: &[u8], root: &[u8; 32]) -> Result<Manifest, Error> {
	if json.is_empty() || json.len() > MAX_MANIFEST {
		return Err("bad manifest size");
	}
	if !ed25519_valid(root, json, signature) {
		return Err("bad manifest root signature");
	}
	let root: Value = serde_json::from_slice(json).map_err(|_| "manifest is not JSON")?;
	if root.get("format").and_then(Value::as_f64) != Some(1.0) {
		return Err("bad manifest format");
	}
	let version = root
		.get("manifest_version")
		.and_then(Value::as_u64)
		.filter(|&v| (1..=u32::MAX as u64).contains(&v))
		.ok_or("bad manifest version")? as u32;

	let list = root.get("keys").and_then(Value::as_array).ok_or("bad manifest keys")?;
	if list.len() > MAX_KEYS {
		return Err("bad manifest keys");
	}
	let mut keys: Vec<Key> = Vec::new();
	for entry in list {
		let id = entry.get("id").and_then(key_id).ok_or("bad manifest keys")?;
		if keys.iter().any(|key| key.id == id) {
			return Err("bad manifest keys");
		}
		let expires = match entry.get("expires") {
			None => 0,
			Some(value) => value.as_i64().filter(|&v| v > 0).ok_or("bad manifest keys")?,
		};
		// ES256 keys of a future manifest are skipped: such a key can
		// never satisfy a group here, which only makes the check stricter.
		if entry.get("alg").and_then(Value::as_str) != Some("Ed25519") {
			continue;
		}
		let x = entry
			.get("x")
			.and_then(Value::as_str)
			.and_then(crate::util::b64)
			.and_then(|bytes| <[u8; 32]>::try_from(bytes).ok())
			.ok_or("bad manifest keys")?;
		keys.push(Key { id, x, expires });
	}

	let map = root
		.get("channels")
		.and_then(Value::as_object)
		.filter(|map| map.len() <= MAX_CHANNELS)
		.ok_or("bad manifest channels")?;
	let mut channels = Vec::new();
	for (name, value) in map {
		let groups = value
			.as_array()
			.filter(|groups| !groups.is_empty() && groups.len() <= MAX_GROUPS)
			.ok_or("bad manifest channels")?;
		let mut parsed = Vec::new();
		for group in groups {
			let ids = group
				.as_array()
				.filter(|ids| !ids.is_empty() && ids.len() <= MAX_GROUP_KEYS)
				.ok_or("bad manifest channels")?;
			let ids: Option<Vec<String>> = ids.iter().map(key_id).collect();
			parsed.push(ids.ok_or("bad manifest channels")?);
		}
		channels.push((name.clone(), parsed));
	}

	let revoked = root
		.get("revoked")
		.and_then(Value::as_array)
		.filter(|list| list.len() <= MAX_REVOKED)
		.ok_or("bad manifest revoked list")?;
	let revoked: Option<Vec<String>> = revoked.iter().map(key_id).collect();

	Ok(Manifest {
		version,
		keys,
		channels,
		revoked: revoked.ok_or("bad manifest revoked list")?,
	})
}

/// AND-of-ORs: every group of the stable channel needs one listed, not
/// revoked, not expired key with a valid signature.
fn authorized(manifest: &Manifest, envelope: &Envelope, now: i64) -> bool {
	let Some((_, groups)) = manifest.channels.iter().find(|(name, _)| name == "stable") else {
		return false;
	};
	let mut input = envelope.signed_region.to_vec();
	input.extend_from_slice(&Sha256::digest(envelope.payload));
	!groups.is_empty()
		&& groups.iter().all(|group| {
			group.iter().any(|id| {
				if manifest.revoked.contains(id) {
					return false;
				}
				let Some(key) = manifest.keys.iter().find(|key| &key.id == id) else {
					return false;
				};
				if key.expires > 0 && key.expires <= now {
					return false;
				}
				envelope.signatures.iter().any(|(signer, signature)| {
					*signer == id.as_bytes() && ed25519_valid(&key.x, &input, signature)
				})
			})
		})
}

fn root_key() -> Result<[u8; 32], Error> {
	// Test builds only: a throwaway root key next to the folder "server".
	#[cfg(feature = "selftest")]
	if let Some(dir) = std::env::var_os("WG_FEED_DIR") {
		let key = std::fs::read(std::path::Path::new(&dir).join("root.pub")).map_err(|_| "bad root key")?;
		return key.try_into().map_err(|_| "bad root key");
	}
	// SubjectPublicKeyInfo of an Ed25519 key: a fixed 12-byte prefix, then the key.
	const PREFIX: [u8; 12] = [0x30, 0x2a, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x70, 0x03, 0x21, 0x00];
	let der = crate::util::b64(&crate::util::pem_body(ROOT_PEM)).ok_or("bad root key")?;
	if der.len() != 44 || der[..12] != PREFIX {
		return Err("bad root key");
	}
	Ok(der[12..].try_into().unwrap())
}

/// Full verification with the key material embedded from the client sources.
/// `expected_base` is the version the feed promised, when there is a feed.
pub fn verify(data: &[u8], expected_base: Option<u32>, now: i64) -> Result<Envelope<'_>, Error> {
	verify_with(data, CLIENT, &root_key()?, held(), expected_base, now)
}

/// A newer build of this installer: the payload is the exe itself. `own`
/// is the running version, `expected` the one the feed promised.
pub fn verify_setup(data: &[u8], own: u32, expected: u32, now: i64) -> Result<Envelope<'_>, Error> {
	verify_setup_with(data, &root_key()?, held(), own, expected, now)
}

fn verify_setup_with<'a>(
	data: &'a [u8],
	root: &[u8; 32],
	held: Option<(&[u8], &[u8])>,
	own: u32,
	expected: u32,
	now: i64,
) -> Result<Envelope<'a>, Error> {
	let envelope = verify_with(data, SETUP, root, held, Some(expected), now)?;
	// Strictly newer: a signed old installer is not an update.
	if envelope.base() <= own {
		return Err("installer is not newer than this one");
	}
	Ok(envelope)
}

fn held() -> Option<(&'static [u8], &'static [u8])> {
	#[cfg(feature = "selftest")]
	if std::env::var_os("WG_FEED_DIR").is_some() {
		return None;
	}
	Some((HELD_MANIFEST, HELD_SIGNATURE))
}

fn verify_with<'a>(
	data: &'a [u8],
	magic: &[u8; 4],
	root: &[u8; 32],
	held: Option<(&[u8], &[u8])>,
	expected_base: Option<u32>,
	now: i64,
) -> Result<Envelope<'a>, Error> {
	let envelope = parse_envelope(data, magic)?;
	if envelope.os != OS_WINDOWS || envelope.arch != ARCH_X64 {
		return Err("package is not for 64-bit Windows");
	}
	let carried = verified_manifest(envelope.manifest, envelope.manifest_signature, root)?;
	// The newest manifest wins, so a key revoked after this installer was
	// built stays revoked and an old package cannot bring old keys back.
	let held = held.and_then(|(json, signature)| verified_manifest(json, signature, root).ok());
	let manifest = match held {
		Some(held) if held.version >= carried.version => held,
		_ => carried,
	};
	if envelope.channel != CHANNEL_STABLE {
		return Err("package is not from the stable channel");
	}
	if !authorized(&manifest, &envelope, now) {
		return Err("no valid signature");
	}
	if envelope.version & 0xFFFF_FFFF != 0 {
		return Err("package is a canary build");
	}
	if expected_base.is_some_and(|base| base != envelope.base()) {
		return Err("package version differs from the feed");
	}
	Ok(envelope)
}

/// Payload: 5 bytes of LZMA props, i32 unpacked size, raw LZMA stream.
pub fn decompress(payload: &[u8]) -> Result<Vec<u8>, Error> {
	if payload.len() <= 9 {
		return Err("bad compressed payload size");
	}
	let dictionary = u32::from_le_bytes(payload[1..5].try_into().unwrap());
	let size = i32::from_le_bytes(payload[5..9].try_into().unwrap());
	if size <= 0 || size as usize > MAX_UNPACKED {
		return Err("bad unpacked payload size");
	}
	let mut reader =
		lzma_rust2::LzmaReader::new_with_props(&payload[9..], size as u64, payload[0], dictionary, None)
			.map_err(|_| "bad LZMA header")?;
	let mut result = vec![0u8; size as usize];
	reader.read_exact(&mut result).map_err(|_| "could not decompress the package")?;
	Ok(result)
}

pub struct File {
	/// Relative path with forward slashes.
	pub name: String,
	pub start: usize,
	pub length: usize,
}

/// The same rules as SafeName() in update_unpack.cpp.
fn safe_name(name: &str) -> bool {
	if name.is_empty() || name.chars().any(|c| (c as u32) < 32 || "\\:<>\"|?*".contains(c)) {
		return false;
	}
	name.split('/').all(|part| {
		if part.is_empty() || part == "." || part == ".." || part.ends_with(['.', ' ']) {
			return false;
		}
		let stem = part.split('.').next().unwrap_or("").trim().to_uppercase();
		let device = ["CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"].contains(&stem.as_str())
			|| (stem.chars().count() == 4
				&& (stem.starts_with("COM") || stem.starts_with("LPT"))
				&& stem.ends_with(|c: char| ('1'..='9').contains(&c) || "\u{b9}\u{b2}\u{b3}".contains(c)));
		!device
	})
}

/// Parses the QDataStream (big-endian) file list: u32 version, u32 count,
/// then per file a UTF-16 name, u32 size and a length-prefixed body.
pub fn list_files(unpacked: &[u8], base: u32) -> Result<Vec<File>, Error> {
	fn be32(data: &[u8], offset: &mut usize) -> Option<u32> {
		let bytes = data.get(*offset..offset.checked_add(4)?)?;
		*offset += 4;
		Some(u32::from_be_bytes(bytes.try_into().ok()?))
	}
	let mut offset = 0;
	let version = be32(unpacked, &mut offset).ok_or("truncated file list")?;
	let count = be32(unpacked, &mut offset).ok_or("truncated file list")?;
	if version != base {
		return Err("inner version does not match the envelope");
	}
	if count == 0 || count as usize > unpacked.len() / 14 {
		return Err("bad file count");
	}
	let mut files = Vec::with_capacity(count as usize);
	let mut seen = HashSet::new();
	for _ in 0..count {
		let name_size = be32(unpacked, &mut offset).ok_or("bad file name")? as usize;
		if name_size == 0 || name_size % 2 != 0 {
			return Err("bad file name");
		}
		let raw = offset
			.checked_add(name_size)
			.and_then(|end| unpacked.get(offset..end))
			.ok_or("bad file name")?;
		offset += name_size;
		let units: Vec<u16> =
			raw.chunks_exact(2).map(|pair| u16::from_be_bytes([pair[0], pair[1]])).collect();
		let name = String::from_utf16(&units).map_err(|_| "bad file name")?;
		let file_size = be32(unpacked, &mut offset).ok_or("bad file size")?;
		let mut data_size = be32(unpacked, &mut offset).ok_or("bad file size")?;
		if data_size == u32::MAX {
			data_size = 0;
		}
		let length = data_size as usize;
		if file_size != data_size || length > unpacked.len() - offset {
			return Err("bad file size");
		}
		// A file may not repeat, nor sit under a path that is itself a file.
		let key = name.to_lowercase();
		let parent_is_file = key.match_indices('/').any(|(slash, _)| seen.contains(&key[..slash]));
		if !safe_name(&name) || parent_is_file || !seen.insert(key) {
			return Err("unsafe or conflicting file name");
		}
		files.push(File { name, start: offset, length });
		offset += length;
	}
	if offset != unpacked.len() {
		return Err("trailing data after the file list");
	}
	let directories: HashSet<&str> = files
		.iter()
		.flat_map(|file| file.name.match_indices('/').map(|(slash, _)| &file.name[..slash]))
		.collect();
	if files.iter().any(|file| directories.iter().any(|dir| dir.eq_ignore_ascii_case(&file.name))) {
		return Err("unsafe or conflicting file name");
	}
	Ok(files)
}

#[cfg(test)]
mod tests {
	use super::*;
	use ed25519_dalek::{Signer, SigningKey};

	const NOW: i64 = 1_800_000_000;

	fn b64url(bytes: &[u8]) -> String {
		const ALPHABET: &[u8] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
		let mut out = String::new();
		for chunk in bytes.chunks(3) {
			let n = chunk.iter().fold(0u32, |acc, &b| (acc << 8) | b as u32) << (8 * (3 - chunk.len()));
			for i in 0..=chunk.len() {
				out.push(ALPHABET[(n >> (18 - 6 * i)) as usize & 63] as char);
			}
		}
		out
	}

	struct Maker {
		root: SigningKey,
		release: SigningKey,
		channel: u8,
		arch: u8,
		revoked: &'static str,
		expires: &'static str,
		payload: Vec<u8>,
		magic: &'static [u8; 4],
		version: u32,
	}

	impl Maker {
		fn new() -> Self {
			Self {
				root: SigningKey::from_bytes(&[7; 32]),
				release: SigningKey::from_bytes(&[9; 32]),
				channel: 0,
				arch: 1,
				revoked: "",
				expires: "",
				payload: b"payload bytes".to_vec(),
				magic: CLIENT,
				version: 7030713,
			}
		}

		fn root(&self) -> [u8; 32] {
			self.root.verifying_key().to_bytes()
		}

		fn manifest(&self, version: u32) -> (Vec<u8>, Vec<u8>) {
			let json = format!(
				r#"{{"format":1,"manifest_version":{version},"keys":[{{"id":"k1","alg":"Ed25519","x":"{}"{}}}],"channels":{{"stable":[["k1"]],"beta":[["k1"]]}},"revoked":[{}]}}"#,
				b64url(&self.release.verifying_key().to_bytes()),
				self.expires,
				self.revoked,
			)
			.into_bytes();
			let signature = self.root.sign(&json).to_bytes().to_vec();
			(json, signature)
		}

		fn build(&self) -> Vec<u8> {
			let (manifest, manifest_signature) = self.manifest(1);
			let mut out = self.magic.to_vec();
			out.extend(2u32.to_le_bytes());
			out.extend([self.channel, 0, self.arch]);
			out.extend(((self.version as u64) << 32).to_le_bytes());
			out.extend(1u64.to_le_bytes());
			out.extend((manifest.len() as u32).to_le_bytes());
			out.extend(&manifest);
			let mut input = out.clone();
			input.extend_from_slice(&Sha256::digest(&self.payload));
			let signature = self.release.sign(&input).to_bytes();
			out.extend((manifest_signature.len() as u32).to_le_bytes());
			out.extend(&manifest_signature);
			out.extend(1u32.to_le_bytes());
			out.extend(2u32.to_le_bytes());
			out.extend(b"k1");
			out.extend(64u32.to_le_bytes());
			out.extend(signature);
			out.extend((self.payload.len() as u32).to_le_bytes());
			out.extend(&self.payload);
			out
		}
	}

	fn check(maker: &Maker, data: &[u8]) -> Result<u32, Error> {
		verify_with(data, CLIENT, &maker.root(), None, Some(7030713), NOW).map(|envelope| envelope.base())
	}

	#[test]
	fn valid_signature_is_accepted() {
		let maker = Maker::new();
		assert_eq!(check(&maker, &maker.build()), Ok(7030713));
	}

	#[test]
	fn every_corrupted_byte_is_rejected() {
		let maker = Maker::new();
		let good = maker.build();
		for index in 0..good.len() {
			let mut bad = good.clone();
			bad[index] ^= 0x01;
			assert!(check(&maker, &bad).is_err(), "flipped byte {index} was accepted");
		}
	}

	#[test]
	fn truncated_and_extended_packages_are_rejected() {
		let maker = Maker::new();
		let good = maker.build();
		assert!(check(&maker, &good[..good.len() - 1]).is_err());
		let mut longer = good.clone();
		longer.push(0);
		assert!(check(&maker, &longer).is_err());
	}

	#[test]
	fn wrong_root_key_is_rejected() {
		let maker = Maker::new();
		let other = SigningKey::from_bytes(&[8; 32]).verifying_key().to_bytes();
		assert!(verify_with(&maker.build(), CLIENT, &other, None, None, NOW).is_err());
	}

	#[test]
	fn policy_is_enforced() {
		let mut beta = Maker::new();
		beta.channel = 1;
		assert_eq!(check(&beta, &beta.build()), Err("package is not from the stable channel"));

		let mut arm = Maker::new();
		arm.arch = 2;
		assert_eq!(check(&arm, &arm.build()), Err("package is not for 64-bit Windows"));

		let mut revoked = Maker::new();
		revoked.revoked = r#""k1""#;
		assert_eq!(check(&revoked, &revoked.build()), Err("no valid signature"));

		let mut expired = Maker::new();
		expired.expires = r#","expires":1700000000"#;
		assert_eq!(check(&expired, &expired.build()), Err("no valid signature"));

		let maker = Maker::new();
		let data = maker.build();
		let other = verify_with(&data, CLIENT, &maker.root(), None, Some(7030714), NOW);
		assert_eq!(other.err(), Some("package version differs from the feed"));
	}

	#[test]
	fn newer_held_manifest_overrides_the_carried_one() {
		let maker = Maker::new();
		let mut newer = Maker::new();
		newer.revoked = r#""k1""#;
		let (json, signature) = newer.manifest(2);
		let data = maker.build();
		let result = verify_with(&data, CLIENT, &maker.root(), Some((&json, &signature)), None, NOW);
		assert_eq!(result.err(), Some("no valid signature"));
	}

	fn setup(version: u32) -> Maker {
		Maker { magic: SETUP, version, payload: b"MZ new installer".to_vec(), ..Maker::new() }
	}

	fn check_setup(maker: &Maker, data: &[u8], own: u32, expected: u32) -> Result<u32, Error> {
		verify_setup_with(data, &maker.root(), None, own, expected, NOW).map(|envelope| envelope.base())
	}

	#[test]
	fn newer_installer_is_accepted() {
		let maker = setup(10200);
		let data = maker.build();
		assert_eq!(check_setup(&maker, &data, 10100, 10200), Ok(10200));
		assert_eq!(verify_setup_with(&data, &maker.root(), None, 10100, 10200, NOW).unwrap().payload, b"MZ new installer");
	}

	#[test]
	fn every_corrupted_byte_of_an_installer_is_rejected() {
		let maker = setup(10200);
		let good = maker.build();
		for index in 0..good.len() {
			let mut bad = good.clone();
			bad[index] ^= 0x01;
			assert!(check_setup(&maker, &bad, 10100, 10200).is_err(), "flipped byte {index} was accepted");
		}
	}

	#[test]
	fn client_package_is_not_an_installer() {
		// The same key, the same version number, the other kind of envelope.
		let client = Maker { version: 10200, ..Maker::new() };
		assert_eq!(check_setup(&client, &client.build(), 10100, 10200), Err("bad envelope magic"));
		// A client signature moved under the installer magic does not verify.
		let mut forged = client.build();
		forged[..4].copy_from_slice(SETUP);
		assert_eq!(check_setup(&client, &forged, 10100, 10200), Err("no valid signature"));
		// And the other way round.
		let maker = setup(7030713);
		assert_eq!(check(&maker, &maker.build()), Err("bad envelope magic"));
	}

	#[test]
	fn old_installer_is_rejected() {
		let maker = setup(10200);
		let data = maker.build();
		assert_eq!(check_setup(&maker, &data, 10200, 10200), Err("installer is not newer than this one"));
		assert_eq!(check_setup(&maker, &data, 10300, 10200), Err("installer is not newer than this one"));
		assert_eq!(check_setup(&maker, &data, 10100, 10300), Err("package version differs from the feed"));
	}

	#[test]
	fn installer_signed_by_a_revoked_or_expired_key_is_rejected() {
		let revoked = Maker { revoked: r#""k1""#, ..setup(10200) };
		assert_eq!(check_setup(&revoked, &revoked.build(), 10100, 10200), Err("no valid signature"));
		let expired = Maker { expires: r#","expires":1700000000"#, ..setup(10200) };
		assert_eq!(check_setup(&expired, &expired.build(), 10100, 10200), Err("no valid signature"));
		// Revoked after this build: the newer manifest held by the installer wins.
		let maker = setup(10200);
		let (json, signature) = Maker { revoked: r#""k1""#, ..Maker::new() }.manifest(2);
		let data = maker.build();
		let result = verify_setup_with(&data, &maker.root(), Some((&json, &signature)), 10100, 10200, NOW);
		assert_eq!(result.err(), Some("no valid signature"));
	}

	#[test]
	fn embedded_key_material_is_valid() {
		let root = root_key().unwrap();
		assert!(verified_manifest(HELD_MANIFEST, HELD_SIGNATURE, &root).is_ok());
	}

	fn entry(out: &mut Vec<u8>, name: &str, body: &[u8]) {
		let units: Vec<u8> = name.encode_utf16().flat_map(u16::to_be_bytes).collect();
		out.extend((units.len() as u32).to_be_bytes());
		out.extend(units);
		out.extend((body.len() as u32).to_be_bytes());
		out.extend((body.len() as u32).to_be_bytes());
		out.extend(body);
	}

	fn listing(names: &[&str]) -> Vec<u8> {
		let mut out = 7030713u32.to_be_bytes().to_vec();
		out.extend((names.len() as u32).to_be_bytes());
		for name in names {
			entry(&mut out, name, b"body");
		}
		out
	}

	#[test]
	fn file_list_is_parsed() {
		let data = listing(&["Whitegram.exe", "modules/x64/d3d/d3dcompiler_47.dll"]);
		let files = list_files(&data, 7030713).unwrap();
		assert_eq!(files.len(), 2);
		assert_eq!(files[1].name, "modules/x64/d3d/d3dcompiler_47.dll");
		assert_eq!(&data[files[1].start..files[1].start + files[1].length], b"body");
		assert!(list_files(&data, 7030712).is_err());
	}

	#[test]
	fn unsafe_file_names_are_rejected() {
		for names in [
			&["../evil.exe"][..],
			&["a/../../evil.exe"],
			&["C:/evil.exe"],
			&["a\\evil.exe"],
			&["/evil.exe"],
			&["NUL.txt"],
			&["com1"],
			&["a.exe", "A.EXE"],
			&["a", "a/b"],
			&["a/b", "A"],
			&["trailing. "],
		] {
			assert!(list_files(&listing(names), 7030713).is_err(), "{names:?}");
		}
	}

	/// The real package next to the Release build (or WG_TEST_PACKAGE).
	fn real_package() -> Option<Vec<u8>> {
		if let Ok(path) = std::env::var("WG_TEST_PACKAGE") {
			return std::fs::read(path).ok();
		}
		let mut packs: Vec<_> = std::fs::read_dir("../out/Release")
			.ok()?
			.flatten()
			.filter(|entry| entry.file_name().to_string_lossy().starts_with("td-update-win-x64-"))
			.map(|entry| entry.path())
			.collect();
		packs.sort();
		std::fs::read(packs.pop()?).ok()
	}

	#[test]
	fn real_package_verifies_and_unpacks() {
		let Some(data) = real_package() else {
			eprintln!("no real package found, skipped");
			return;
		};
		let now = std::time::SystemTime::now()
			.duration_since(std::time::UNIX_EPOCH)
			.unwrap()
			.as_secs() as i64;
		let envelope = verify(&data, None, now).expect("real package must verify");
		let base = envelope.base();
		let unpacked = decompress(envelope.payload).unwrap();
		let files = list_files(&unpacked, base).unwrap();
		assert!(files.iter().any(|file| file.name == "Whitegram.exe"));
		assert!(files.iter().any(|file| file.name == "Updater.exe"));

		for index in [10, data.len() / 2, data.len() - 1] {
			let mut bad = data.clone();
			bad[index] ^= 0x01;
			assert!(verify(&bad, None, now).is_err(), "flipped byte {index} was accepted");
		}
	}
}
