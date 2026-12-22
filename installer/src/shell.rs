//! The few COM calls the installer needs (shortcuts, the folder picker),
//! made through raw vtables: windows-sys has no COM wrappers and the full
//! `windows` crate would be most of the build for three interfaces.

use std::ffi::c_void;
use std::path::{Path, PathBuf};
use std::ptr::{null, null_mut};

use windows_sys::core::GUID;
use windows_sys::Win32::Foundation::HWND;
use windows_sys::Win32::System::Com::{
	CoCreateInstance, CoInitializeEx, CoTaskMemFree, CoUninitialize, CLSCTX_INPROC_SERVER,
	COINIT_APARTMENTTHREADED,
};
use windows_sys::Win32::UI::Shell::SHGetKnownFolderPath;

use crate::util::{path_from_ptr, path_from_wide, wide_path};

const fn guid(d1: u32, d2: u16, d3: u16, d4: [u8; 8]) -> GUID {
	GUID { data1: d1, data2: d2, data3: d3, data4: d4 }
}

const CLSID_SHELL_LINK: GUID = guid(0x00021401, 0, 0, [0xC0, 0, 0, 0, 0, 0, 0, 0x46]);
const IID_SHELL_LINK_W: GUID = guid(0x000214F9, 0, 0, [0xC0, 0, 0, 0, 0, 0, 0, 0x46]);
const IID_PERSIST_FILE: GUID = guid(0x0000010B, 0, 0, [0xC0, 0, 0, 0, 0, 0, 0, 0x46]);
const CLSID_FILE_OPEN_DIALOG: GUID =
	guid(0xDC1C5A9C, 0xE88A, 0x4DDE, [0xA5, 0xA1, 0x60, 0xF8, 0x2A, 0x20, 0xAE, 0xF7]);
const IID_FILE_DIALOG: GUID =
	guid(0x42F85136, 0xDB7E, 0x439C, [0x85, 0xF1, 0xE4, 0x07, 0x5D, 0x13, 0x5F, 0xC8]);

// Vtable slots, counted from IUnknown (0..=2).
const RELEASE: usize = 2;
const LINK_GET_PATH: usize = 3;
const LINK_SET_WORKING_DIRECTORY: usize = 9;
const LINK_SET_ICON_LOCATION: usize = 17;
const LINK_SET_PATH: usize = 20;
const FILE_LOAD: usize = 5;
const FILE_SAVE: usize = 6;
const DIALOG_SHOW: usize = 3;
const DIALOG_SET_OPTIONS: usize = 9;
const DIALOG_GET_OPTIONS: usize = 10;
const DIALOG_GET_RESULT: usize = 20;
const ITEM_GET_DISPLAY_NAME: usize = 5;

const FOS_PICKFOLDERS: u32 = 0x20;
const FOS_FORCEFILESYSTEM: u32 = 0x40;
const SIGDN_FILESYSPATH: u32 = 0x8005_8000;

type This = *mut c_void;

/// # Safety
/// `F` must be the exact `extern "system"` signature of slot `index`.
unsafe fn method<F: Copy>(object: This, index: usize) -> F {
	let vtable = *(object as *const *const *const c_void);
	std::mem::transmute_copy(&*vtable.add(index))
}

struct Com(This);

impl Com {
	unsafe fn create(class: &GUID, interface: &GUID) -> Option<Com> {
		let mut object = null_mut();
		let result = CoCreateInstance(class, null_mut(), CLSCTX_INPROC_SERVER, interface, &mut object);
		(result >= 0 && !object.is_null()).then_some(Com(object))
	}

	unsafe fn query(&self, interface: &GUID) -> Option<Com> {
		type Query = unsafe extern "system" fn(This, *const GUID, *mut This) -> i32;
		let mut object = null_mut();
		let result = method::<Query>(self.0, 0)(self.0, interface, &mut object);
		(result >= 0 && !object.is_null()).then_some(Com(object))
	}

	unsafe fn set_text(&self, slot: usize, text: &Path) -> bool {
		type SetText = unsafe extern "system" fn(This, *const u16) -> i32;
		method::<SetText>(self.0, slot)(self.0, wide_path(text).as_ptr()) >= 0
	}
}

impl Drop for Com {
	fn drop(&mut self) {
		type Release = unsafe extern "system" fn(This) -> u32;
		unsafe { method::<Release>(self.0, RELEASE)(self.0) };
	}
}

/// COM for the current thread, released on drop.
pub struct Apartment(bool);

