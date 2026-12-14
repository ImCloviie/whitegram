//! HTTPS GET from the Whitegram server over WinHTTP. The server has a
//! self-signed certificate, so the chain check is replaced by an exact
//! match against the certificate the client pins (ApplyTlsPinning in
//! whitegram_backend.cpp). The package signature is still checked after.

use std::ffi::c_void;
use std::ptr::{null, null_mut};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::OnceLock;

use windows_sys::Win32::Foundation::GetLastError;
use windows_sys::Win32::Networking::WinHttp::*;
use windows_sys::Win32::Security::Cryptography::{CertFreeCertificateContext, CERT_CONTEXT};

use crate::util::{b64, pem_body, wide};

const HOST: &str = "31.76.111.19";
const PORT: u16 = 8788;
// A copy of kBackendCertificatePem from whitegram_backend_cert.h (public).
const CERTIFICATE_PEM: &str = include_str!("../res/backend-cert.pem");
const RETRIES: u32 = 5;

// The codes are shown to the user through Debug.
#[allow(dead_code)]
#[derive(Debug)]
pub enum Error {
	/// A Win32 error code from WinHTTP.
	Connect(u32),
	Status(u32),
	/// The server certificate is not the pinned one.
	Pin,
	TooLarge,
	Truncated,
	Cancelled,
}

#[derive(Default)]
pub struct Progress {
	pub received: AtomicU64,
	pub total: AtomicU64,
	pub cancel: AtomicBool,
}

struct Handle(*mut c_void);

impl Drop for Handle {
	fn drop(&mut self) {
		if !self.0.is_null() {
			unsafe { WinHttpCloseHandle(self.0) };
		}
	}
}

fn last_error() -> Error {
	Error::Connect(unsafe { GetLastError() })
}

