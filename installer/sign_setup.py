#!/usr/bin/env python3
"""Signs WhitegramSetup.exe as an update of the installer itself.

The result is a "WGSU" envelope: the layout of the client update package
(TDUP v2) under another magic. The magic is the first signed byte, so the
signature of a client package never verifies as an installer and back.

    magic "WGSU" | u32 format=2 | u8 channel=0 | u8 os=0 | u8 arch=1
    u64 version<<32 | u64 created | u32 n, key manifest        <- signed region ends
    u32 n, root signature of the manifest
    u32 count=1 | u32 n, key id | u32 n, signature
    u32 n, the exe

    signature = Ed25519(release key, signed region || SHA-256(exe))

Usage (the release key never leaves the machine):

    python installer/sign_setup.py installer/target/release/WhitegramSetup.exe ^
        --key backend/deploy/keys/v2/release-local-private.pem --key-id wg-rl-2026a

Writes WhitegramSetup-<version> next to the exe and prints the `setup`
section for current.json. The version comes from installer/Cargo.toml.
"""
import argparse
import hashlib
import json
import re
import struct
import sys
import time
from base64 import urlsafe_b64decode
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey

HERE = Path(__file__).resolve().parent
KEYS_LOC = HERE.parent / "Telegram" / "Resources" / "update_whitegram"


def cargo_version() -> int:
	text = (HERE / "Cargo.toml").read_text(encoding="utf-8")
	major, minor, patch = map(int, re.search(r'^version = "(\d+)\.(\d+)\.(\d+)"', text, re.M).groups())
	return major * 10000 + minor * 100 + patch


def block(data: bytes) -> bytes:
	return struct.pack("<I", len(data)) + data


def main() -> int:
	parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
	parser.add_argument("exe", type=Path)
	parser.add_argument("--key", type=Path, required=True, help="release private key, PEM")
	parser.add_argument("--key-id", required=True, help="its id in the key manifest")
	parser.add_argument("--keys-loc", type=Path, default=KEYS_LOC, help="folder with manifest.min.json and manifest.sig")
	parser.add_argument("--version", type=int, default=None, help="default: from Cargo.toml")
	parser.add_argument("--out", type=Path, default=None)
	args = parser.parse_args()

	version = args.version or cargo_version()
	exe = args.exe.read_bytes()
	if exe[:2] != b"MZ":
		sys.exit(f"{args.exe} is not an exe")
	manifest = (args.keys_loc / "manifest.min.json").read_bytes()
	manifest_signature = (args.keys_loc / "manifest.sig").read_bytes()
	key = serialization.load_pem_private_key(args.key.read_bytes(), password=None)
	if not isinstance(key, Ed25519PrivateKey):
		sys.exit("the key is not Ed25519")

	# The installer accepts the key only if the manifest lists it for stable.
	parsed = json.loads(manifest)
	listed = {entry["id"]: entry for entry in parsed["keys"]}
	public = key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
	if args.key_id not in listed or urlsafe_b64decode(listed[args.key_id]["x"] + "==") != public:
		sys.exit(f"key {args.key_id} is not this key in the manifest")
	if [args.key_id] not in parsed["channels"]["stable"] or args.key_id in parsed.get("revoked", []):
		sys.exit(f"key {args.key_id} may not sign the stable channel alone")

	signed = b"WGSU" + struct.pack("<IBBBQQ", 2, 0, 0, 1, version << 32, int(time.time())) + block(manifest)
	signature = key.sign(signed + hashlib.sha256(exe).digest())
	try:
		Ed25519PublicKey.from_public_bytes(public).verify(signature, signed + hashlib.sha256(exe).digest())
	except InvalidSignature:
		sys.exit("the signature does not verify")
	envelope = (
		signed
		+ block(manifest_signature)
		+ struct.pack("<I", 1)
		+ block(args.key_id.encode())
		+ block(signature)
		+ block(exe)
	)

	out = args.out or args.exe.with_name(f"WhitegramSetup-{version}")
	out.write_bytes(envelope)
	print(f"wrote {out} ({len(envelope)} bytes), installer version {version}")
	print('add to current.json:  "setup": ' + json.dumps({"released": version, "link": f"/updates/{out.name}"}))
	return 0


if __name__ == "__main__":
	sys.exit(main())
