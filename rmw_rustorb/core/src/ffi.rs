//! The functions the C++ side calls (`rrmw_*`, declared in `../src/core.h`).
//!
//! A function that fails returns false or null, and the reason is kept
//! for the thread: [`rrmw_last_error`] gives it.

use std::cell::RefCell;
use std::ffi::{CString, c_char, c_void};
use std::sync::Arc;

use crate::types::{MessageType, TypeDesc};

thread_local! {
    static LAST_ERROR: RefCell<CString> = RefCell::new(CString::default());
}

/// Keeps `what` as the reason of the failure on this thread.
pub(crate) fn set_error(what: impl std::fmt::Display) {
    let text = what.to_string().replace('\0', " ");
    LAST_ERROR.with(|e| *e.borrow_mut() = CString::new(text).unwrap_or_default());
}

/// Why the last `rrmw_*` function that failed on this thread failed. The
/// string is valid until the next failure on the thread.
#[unsafe(no_mangle)]
pub extern "C" fn rrmw_last_error() -> *const c_char {
    LAST_ERROR.with(|e| e.borrow().as_ptr())
}

/// A message type, from its description. Null when the description
/// cannot be used. Freed with [`rrmw_type_free`].
///
/// # Safety
///
/// As [`MessageType::from_desc`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_type_new(desc: *const TypeDesc) -> *const MessageType {
    match unsafe { MessageType::from_desc(desc) } {
        Ok(t) => Arc::into_raw(t),
        Err(e) => {
            set_error(e);
            std::ptr::null()
        }
    }
}

/// Frees a type of [`rrmw_type_new`]. Null is ignored.
///
/// # Safety
///
/// `ty` must come from [`rrmw_type_new`] and not be used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_type_free(ty: *const MessageType) {
    if !ty.is_null() {
        drop(unsafe { Arc::from_raw(ty) });
    }
}

/// Serializes the message at `message`. `reserve` is called once, with
/// `context` and the length of the payload, and gives where to write it
/// (null: no memory).
///
/// # Safety
///
/// `ty` must be a type of [`rrmw_type_new`], `message` a valid message of
/// it, and `reserve` must give `len` writable octets or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_serialize(
    ty: *const MessageType,
    message: *const c_void,
    context: *mut c_void,
    reserve: unsafe extern "C" fn(context: *mut c_void, len: usize) -> *mut u8,
) -> bool {
    let ty = unsafe { &*ty };
    let bytes = match unsafe { ty.serialize(message) } {
        Ok(b) => b,
        Err(e) => {
            set_error(e);
            return false;
        }
    };
    let to = unsafe { reserve(context, bytes.len()) };
    if to.is_null() {
        set_error(format_args!("no memory for {} octets", bytes.len()));
        return false;
    }
    unsafe { std::ptr::copy_nonoverlapping(bytes.as_ptr(), to, bytes.len()) };
    true
}

/// Reads the payload of `len` octets at `data` into the message at
/// `message`.
///
/// # Safety
///
/// `ty` must be a type of [`rrmw_type_new`], `message` a valid,
/// initialized message of it, and `data` must point to `len` octets.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_deserialize(
    ty: *const MessageType,
    data: *const u8,
    len: usize,
    message: *mut c_void,
) -> bool {
    let ty = unsafe { &*ty };
    let payload = if len == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(data, len) }
    };
    match unsafe { ty.deserialize(payload, message) } {
        Ok(()) => true,
        Err(e) => {
            set_error(e);
            false
        }
    }
}
