//! The core of rmw_rustorb: what the rmw functions (C++, `../src`) call,
//! as `extern "C"` functions named `rrmw_*` (declared in `../src/core.h`).
//!
//! Written from the public rmw headers, the ROS 2 documents and what
//! ROS 2 puts on DDS; no code of another rmw implementation is used.

use std::ffi::{CStr, c_char};

pub mod ffi;
pub mod types;

// The DDS under the rmw functions. Nothing of them is used yet.
use rustorb_dds as _;
use rustorb_dds_ros2 as _;

/// The identifier of this rmw implementation.
pub const IDENTIFIER: &CStr = c"rmw_rustorb";

/// The serialization format of the messages.
pub const SERIALIZATION_FORMAT: &CStr = c"cdr";

/// The identifier of this rmw implementation, the same pointer each time.
#[unsafe(no_mangle)]
pub extern "C" fn rrmw_identifier() -> *const c_char {
    IDENTIFIER.as_ptr()
}

/// The serialization format of the messages.
#[unsafe(no_mangle)]
pub extern "C" fn rrmw_serialization_format() -> *const c_char {
    SERIALIZATION_FORMAT.as_ptr()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn identifier() {
        let id = unsafe { CStr::from_ptr(rrmw_identifier()) };
        assert_eq!(id.to_str().unwrap(), "rmw_rustorb");
        assert_eq!(rrmw_identifier(), rrmw_identifier());
    }
}