impl Apartment {
	pub fn enter() -> Self {
		Self(unsafe { CoInitializeEx(null(), COINIT_APARTMENTTHREADED as u32) } >= 0)
	}
}

impl Drop for Apartment {
	fn drop(&mut self) {
		if self.0 {
			unsafe { CoUninitialize() };
		}
	}
}

pub fn known_folder(id: &GUID) -> Option<PathBuf> {
	unsafe {
		let mut pointer = null_mut();
		let result = SHGetKnownFolderPath(id, 0, null_mut(), &mut pointer);
		let path = (result >= 0).then(|| path_from_ptr(pointer));
		CoTaskMemFree(pointer as *const c_void);
		path.filter(|path| !path.as_os_str().is_empty())
	}
}

/// Needs an `Apartment` on the calling thread.
pub fn create_shortcut(link: &Path, exe: &Path, directory: &Path) -> bool {
	type SetIcon = unsafe extern "system" fn(This, *const u16, i32) -> i32;
	type Save = unsafe extern "system" fn(This, *const u16, i32) -> i32;
	unsafe {
		let Some(shell_link) = Com::create(&CLSID_SHELL_LINK, &IID_SHELL_LINK_W) else {
			return false;
		};
		if !shell_link.set_text(LINK_SET_PATH, exe) {
			return false;
		}
		shell_link.set_text(LINK_SET_WORKING_DIRECTORY, directory);
		method::<SetIcon>(shell_link.0, LINK_SET_ICON_LOCATION)(
			shell_link.0,
			wide_path(exe).as_ptr(),
			0,
		);
		let Some(file) = shell_link.query(&IID_PERSIST_FILE) else {
			return false;
		};
		method::<Save>(file.0, FILE_SAVE)(file.0, wide_path(link).as_ptr(), 1) >= 0
	}
}

/// Where an existing shortcut points. Needs an `Apartment`.
pub fn shortcut_target(link: &Path) -> Option<PathBuf> {
	type Load = unsafe extern "system" fn(This, *const u16, u32) -> i32;
	type GetPath = unsafe extern "system" fn(This, *mut u16, i32, *mut c_void, u32) -> i32;
	unsafe {
		let shell_link = Com::create(&CLSID_SHELL_LINK, &IID_SHELL_LINK_W)?;
		let file = shell_link.query(&IID_PERSIST_FILE)?;
		if method::<Load>(file.0, FILE_LOAD)(file.0, wide_path(link).as_ptr(), 0) < 0 {
			return None;
		}
		let mut buffer = [0u16; 1024];
		let result = method::<GetPath>(shell_link.0, LINK_GET_PATH)(
			shell_link.0,
			buffer.as_mut_ptr(),
			buffer.len() as i32,
			null_mut(),
			0,
		);
		(result >= 0).then(|| path_from_wide(&buffer))
	}
}

/// The system folder picker. Needs an `Apartment`.
pub fn pick_folder(owner: HWND) -> Option<PathBuf> {
	type Show = unsafe extern "system" fn(This, HWND) -> i32;
	type SetOptions = unsafe extern "system" fn(This, u32) -> i32;
	type GetOptions = unsafe extern "system" fn(This, *mut u32) -> i32;
	type GetResult = unsafe extern "system" fn(This, *mut This) -> i32;
	type GetDisplayName = unsafe extern "system" fn(This, u32, *mut *mut u16) -> i32;
	unsafe {
		let dialog = Com::create(&CLSID_FILE_OPEN_DIALOG, &IID_FILE_DIALOG)?;
		let mut options = 0;
		method::<GetOptions>(dialog.0, DIALOG_GET_OPTIONS)(dialog.0, &mut options);
		method::<SetOptions>(dialog.0, DIALOG_SET_OPTIONS)(
			dialog.0,
			options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM,
		);
		if method::<Show>(dialog.0, DIALOG_SHOW)(dialog.0, owner) < 0 {
			return None;
		}
		let mut item = null_mut();
		if method::<GetResult>(dialog.0, DIALOG_GET_RESULT)(dialog.0, &mut item) < 0 || item.is_null() {
			return None;
		}
		let item = Com(item);
		let mut pointer = null_mut();
		let result =
			method::<GetDisplayName>(item.0, ITEM_GET_DISPLAY_NAME)(item.0, SIGDN_FILESYSPATH, &mut pointer);
		let path = (result >= 0).then(|| path_from_ptr(pointer));
		CoTaskMemFree(pointer as *const c_void);
		path.filter(|path| !path.as_os_str().is_empty())
	}
}