/// One session and connection for the whole process: WinHTTP keeps the TLS
/// connection alive between the feed, the news and the package requests.
fn connection() -> Result<*mut c_void, Error> {
	static CONNECTION: OnceLock<usize> = OnceLock::new();
	if let Some(&connect) = CONNECTION.get() {
		return Ok(connect as *mut c_void);
	}
	let agent = wide("WhitegramSetup");
	let host = wide(HOST);
	unsafe {
		let mut session =
			WinHttpOpen(agent.as_ptr(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, null(), null(), 0);
		if session.is_null() {
			// Windows before 8.1 does not know the automatic proxy mode.
			session = WinHttpOpen(agent.as_ptr(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, null(), null(), 0);
		}
		if session.is_null() {
			return Err(last_error());
		}
		WinHttpSetTimeouts(session, 10_000, 15_000, 20_000, 30_000);
		let connect = WinHttpConnect(session, host.as_ptr(), PORT, 0);
		if connect.is_null() {
			let error = last_error();
			WinHttpCloseHandle(session);
			return Err(error);
		}
		// Both handles live until the process exits.
		Ok(*CONNECTION.get_or_init(|| connect as usize) as *mut c_void)
	}
}

pub fn get(path: &str, limit: usize, progress: Option<&Progress>) -> Result<Vec<u8>, Error> {
	// Test builds only: the "server" is a folder.
	#[cfg(feature = "selftest")]
	if let Some(dir) = std::env::var_os("WG_FEED_DIR") {
		let file = std::path::Path::new(&dir).join(path.trim_start_matches('/'));
		return std::fs::read(file).map_err(|_| Error::Status(404));
	}
	let pinned = b64(&pem_body(CERTIFICATE_PEM)).ok_or(Error::Pin)?;
	let connect = connection()?;
	let mut out = Vec::new();
	let mut tries = 0;
	loop {
		// A broken download resumes from the received bytes; a request
		// that never started gets one more attempt.
		let allowed = if out.is_empty() { 1 } else { RETRIES };
		match unsafe { fetch(connect, path, limit, &pinned, &mut out, progress) } {
			Ok(()) => return Ok(out),
			Err(Error::Connect(_) | Error::Truncated) if tries < allowed => {
				tries += 1;
				std::thread::sleep(std::time::Duration::from_secs(1));
			}
			Err(error) => return Err(error),
		}
	}
}

unsafe fn query_number(request: *mut c_void, what: u32) -> Option<u32> {
	let mut value = 0u32;
	let mut size = 4u32;
	let ok = WinHttpQueryHeaders(
		request,
		what | WINHTTP_QUERY_FLAG_NUMBER,
		null(),
		&mut value as *mut u32 as *mut c_void,
		&mut size,
		null_mut(),
	);
	(ok != 0).then_some(value)
}

unsafe fn certificate_matches(request: *mut c_void, pinned: &[u8]) -> bool {
	let mut context: *const CERT_CONTEXT = null();
	let mut size = size_of::<*const CERT_CONTEXT>() as u32;
	let ok = WinHttpQueryOption(
		request,
		WINHTTP_OPTION_SERVER_CERT_CONTEXT,
		&mut context as *mut _ as *mut c_void,
		&mut size,
	);
	if ok == 0 || context.is_null() {
		return false;
	}
	let der =
		std::slice::from_raw_parts((*context).pbCertEncoded, (*context).cbCertEncoded as usize);
	let matches = der == pinned;
	CertFreeCertificateContext(context);
	matches
}

unsafe fn fetch(
	connect: *mut c_void,
	path: &str,
	limit: usize,
	pinned: &[u8],
	out: &mut Vec<u8>,
	progress: Option<&Progress>,
) -> Result<(), Error> {
	let verb = wide("GET");
	let object = wide(path);
	let request = Handle(WinHttpOpenRequest(
		connect,
		verb.as_ptr(),
		object.as_ptr(),
		null(),
		null(),
		null(),
		WINHTTP_FLAG_SECURE,
	));
	if request.0.is_null() {
		return Err(last_error());
	}
	// The chain cannot validate (self-signed, bare IP); the exact
	// certificate is compared below instead, before any byte is read.
	let flags: u32 = SECURITY_FLAG_IGNORE_UNKNOWN_CA
		| SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE
		| SECURITY_FLAG_IGNORE_CERT_CN_INVALID
		| SECURITY_FLAG_IGNORE_CERT_DATE_INVALID;
	if WinHttpSetOption(request.0, WINHTTP_OPTION_SECURITY_FLAGS, &flags as *const u32 as *const c_void, 4)
		== 0
	{
		return Err(last_error());
	}
	if !out.is_empty() {
		let range = wide(&format!("Range: bytes={}-", out.len()));
		WinHttpAddRequestHeaders(
			request.0,
			range.as_ptr(),
			(range.len() - 1) as u32,
			WINHTTP_ADDREQ_FLAG_ADD,
		);
	}
	if WinHttpSendRequest(request.0, null(), 0, null(), 0, 0, 0) == 0
		|| WinHttpReceiveResponse(request.0, null_mut()) == 0
	{
		return Err(last_error());
	}
	if !certificate_matches(request.0, pinned) {
		return Err(Error::Pin);
	}
	let status = query_number(request.0, WINHTTP_QUERY_STATUS_CODE).unwrap_or(0);
	match status {
		206 if !out.is_empty() => {}
		// The server ignored the range: start over.
		200 => out.clear(),
		_ => return Err(Error::Status(status)),
	}
	let length = query_number(request.0, WINHTTP_QUERY_CONTENT_LENGTH).map(|n| n as usize);
	let total = length.map(|length| out.len() + length);
	if total.is_some_and(|total| total > limit) {
		return Err(Error::TooLarge);
	}
	if let Some(progress) = progress {
		progress.total.store(total.unwrap_or(0) as u64, Ordering::Relaxed);
	}
	out.reserve(total.unwrap_or(0).saturating_sub(out.len()));
	let mut chunk = vec![0u8; 256 * 1024];
	loop {
		if progress.is_some_and(|progress| progress.cancel.load(Ordering::Relaxed)) {
			return Err(Error::Cancelled);
		}
		let mut read = 0u32;
		if WinHttpReadData(request.0, chunk.as_mut_ptr() as *mut c_void, chunk.len() as u32, &mut read)
			== 0
		{
			return Err(last_error());
		}
		if read == 0 {
			break;
		}
		if out.len() + read as usize > limit {
			return Err(Error::TooLarge);
		}
		out.extend_from_slice(&chunk[..read as usize]);
		if let Some(progress) = progress {
			progress.received.store(out.len() as u64, Ordering::Relaxed);
		}
	}
	if total.is_some_and(|total| out.len() != total) {
		return Err(Error::Truncated);
	}
	Ok(())
}
