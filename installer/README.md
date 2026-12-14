# Whitegram Setup

Online installer for Windows x64. One small exe, no client inside: it asks the
server for the current version, downloads the update package, checks its
signature and unpacks it. The same exe is the uninstaller.

## Build

```
build.bat
```

Runs the tests, then `cargo build --release`. Result:
`target\release\WhitegramSetup.exe`.

Signing is a separate step in `build.bat` and is off. Turn it on from the
environment, nothing goes into the repo:

```
set WG_SIGN=1
set WG_SIGN_THUMBPRINT=<thumbprint of the cert in the user store>
build.bat
```

## What it trusts

- TLS: the server certificate must equal `res/backend-cert.pem` byte for byte.
  This is a copy of the certificate pinned in the client
  (`whitegram_backend_cert.h`). **Replace both when the server certificate
  changes.**
- Package: the v2 "TDUP" envelope the client updater accepts. Root key and the
  held manifest are compiled in straight from
  `Telegram/Resources/update_whitegram/`, so they cannot drift from the client.
  Only Ed25519 release keys are accepted; an ES256 key in the manifest is
  ignored.

The package is verified before anything is unpacked. The version in the
envelope must match the version from `/current`.

## What's new list

Optional. The left panel shows it when the server has

```
/updates/whatsnew-<version>-ru.txt
/updates/whatsnew-<version>-en.txt
```

`<version>` is the number from `/current` (for example `7030713`). Plain UTF-8,
one item per line, up to 8 lines, up to 120 characters each. No file, no list.

## Command line

| Flag | Meaning |
|------|---------|
| `--silent` | no window |
| `--dir <path>` | install folder |
| `--no-desktop`, `--no-startmenu`, `--no-tg`, `--no-run` | turn an option off |
| `--lang ru\|en` | interface language |
| `--package <file>` | take the package from a file; it is still verified |
| `--log <file>` | write the result there |
| `--import-tdata <folder>` | bring accounts and settings from the client in that folder (the one that holds its `tdata`); a new install only |
| `--list-clients` | write the other clients found on this computer to `--log` and exit |
| `--uninstall` | remove; `tdata` stays |
| `--remove-data` | with `--uninstall`: remove `tdata` too |

Exit codes: 0 done, 1 failed, 2 Whitegram is running in the target folder.

A silent uninstall started from the install folder returns at once: the exe
cannot delete itself, so a copy in `%TEMP%` does the work. The result is in
`--log`.

`--screenshot`, `--auto-start` and `--measure-start` are for testing.
`--updated-from`, `--origin` and `--wait-pid` are passed by the installer to
its own newer copy (see Self-update).

## Animations

`Track` and `anim_tick` in `ui.rs`. While something moves, the message loop
makes one frame per screen refresh and waits for the compositor (`DwmFlush`),
so the pace is the monitor's, 60 or 144 Hz alike. When nothing moves the
thread sleeps in `GetMessage`: no CPU at rest. A 15 ms timer covers the time
Windows runs its own loop (dragging the window, the folder dialog). With
"Show animations in Windows" turned off everything switches at once.

One set of durations for the whole window (`FAST` 120, `NORMAL` 160, `SLOW`
220 ms) and one curve, ease-out. A track that is aimed elsewhere mid-way
continues from where it is. A frame repaints only what moved: the bar frame
is the bar's rectangle, a checkbox frame is that checkbox.

`--poke stress --frame-log <file>` animates the window by itself for six
seconds, on screen, and writes the frame intervals and the time spent per frame.

The buttons are painted by the installer in `WM_PAINT` (`button_proc`), not by
the system button: the system fades between two custom draws on its own and
would fight these animations.

To look at one frame, off-screen: `--screenshot out.png --freeze <ms>` holds
every animation at that many milliseconds, and `--poke check|hot|down|lang|tab|news`
makes one change before the shot. `--poke idle` leaves the window open and
still, `--no-motion` acts as if Windows animations were off.

## Self-update

Before anything is offered to the user, the installer checks whether a newer
installer exists and, if so, hands over to it. The user sees one window.

- The feed (`/current`) may have a `setup` section next to `win64`:
  `"setup": {"released": 10100, "link": "/updates/WhitegramSetup-10100"}`.
  `released` is the installer's own version from `Cargo.toml` as
  major*10000 + minor*100 + patch. It is read from the same answer as the
  client version: no extra request, no extra connection.
- Only a strictly greater version is taken. The file is downloaded to memory
  and verified before it touches the disk (`package::verify_setup`): Ed25519,
  the root key and key manifest of the client updates, revoked and expired
  keys refused, stable channel policy.
- The file is a "WGSU" envelope: the layout of the client package (TDUP v2)
  with another magic and the exe as payload. The magic, the version and the
  platform are inside the signed bytes, so neither a signed client package
  nor an older signed installer passes as a new installer. See
  `sign_setup.py` for the exact layout.
- The verified exe goes to `%TEMP%\WhitegramSetup-<version>.exe` (written as
  `.part`, then renamed) and is started by its full path with the same
  command line plus `--updated-from <own version>`, `--origin <own path>`,
  `--wait-pid <own pid>` and the language chosen in the window. The old
  window closes when the new one is on screen.
- A copy started with `--updated-from` never updates again (no loop). When
  the old process is gone it copies itself over the file the user started,
  and it deletes itself from `%TEMP%` after it exits. Older copies in
  `%TEMP%` are removed before a new one is written.
- No network, 404, bad signature, no room on disk, the new exe does not
  start: this installer carries on as if there were no update. The reason
  goes to `--log` (`self-update skipped: ...`).
- Not done in uninstall mode, with `--package`, and in a silent run the
  original file is not replaced (the old process waits for the new one to
  return its exit code).

### Publishing a new installer

1. Raise `version` in `Cargo.toml` (and the numbers in `res/setup.rc`), run `build.bat`.
2. Sign (the release key is the one that signs client packages; no new key):

       python installer/sign_setup.py installer/target/release/WhitegramSetup.exe --key backend/deploy/keys/v2/release-local-private.pem --key-id wg-rl-2026a --out backend/data/updates/WhitegramSetup-<n>

3. Put the printed `"setup": {...}` section into `backend/data/updates/current.json`.
4. Upload `WhitegramSetup-<n>` and `current.json` to `/updates/` on the server.
   Also publish the plain `WhitegramSetup.exe` wherever users download it.

### Testing it

`cargo build --release --features selftest --target-dir target/selftest`
makes a build where the environment variable `WG_FEED_DIR` turns a folder
into the server (`current`, `updates/...`) and its `root.pub` into the root
key. The feature is never on in the build given to users: that build has no
way to replace the root key.

## Accounts from another client

A new install, also one beside a found Whitegram, can start with the accounts and settings of another client
built on Telegram Desktop (`migrate.rs`). The box is off by default: `tdata`
is full access to the accounts, so it is copied only when asked.

- Looked for: `%APPDATA%\Telegram Desktop` and `%APPDATA%\AyuGram Desktop`,
  install folders from the uninstall entries (HKCU and HKLM), running clients,
  shortcuts on the desktop, in the Start menu and on the taskbar,
  and the program that opens tg:// links. A folder counts if its `tdata` has
  a key file with the `TDF$` header.
- It is a copy. The source is opened for reading only. Nothing is decrypted:
  a local passcode travels with the files.
- Copied: `key_*`, `settings*`, the 16-hex files and folders (accounts, their
  authorization keys, themes, language pack), `shortcuts-custom.json`,
  `experimental_options.json`, and AyuGram's `ayu_settings.json` and
  `ayudata.db*`. Not copied: `user_data*` (media cache), `emoji`, `dumps`,
  `temp*`, `webview*`, `dictionaries` and everything unknown. Links and
  junctions are not followed.
- Every file the client writes starts with its version. The client ignores
  files newer than itself and would start empty, so such data is refused
  before anything is copied. Data newer than the Telegram Desktop base of
  Whitegram (`migrate::BASE`) is copied with a warning.
- The client that owns the data must be closed: the installer asks, it does
  not stop it.
- The files go to `tdata.import-<pid>` in the install folder and get the
  name `tdata` at the end: the copy is whole or absent. A `tdata` with
  anything in it is never touched, and the block is not shown when an
  existing Whitegram is updated.
- The copy has the same session keys as the source. The window says not to
  run both clients at once.

## The eye

The eye of the brand panel is alive (`eye.rs` draws it for a `Look`, `ui.rs`
moves it): it blinks every 3-7 seconds, follows the mouse inside the window,
shimmers a little, narrows its pupil on the progress bar while working,
squints when the work is done and starts when it fails.

One timer waits for the next thing to do; frames run only while something
moves, and only the eye's bitmap is redrawn. It rests while the window is not
the active one, and it is a still picture when Windows animations are off.

`--poke look:100,0,0,20,0,0` (lid, x, y, pupil, smile, glow in hundredths)
fixes a look for a screenshot; `--poke eye` and `--poke gaze` keep it alive in
a screenshot run, to measure the CPU.
