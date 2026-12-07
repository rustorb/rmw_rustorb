//! ROS 2 messages in memory, to and from CDR.
//!
//! A message is a C struct or a C++ object, laid out as its generated
//! code says. The introspection type supports
//! (`rosidl_typesupport_introspection_c` and `_cpp`) describe that layout
//! at run time: for each member its name, type, offset, and functions to
//! reach the elements of arrays and sequences. The C++ side copies that
//! description into the structs of this module ([`TypeDesc`],
//! [`MemberDesc`]: the same information, in a layout this crate fixes),
//! with functions to read and write strings ([`StringOps`]), which
//! differ between C (`rosidl_runtime_c__String`) and C++ (`std::string`).
//! [`MessageType`] is made from it once, and then converts messages.
//!
//! The CDR is what ROS 2 sends: XCDR1 plain CDR (DDS-XTypes 1.3, 7.4.1 and
//! 7.4.3.4), the members in order, after the encapsulation header.

use std::collections::BTreeMap;
use std::ffi::{CStr, c_char, c_void};
use std::sync::Arc;

use rustorb_cdr::{ByteOrder, Decoder, Encoder, Encoding};

/// The types of members, numbered as the field types of the
/// introspection type supports (`ROS_TYPE_*` in `field_types.h`).
pub mod kind {
    #![allow(missing_docs)]
    pub const FLOAT: u8 = 1;
    pub const DOUBLE: u8 = 2;
    pub const LONG_DOUBLE: u8 = 3;
    pub const CHAR: u8 = 4;
    pub const WCHAR: u8 = 5;
    pub const BOOLEAN: u8 = 6;
    pub const OCTET: u8 = 7;
    pub const UINT8: u8 = 8;
    pub const INT8: u8 = 9;
    pub const UINT16: u8 = 10;
    pub const INT16: u8 = 11;
    pub const UINT32: u8 = 12;
    pub const INT32: u8 = 13;
    pub const UINT64: u8 = 14;
    pub const INT64: u8 = 15;
    pub const STRING: u8 = 16;
    pub const WSTRING: u8 = 17;
    pub const MESSAGE: u8 = 18;
}

/// How many values a member holds ([`MemberDesc::container`]).
pub mod container {
    /// One value.
    pub const SINGLE: u8 = 0;
    /// `T[N]`: `array_size` values.
    pub const ARRAY: u8 = 1;
    /// `T[]`: a sequence.
    pub const SEQUENCE: u8 = 2;
    /// `T[<=N]`: a sequence of at most `array_size` values.
    pub const BOUNDED_SEQUENCE: u8 = 3;
}

/// A member of a message, as the C++ side describes it.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct MemberDesc {
    /// The name of the field.
    pub name: *const c_char,
    /// One of [`kind`].
    pub kind: u8,
    /// One of [`container`].
    pub container: u8,
    /// The length of an array, or the bound of a bounded sequence.
    pub array_size: usize,
    /// The bound of a bounded string, or 0.
    pub string_bound: usize,
    /// Where the member is in the message, in octets.
    pub offset: u32,
    /// The type of a [`kind::MESSAGE`] member.
    pub nested: *const TypeDesc,
    /// The number of elements of an array or sequence member.
    pub size: Option<unsafe extern "C" fn(*const c_void) -> usize>,
    /// The element `index` of an array or sequence member.
    pub get_const: Option<unsafe extern "C" fn(*const c_void, usize) -> *const c_void>,
    /// The same, to write.
    pub get: Option<unsafe extern "C" fn(*mut c_void, usize) -> *mut c_void>,
    /// Copies the element `index` to a value.
    pub fetch: Option<unsafe extern "C" fn(*const c_void, usize, *mut c_void)>,
    /// Copies a value to the element `index`.
    pub assign: Option<unsafe extern "C" fn(*mut c_void, usize, *const c_void)>,
    /// Resizes a sequence: `bool (*)(void *, size_t)` in C,
    /// `void (*)(void *, size_t)` in C++.
    pub resize: *const c_void,
}

/// The strings of one language.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct StringOps {
    /// The size of a string in memory, in octets.
    pub string_size: usize,
    /// The size of a wide string in memory, in octets.
    pub wstring_size: usize,
    /// The octets of a string (without a terminator).
    pub str_get: unsafe extern "C" fn(*const c_void, *mut *const u8, *mut usize),
    /// Sets a string. False when it cannot (no memory).
    pub str_set: unsafe extern "C" fn(*mut c_void, *const u8, usize) -> bool,
    /// The UTF-16 code units of a wide string.
    pub wstr_get: unsafe extern "C" fn(*const c_void, *mut *const u16, *mut usize),
    /// Sets a wide string. False when it cannot.
    pub wstr_set: unsafe extern "C" fn(*mut c_void, *const u16, usize) -> bool,
}

/// A message type, as the C++ side describes it.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct TypeDesc {
    /// `pkg__msg` (C) or `pkg::msg` (C++).
    pub namespace: *const c_char,
    /// The name in the package: `String`, `AddTwoInts_Request`.
    pub name: *const c_char,
    /// Whether the messages are C++ objects.
    pub cpp: bool,
    /// The size of a message in memory.
    pub size_of: usize,
    /// The number of members.
    pub member_count: u32,
    /// The members.
    pub members: *const MemberDesc,
    /// The strings of the language.
    pub ops: *const StringOps,
    /// The version of the type hash (RIHS: 1), or 0 for none.
    pub hash_version: u8,
    /// The type hash.
    pub hash: [u8; 32],
}

/// Why a message could not be converted, or a type not taken.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Error(pub String);

impl std::fmt::Display for Error {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str(&self.0)
    }
}

impl std::error::Error for Error {}

impl From<rustorb_cdr::Error> for Error {
    fn from(e: rustorb_cdr::Error) -> Self {
        Error(format!("CDR: {e}"))
    }
}

type Result<T> = std::result::Result<T, Error>;

fn err<T>(what: impl Into<String>) -> Result<T> {
    Err(Error(what.into()))
}

#[derive(Debug)]
struct Member {
    name: String,
    kind: u8,
    container: u8,
    array_size: usize,
    string_bound: usize,
    offset: usize,
    nested: Option<Arc<MessageType>>,
    /// The size of one element in memory.
    element_size: usize,
    size: Option<unsafe extern "C" fn(*const c_void) -> usize>,
    get_const: Option<unsafe extern "C" fn(*const c_void, usize) -> *const c_void>,
    get: Option<unsafe extern "C" fn(*mut c_void, usize) -> *mut c_void>,
    fetch: Option<unsafe extern "C" fn(*const c_void, usize, *mut c_void)>,
    assign: Option<unsafe extern "C" fn(*mut c_void, usize, *const c_void)>,
    resize: *const c_void,
}

/// A message type: converts its messages to and from CDR.
#[derive(Debug)]
pub struct MessageType {
    package: String,
    interface: String,
    name: String,
    cpp: bool,
    size_of: usize,
    ops: StringOps,
    members: Vec<Member>,
    hash: Option<(u8, [u8; 32])>,
    /// Whether a message in memory is its CDR ([`Self::plain`]).
    plain: bool,
}

// The pointers kept are to functions and to nothing else.
unsafe impl Send for MessageType {}
unsafe impl Sync for MessageType {}

/// The size in memory and in CDR of a value of a numeric `kind`.
fn primitive_size(kind: u8) -> Option<usize> {
    Some(match kind {
        kind::CHAR | kind::BOOLEAN | kind::OCTET | kind::UINT8 | kind::INT8 => 1,
        kind::WCHAR | kind::UINT16 | kind::INT16 => 2,
        kind::FLOAT | kind::UINT32 | kind::INT32 => 4,
        kind::DOUBLE | kind::UINT64 | kind::INT64 => 8,
        _ => return None,
    })
}

/// How deep message types may nest: a description that points to itself
/// is refused rather than followed for ever.
const MAX_DEPTH: usize = 64;

impl MessageType {
    /// Takes a description in.
    ///
    /// # Safety
    ///
    /// `desc` and what it points to (names, members, nested types, string
    /// operations) must be valid for the call, and its functions must stay
    /// valid as long as the type is used, with messages of the layout
    /// described.
    pub unsafe fn from_desc(desc: *const TypeDesc) -> Result<Arc<MessageType>> {
        unsafe { Self::from_desc_at(desc, 0) }
    }

    unsafe fn from_desc_at(desc: *const TypeDesc, depth: usize) -> Result<Arc<MessageType>> {
        if desc.is_null() {
            return err("no type description");
        }
        if depth > MAX_DEPTH {
            return err("a type nested too deep");
        }
        let d = unsafe { &*desc };
        let text = |p: *const c_char, what: &str| -> Result<String> {
            if p.is_null() {
                return err(format!("a type description without {what}"));
            }
            Ok(unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned())
        };
        let namespace = text(d.namespace, "a namespace")?;
        let name = text(d.name, "a name")?;
        // `pkg__msg` in C, `pkg::msg` in C++.
        let mut parts = namespace
            .split("::")
            .flat_map(|p| p.split("__"))
            .filter(|p| !p.is_empty());
        let (Some(package), Some(interface), None) = (parts.next(), parts.next(), parts.next())
        else {
            return err(format!(
                "type namespace {namespace:?} is not a package and a kind"
            ));
        };
        if d.ops.is_null() || (d.member_count > 0 && d.members.is_null()) {
            return err(format!("the description of {name} is incomplete"));
        }
        let ops = unsafe { *d.ops };
        let descs = if d.member_count == 0 {
            &[][..]
        } else {
            unsafe { std::slice::from_raw_parts(d.members, d.member_count as usize) }
        };
        let mut members = Vec::with_capacity(descs.len());
        for m in descs {
            let member_name = text(m.name, "a member name")?;
            let whose = || format!("{name}.{member_name}");
            let nested = if m.kind == kind::MESSAGE {
                Some(unsafe { Self::from_desc_at(m.nested, depth + 1) }?)
            } else {
                None
            };
            let element_size = match m.kind {
                kind::STRING => ops.string_size,
                kind::WSTRING => ops.wstring_size,
                kind::MESSAGE => nested.as_ref().map_or(0, |n| n.size_of),
                k => match primitive_size(k) {
                    Some(s) => s,
                    None => return err(format!("{}: type {k} is not supported", whose())),
                },
            };
            match m.container {
                container::SINGLE | container::ARRAY => {}
                container::SEQUENCE | container::BOUNDED_SEQUENCE => {
                    if m.size.is_none() || m.resize.is_null() {
                        return err(format!("{}: a sequence without its functions", whose()));
                    }
                    // A sequence is read element by element, or as one
                    // run from the first element.
                    if m.get_const.is_none() && m.fetch.is_none() {
                        return err(format!("{}: a sequence that cannot be read", whose()));
                    }
                    if m.get.is_none() && m.assign.is_none() {
                        return err(format!("{}: a sequence that cannot be written", whose()));
                    }
                }
                c => return err(format!("{}: container {c} is not known", whose())),
            }
            members.push(Member {
                name: member_name,
                kind: m.kind,
                container: m.container,
                array_size: m.array_size,
                string_bound: m.string_bound,
                offset: m.offset as usize,
                nested,
                element_size,
                size: m.size,
                get_const: m.get_const,
                get: m.get,
                fetch: m.fetch,
                assign: m.assign,
                resize: m.resize,
            });
        }
        let mut ty = MessageType {
            package: package.to_string(),
            interface: interface.to_string(),
            name,
            cpp: d.cpp,
            size_of: d.size_of,
            ops,
            members,
            hash: (d.hash_version != 0).then_some((d.hash_version, d.hash)),
            plain: false,
        };
        let (mut end, mut steps) = (0, 0);
        // The payload is padded to 4: a size that needs none.
        ty.plain = ty.size_of > 0
            && ty.size_of.is_multiple_of(4)
            && ty.laid_out_as_cdr(0, &mut end, &mut steps)
            && end == ty.size_of;
        Ok(Arc::new(ty))
    }

    /// Whether the members of a message at `base` in memory are where
    /// plain CDR has them, the CDR so far ending at `end` (both counted
    /// from the start of the outermost message): each of a fixed size,
    /// in order, with the padding of CDR and no other.
    fn laid_out_as_cdr(&self, base: usize, end: &mut usize, steps: &mut usize) -> bool {
        // Arrays of messages are walked element by element: not without
        // end.
        const MAX_STEPS: usize = 4096;
        for m in &self.members {
            let count = match m.container {
                container::SINGLE => 1,
                container::ARRAY => m.array_size,
                _ => return false,
            };
            let at = base + m.offset;
            if let Some(nested) = &m.nested {
                for i in 0..count {
                    *steps += 1;
                    if *steps > MAX_STEPS
                        || !nested.laid_out_as_cdr(at + i * m.element_size, end, steps)
                    {
                        return false;
                    }
                }
                continue;
            }
            // A wide character is not sent as it is in memory, and
            // strings are not of a fixed size.
            let size = match m.kind {
                kind::WCHAR => return false,
                k => match primitive_size(k) {
                    Some(s) => s,
                    None => return false,
                },
            };
            let aligned = end.next_multiple_of(size);
            if at != aligned {
                return false;
            }
            *end = aligned + size * count;
        }
        true
    }

    /// Whether a message in memory is its CDR in the byte order of the
    /// host: only members of a fixed size (numbers, arrays of them, and
    /// messages of such), each where CDR has it, and nothing after the
    /// last. Such a message can be loaned: built and read in the memory
    /// that is sent.
    pub fn plain(&self) -> bool {
        self.plain
    }

    /// The name as ROS 2 writes it: `std_msgs/msg/String`.
    pub fn ros_name(&self) -> String {
        format!("{}/{}/{}", self.package, self.interface, self.name)
    }

    /// The size of a message in memory.
    pub fn size_of(&self) -> usize {
        self.size_of
    }

    /// `msg`, `srv` or `action`.
    pub fn interface(&self) -> &str {
        &self.interface
    }

    /// The type hash the type support gives: its version and its value.
    pub fn hash(&self) -> Option<(u8, [u8; 32])> {
        self.hash
    }

    /// The definition of the type and of those it uses, each as the text
    /// of a `.msg` file under its name (`pkg/msg/Name`): what the DDS
    /// type is made from. Constants and default values are not in it:
    /// they are not part of the DDS type.
    pub fn definitions(&self, out: &mut BTreeMap<String, String>) {
        let name = self.ros_name();
        if out.contains_key(&name) {
            return;
        }
        let mut text = String::new();
        for m in &self.members {
            let base = match m.kind {
                kind::FLOAT => "float32".to_string(),
                kind::DOUBLE => "float64".to_string(),
                // The two that only an .idl file gives are written as
                // the nearest a .msg file has.
                kind::CHAR => "char".to_string(),
                kind::WCHAR => "uint16".to_string(),
                kind::BOOLEAN => "bool".to_string(),
                kind::OCTET => "byte".to_string(),
                kind::UINT8 => "uint8".to_string(),
                kind::INT8 => "int8".to_string(),
                kind::UINT16 => "uint16".to_string(),
                kind::INT16 => "int16".to_string(),
                kind::UINT32 => "uint32".to_string(),
                kind::INT32 => "int32".to_string(),
                kind::UINT64 => "uint64".to_string(),
                kind::INT64 => "int64".to_string(),
                kind::STRING | kind::WSTRING => {
                    let s = if m.kind == kind::STRING {
                        "string"
                    } else {
                        "wstring"
                    };
                    match m.string_bound {
                        0 => s.to_string(),
                        n => format!("{s}<={n}"),
                    }
                }
                _ => {
                    let nested = m.nested.as_ref().expect("made in from_desc");
                    nested.definitions(out);
                    nested.ros_name()
                }
            };
            let many = match m.container {
                container::ARRAY => format!("[{}]", m.array_size),
                container::SEQUENCE => "[]".to_string(),
                container::BOUNDED_SEQUENCE => format!("[<={}]", m.array_size),
                _ => String::new(),
            };
            text.push_str(&format!("{base}{many} {}\n", m.name));
        }
        out.insert(name, text);
    }

    /// The message at `message` as a serialized payload: the
    /// encapsulation header and the CDR, padded to 4 octets.
    ///
    /// # Safety
    ///
    /// `message` must point to a valid message of this type.
    pub unsafe fn serialize(&self, message: *const c_void) -> Result<Vec<u8>> {
        let mut enc = Encoder::new(ByteOrder::NATIVE, Encoding::Xcdr1);
        let id: [u8; 2] = match ByteOrder::NATIVE {
            ByteOrder::Big => [0x00, 0x00],
            ByteOrder::Little => [0x00, 0x01],
        };
        enc.write_octets(&id);
        enc.write_octets(&[0, 0]);
        enc.set_origin(4);
        unsafe { self.write(message.cast(), &mut enc) }?;
        let mut bytes = enc.into_bytes();
        // DDS-XTypes 1.3, 7.6.3.1.2: padded to 4, the padding counted in
        // the last two bits of the options.
        let pad = (4 - bytes.len() % 4) % 4;
        bytes.resize(bytes.len() + pad, 0);
        bytes[3] = pad as u8;
        Ok(bytes)
    }

    /// Reads a serialized payload into the message at `message`, which
    /// must be initialized.
    ///
    /// # Safety
    ///
    /// `message` must point to a valid, initialized message of this
    /// type.
    pub unsafe fn deserialize(&self, payload: &[u8], message: *mut c_void) -> Result<()> {
        let Some((header, body)) = payload.split_at_checked(4) else {
            return err("a payload without an encapsulation header");
        };
        // CDR_BE and CDR_LE (DDSI-RTPS 2.5, 10.5).
        let order = match (header[0], header[1]) {
            (0x00, 0x00) => ByteOrder::Big,
            (0x00, 0x01) => ByteOrder::Little,
            (a, b) => return err(format!("encapsulation {a:#04x}{b:02x} is not plain CDR")),
        };
        let mut dec = Decoder::new(body, order, Encoding::Xcdr1);
        unsafe { self.read(message.cast(), &mut dec) }
    }

    unsafe fn write(&self, message: *const u8, enc: &mut Encoder) -> Result<()> {
        for m in &self.members {
            let field = unsafe { message.add(m.offset) };
            unsafe { self.write_member(m, field, enc) }
                .map_err(|e| Error(format!("{}.{}: {}", self.name, m.name, e.0)))?;
        }
        Ok(())
    }

    unsafe fn write_member(&self, m: &Member, field: *const u8, enc: &mut Encoder) -> Result<()> {
        let count = match m.container {
            container::SINGLE => return unsafe { self.write_value(m, field, enc) },
            container::ARRAY => m.array_size,
            _ => {
                let size = m.size.expect("checked in from_desc");
                let n = unsafe { size(field.cast()) };
                if m.container == container::BOUNDED_SEQUENCE && n > m.array_size {
                    return err(format!(
                        "{n} elements, more than its bound {}",
                        m.array_size
                    ));
                }
                enc.write_len(n)?;
                n
            }
        };
        if count == 0 {
            return Ok(());
        }
        let sequence = m.container != container::ARRAY;
        // The first element: an array is in the message itself (a C
        // array, a std::array); a sequence gives it.
        let first = || -> *const u8 {
            match m.get_const {
                Some(get) => unsafe { get(field.cast(), 0) }.cast(),
                None if sequence => std::ptr::null(),
                None => field,
            }
        };
        if let Some(size) = primitive_size(m.kind) {
            // std::vector<bool> has no elements to point to: each is
            // fetched.
            let packed = self.cpp && sequence && m.kind == kind::BOOLEAN;
            let p = if packed { std::ptr::null() } else { first() };
            if p.is_null() {
                let Some(fetch) = m.fetch else {
                    return err("its elements cannot be reached");
                };
                for i in 0..count {
                    let mut v = [0u8; 8];
                    unsafe { fetch(field.cast(), i, v.as_mut_ptr().cast()) };
                    unsafe { write_primitive(m.kind, v.as_ptr(), enc) };
                }
                return Ok(());
            }
            // One run of values in memory order, which is the order
            // written.
            enc.align(size);
            enc.write_octets(unsafe { std::slice::from_raw_parts(p, count * size) });
            return Ok(());
        }
        for i in 0..count {
            let p: *const u8 = match m.get_const {
                Some(get) => unsafe { get(field.cast(), i) }.cast(),
                None if sequence => return err("its elements cannot be reached"),
                None => unsafe { field.add(i * m.element_size) },
            };
            unsafe { self.write_value(m, p, enc) }?;
        }
        Ok(())
    }

    /// Writes one value of the type of `m`, at `p`.
    unsafe fn write_value(&self, m: &Member, p: *const u8, enc: &mut Encoder) -> Result<()> {
        match m.kind {
            kind::STRING => {
                let (mut data, mut len) = (std::ptr::null(), 0usize);
                unsafe { (self.ops.str_get)(p.cast(), &mut data, &mut len) };
                if m.string_bound != 0 && len > m.string_bound {
                    return err(format!(
                        "{len} octets, more than its bound {}",
                        m.string_bound
                    ));
                }
                let s = if len == 0 {
                    &[][..]
                } else {
                    unsafe { std::slice::from_raw_parts(data, len) }
                };
                enc.write_string_bytes(s)?;
            }
            kind::WSTRING => {
                let (mut data, mut len) = (std::ptr::null(), 0usize);
                unsafe { (self.ops.wstr_get)(p.cast(), &mut data, &mut len) };
                if m.string_bound != 0 && len > m.string_bound {
                    return err(format!(
                        "{len} units, more than its bound {}",
                        m.string_bound
                    ));
                }
                write_wstring(enc, data, len)?;
            }
            kind::MESSAGE => {
                let nested = m.nested.as_ref().expect("made in from_desc");
                unsafe { nested.write(p, enc) }?;
            }
            k => unsafe { write_primitive(k, p, enc) },
        }
        Ok(())
    }

    unsafe fn read(&self, message: *mut u8, dec: &mut Decoder<'_>) -> Result<()> {
        for m in &self.members {
            let field = unsafe { message.add(m.offset) };
            unsafe { self.read_member(m, field, dec) }
                .map_err(|e| Error(format!("{}.{}: {}", self.name, m.name, e.0)))?;
        }
        Ok(())
    }

    unsafe fn read_member(&self, m: &Member, field: *mut u8, dec: &mut Decoder<'_>) -> Result<()> {
        let sequence = match m.container {
            container::SINGLE => return unsafe { self.read_value(m, field, dec) },
            container::ARRAY => false,
            _ => true,
        };
        let count = if sequence {
            // Each element takes at least one octet, so a length that
            // the payload cannot hold is refused before memory is asked
            // for.
            let n = dec.read_len(1)?;
            if m.container == container::BOUNDED_SEQUENCE && n > m.array_size {
                return err(format!(
                    "{n} elements, more than its bound {}",
                    m.array_size
                ));
            }
            unsafe { self.resize(m, field, n) }?;
            n
        } else {
            m.array_size
        };
        if count == 0 {
            return Ok(());
        }
        let element = |i: usize| -> *mut u8 {
            match m.get {
                Some(get) => unsafe { get(field.cast(), i) }.cast(),
                None if sequence => std::ptr::null_mut(),
                None => unsafe { field.add(i * m.element_size) },
            }
        };
        if let Some(size) = primitive_size(m.kind) {
            let packed = self.cpp && sequence && m.kind == kind::BOOLEAN;
            let first = if packed {
                std::ptr::null_mut()
            } else {
                element(0)
            };
            if first.is_null() {
                let Some(assign) = m.assign else {
                    return err("its elements cannot be reached");
                };
                for i in 0..count {
                    let mut v = [0u8; 8];
                    unsafe { read_primitive(m.kind, v.as_mut_ptr(), dec) }?;
                    unsafe { assign(field.cast(), i, v.as_ptr().cast()) };
                }
                return Ok(());
            }
            // A bool in memory must be 0 or 1, whatever was sent; and
            // values of another byte order are turned one by one.
            if m.kind == kind::BOOLEAN || (size > 1 && dec.byte_order() != ByteOrder::NATIVE) {
                for i in 0..count {
                    unsafe { read_primitive(m.kind, first.add(i * size), dec) }?;
                }
                return Ok(());
            }
            let mut done = 0;
            while done < count {
                let bytes = dec.read_elements(size, count - done)?;
                unsafe {
                    std::ptr::copy_nonoverlapping(
                        bytes.as_ptr(),
                        first.add(done * size),
                        bytes.len(),
                    )
                };
                done += bytes.len() / size;
            }
            return Ok(());
        }
        for i in 0..count {
            let p = element(i);
            if p.is_null() {
                return err("its elements cannot be reached");
            }
            unsafe { self.read_value(m, p, dec) }?;
        }
        Ok(())
    }

    unsafe fn resize(&self, m: &Member, field: *mut u8, n: usize) -> Result<()> {
        if self.cpp {
            let f: unsafe extern "C" fn(*mut c_void, usize) =
                unsafe { std::mem::transmute(m.resize) };
            unsafe { f(field.cast(), n) };
        } else {
            let f: unsafe extern "C" fn(*mut c_void, usize) -> bool =
                unsafe { std::mem::transmute(m.resize) };
            if !unsafe { f(field.cast(), n) } {
                return err(format!("no memory for {n} elements"));
            }
        }
        Ok(())
    }

    /// Reads one value of the type of `m` to `p`.
    unsafe fn read_value(&self, m: &Member, p: *mut u8, dec: &mut Decoder<'_>) -> Result<()> {
        match m.kind {
            kind::STRING => {
                let s = dec.read_string_bytes()?;
                if m.string_bound != 0 && s.len() > m.string_bound {
                    return err(format!(
                        "{} octets, more than its bound {}",
                        s.len(),
                        m.string_bound
                    ));
                }
                if !unsafe { (self.ops.str_set)(p.cast(), s.as_ptr(), s.len()) } {
                    return err("no memory for a string");
                }
            }
            kind::WSTRING => {
                let units = read_wstring(dec)?;
                if m.string_bound != 0 && units.len() > m.string_bound {
                    return err(format!(
                        "{} units, more than its bound {}",
                        units.len(),
                        m.string_bound
                    ));
                }
                if !unsafe { (self.ops.wstr_set)(p.cast(), units.as_ptr(), units.len()) } {
                    return err("no memory for a string");
                }
            }
            kind::MESSAGE => {
                let nested = m.nested.as_ref().expect("made in from_desc");
                unsafe { nested.read(p, dec) }?;
            }
            k => unsafe { read_primitive(k, p, dec) }?,
        }
        Ok(())
    }
}

/// Writes the value of numeric `kind` at `p` (not necessarily aligned).
unsafe fn write_primitive(kind: u8, p: *const u8, enc: &mut Encoder) {
    unsafe {
        match primitive_size(kind) {
            Some(1) => enc.write_octet(*p),
            Some(2) => enc.write_u16(p.cast::<u16>().read_unaligned()),
            Some(4) => enc.write_u32(p.cast::<u32>().read_unaligned()),
            _ => enc.write_u64(p.cast::<u64>().read_unaligned()),
        }
    }
}

/// Reads a value of numeric `kind` to `p` (not necessarily aligned).
unsafe fn read_primitive(kind: u8, p: *mut u8, dec: &mut Decoder<'_>) -> Result<()> {
    unsafe {
        match primitive_size(kind) {
            Some(1) if kind == kind::BOOLEAN => *p = u8::from(dec.read_octet()? != 0),
            Some(1) => *p = dec.read_octet()?,
            Some(2) => p.cast::<u16>().write_unaligned(dec.read_u16()?),
            Some(4) => p.cast::<u32>().write_unaligned(dec.read_u32()?),
            _ => p.cast::<u64>().write_unaligned(dec.read_u64()?),
        }
    }
    Ok(())
}

/// A wide string as ROS 2 sends it. This is not the `wstring` of
/// DDS-XTypes: it is what the `rmw_serialize` of rmw_fastrtps_cpp (Jazzy)
/// gives, which the tests compare with: the number of UTF-16 code units,
/// then each unit as an aligned `unsigned long`, without a terminator.
fn write_wstring(enc: &mut Encoder, data: *const u16, len: usize) -> Result<()> {
    enc.write_len(len)?;
    for i in 0..len {
        enc.write_u32(u32::from(unsafe { data.add(i).read_unaligned() }));
    }
    Ok(())
}

fn read_wstring(dec: &mut Decoder<'_>) -> Result<Vec<u16>> {
    let n = dec.read_len(4)?;
    let mut units = Vec::with_capacity(n);
    for _ in 0..n {
        let unit = dec.read_u32()?;
        let Ok(unit) = u16::try_from(unit) else {
            return err(format!("{unit:#x} is not a UTF-16 code unit"));
        };
        units.push(unit);
    }
    Ok(units)
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use std::mem::{offset_of, size_of};

    // Messages laid out here as generated C code would lay them out, with
    // Vec for the strings and the sequences.

    #[repr(C)]
    #[derive(Debug, Default, Clone, PartialEq)]
    pub(crate) struct Inner {
        a: u8,
        b: u32,
    }

    #[repr(C)]
    #[derive(Debug, Default, Clone, PartialEq)]
    pub(crate) struct Outer {
        flag: bool,
        x: i16,
        d: f64,
        pub(crate) name: Vec<u8>,
        wide: Vec<u16>,
        arr: [u16; 3],
        seq: Vec<u32>,
        inner: Inner,
        inners: Vec<Inner>,
        names: [Vec<u8>; 2],
        few: Vec<u8>,
    }

    unsafe extern "C" fn str_get(s: *const c_void, data: *mut *const u8, len: *mut usize) {
        let s = unsafe { &*s.cast::<Vec<u8>>() };
        unsafe {
            *data = s.as_ptr();
            *len = s.len();
        }
    }

    unsafe extern "C" fn str_set(s: *mut c_void, data: *const u8, len: usize) -> bool {
        let s = unsafe { &mut *s.cast::<Vec<u8>>() };
        *s = unsafe { std::slice::from_raw_parts(data, len) }.to_vec();
        true
    }

    unsafe extern "C" fn wstr_get(s: *const c_void, data: *mut *const u16, len: *mut usize) {
        let s = unsafe { &*s.cast::<Vec<u16>>() };
        unsafe {
            *data = s.as_ptr();
            *len = s.len();
        }
    }

    unsafe extern "C" fn wstr_set(s: *mut c_void, data: *const u16, len: usize) -> bool {
        let s = unsafe { &mut *s.cast::<Vec<u16>>() };
        *s = unsafe { std::slice::from_raw_parts(data, len) }.to_vec();
        true
    }

    static OPS: StringOps = StringOps {
        string_size: size_of::<Vec<u8>>(),
        wstring_size: size_of::<Vec<u16>>(),
        str_get,
        str_set,
        wstr_get,
        wstr_set,
    };

    unsafe extern "C" fn size<T>(v: *const c_void) -> usize {
        unsafe { &*v.cast::<Vec<T>>() }.len()
    }

    unsafe extern "C" fn get_const<T>(v: *const c_void, i: usize) -> *const c_void {
        let v = unsafe { &*v.cast::<Vec<T>>() };
        v[i..].as_ptr().cast()
    }

    unsafe extern "C" fn get<T>(v: *mut c_void, i: usize) -> *mut c_void {
        let v = unsafe { &mut *v.cast::<Vec<T>>() };
        v[i..].as_mut_ptr().cast()
    }

    unsafe extern "C" fn resize<T: Default + Clone>(v: *mut c_void, n: usize) -> bool {
        let v = unsafe { &mut *v.cast::<Vec<T>>() };
        v.clear();
        v.resize(n, T::default());
        true
    }

    fn member(name: &'static CStr, kind: u8, offset: usize) -> MemberDesc {
        MemberDesc {
            name: name.as_ptr(),
            kind,
            container: container::SINGLE,
            array_size: 0,
            string_bound: 0,
            offset: offset as u32,
            nested: std::ptr::null(),
            size: None,
            get_const: None,
            get: None,
            fetch: None,
            assign: None,
            resize: std::ptr::null(),
        }
    }

    fn sequence<T: Default + Clone>(name: &'static CStr, kind: u8, offset: usize) -> MemberDesc {
        MemberDesc {
            container: container::SEQUENCE,
            size: Some(size::<T>),
            get_const: Some(get_const::<T>),
            get: Some(get::<T>),
            resize: resize::<T> as *const c_void,
            ..member(name, kind, offset)
        }
    }

    fn type_desc(name: &'static CStr, size_of: usize, members: &[MemberDesc]) -> TypeDesc {
        TypeDesc {
            namespace: c"pkg__msg".as_ptr(),
            name: name.as_ptr(),
            cpp: false,
            size_of,
            member_count: members.len() as u32,
            members: members.as_ptr(),
            ops: &OPS,
            hash_version: 0,
            hash: [0; 32],
        }
    }

    fn with_outer<R>(change: impl FnOnce(&mut [MemberDesc]), f: impl FnOnce(&TypeDesc) -> R) -> R {
        let inner_members = [
            member(c"a", kind::UINT8, offset_of!(Inner, a)),
            member(c"b", kind::UINT32, offset_of!(Inner, b)),
        ];
        let inner = type_desc(c"Inner", size_of::<Inner>(), &inner_members);
        let mut members = [
            member(c"flag", kind::BOOLEAN, offset_of!(Outer, flag)),
            member(c"x", kind::INT16, offset_of!(Outer, x)),
            member(c"d", kind::DOUBLE, offset_of!(Outer, d)),
            member(c"name", kind::STRING, offset_of!(Outer, name)),
            member(c"wide", kind::WSTRING, offset_of!(Outer, wide)),
            MemberDesc {
                container: container::ARRAY,
                array_size: 3,
                ..member(c"arr", kind::UINT16, offset_of!(Outer, arr))
            },
            sequence::<u32>(c"seq", kind::UINT32, offset_of!(Outer, seq)),
            MemberDesc {
                nested: &inner,
                ..member(c"inner", kind::MESSAGE, offset_of!(Outer, inner))
            },
            MemberDesc {
                nested: &inner,
                ..sequence::<Inner>(c"inners", kind::MESSAGE, offset_of!(Outer, inners))
            },
            MemberDesc {
                container: container::ARRAY,
                array_size: 2,
                string_bound: 4,
                ..member(c"names", kind::STRING, offset_of!(Outer, names))
            },
            MemberDesc {
                container: container::BOUNDED_SEQUENCE,
                array_size: 2,
                ..sequence::<u8>(c"few", kind::UINT8, offset_of!(Outer, few))
            },
        ];
        change(&mut members);
        f(&type_desc(c"Outer", size_of::<Outer>(), &members))
    }

    /// A message of a fixed size whose memory is its CDR.
    #[repr(C)]
    #[derive(Debug, Default, Clone, Copy, PartialEq)]
    pub(crate) struct Fixed {
        pub(crate) a: u8,
        pub(crate) b: u32,
        pub(crate) d: f64,
        pub(crate) arr: [u16; 4],
        pub(crate) inners: [(u8, u32); 2],
    }

    /// The type of `Fixed`, with `tail` more members after the last: a
    /// `u8` that the size does not hold.
    fn fixed_desc<R>(odd: bool, f: impl FnOnce(&TypeDesc) -> R) -> R {
        let inner_members = [
            member(c"a", kind::UINT8, offset_of!(Inner, a)),
            member(c"b", kind::UINT32, offset_of!(Inner, b)),
        ];
        let inner = type_desc(c"Inner", size_of::<Inner>(), &inner_members);
        let members = [
            member(c"a", kind::UINT8, offset_of!(Fixed, a)),
            member(c"b", kind::UINT32, offset_of!(Fixed, b)),
            // Put where CDR does not have it.
            member(c"d", kind::DOUBLE, offset_of!(Fixed, d) + usize::from(odd)),
            MemberDesc {
                container: container::ARRAY,
                array_size: 4,
                ..member(c"arr", kind::UINT16, offset_of!(Fixed, arr))
            },
            MemberDesc {
                container: container::ARRAY,
                array_size: 2,
                nested: &inner,
                ..member(c"inners", kind::MESSAGE, offset_of!(Fixed, inners))
            },
        ];
        f(&type_desc(c"Fixed", size_of::<Fixed>(), &members))
    }

    pub(crate) fn fixed_type() -> Arc<MessageType> {
        fixed_desc(false, |d| unsafe { MessageType::from_desc(d) }).unwrap()
    }

    #[test]
    fn plain_is_a_fixed_size_laid_out_as_cdr() {
        let fixed = fixed_type();
        assert!(fixed.plain());
        // Its memory is its CDR.
        let message = Fixed {
            a: 1,
            b: 2,
            d: 3.5,
            arr: [4, 5, 6, 7],
            inners: [(8, 9), (10, 11)],
        };
        let bytes = unsafe { fixed.serialize((&raw const message).cast()) }.unwrap();
        let mut memory = [0u8; size_of::<Fixed>()];
        // The padding of the message is not set: member by member.
        let at = (&raw const message).cast::<u8>();
        for (offset, len) in [
            (0, 1),
            (4, 4),
            (8, 8),
            (16, 8),
            (24, 1),
            (28, 4),
            (32, 1),
            (36, 4),
        ] {
            unsafe {
                std::ptr::copy_nonoverlapping(at.add(offset), memory[offset..].as_mut_ptr(), len)
            };
        }
        assert_eq!(bytes[4..], memory);

        // Not with strings and sequences, nor with a member elsewhere, nor
        // with padding after the last member.
        assert!(!outer_type().plain());
        assert!(
            !fixed_desc(true, |d| unsafe { MessageType::from_desc(d) })
                .unwrap()
                .plain()
        );
        let members = [member(c"b", kind::UINT32, 0), member(c"a", kind::UINT8, 4)];
        let padded = type_desc(c"Padded", 8, &members);
        assert!(!unsafe { MessageType::from_desc(&padded) }.unwrap().plain());
        let members = [member(c"w", kind::WCHAR, 0), member(c"x", kind::UINT16, 2)];
        let wide = type_desc(c"Wide", 4, &members);
        assert!(!unsafe { MessageType::from_desc(&wide) }.unwrap().plain());
    }

    pub(crate) fn outer_type() -> Arc<MessageType> {
        with_outer(|_| {}, |d| unsafe { MessageType::from_desc(d) }).unwrap()
    }

    pub(crate) fn sample() -> Outer {
        Outer {
            flag: true,
            x: -2,
            d: 1.5,
            name: b"hi".to_vec(),
            wide: vec![0x3042],
            arr: [1, 2, 3],
            seq: vec![7],
            inner: Inner { a: 9, b: 10 },
            inners: vec![Inner { a: 1, b: 2 }],
            names: [b"a".to_vec(), Vec::new()],
            few: Vec::new(),
        }
    }

    /// The sample in little-endian plain CDR.
    #[rustfmt::skip]
    const SAMPLE_LE: &[u8] = &[
        0x00, 0x01, 0x00, 0x00, // encapsulation
        0x01, 0x00, 0xfe, 0xff, // flag, x
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xf8, 0x3f, // d
        3, 0, 0, 0, b'h', b'i', 0, 0, // name
        1, 0, 0, 0, 0x42, 0x30, 0, 0, // wide
        1, 0, 2, 0, 3, 0, 0, 0, // arr
        1, 0, 0, 0, 7, 0, 0, 0, // seq
        9, 0, 0, 0, 10, 0, 0, 0, // inner
        1, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, // inners
        2, 0, 0, 0, b'a', 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, // names
        0, 0, 0, 0, // few
    ];

    fn to_message(ty: &MessageType, payload: &[u8]) -> Result<Outer> {
        let mut out = Outer::default();
        unsafe { ty.deserialize(payload, (&raw mut out).cast()) }?;
        Ok(out)
    }

    #[test]
    fn names() {
        let ty = outer_type();
        assert_eq!(ty.ros_name(), "pkg/msg/Outer");
        assert_eq!(ty.size_of(), size_of::<Outer>());
    }

    #[cfg(target_endian = "little")]
    #[test]
    fn writes_plain_cdr() {
        let ty = outer_type();
        let message = sample();
        let bytes = unsafe { ty.serialize((&raw const message).cast()) }.unwrap();
        assert_eq!(bytes, SAMPLE_LE);
    }

    #[test]
    fn padding_is_counted() {
        let ty = outer_type();
        let mut message = sample();
        message.few = vec![5];
        let bytes = unsafe { ty.serialize((&raw const message).cast()) }.unwrap();
        assert_eq!(bytes.len() % 4, 0);
        assert_eq!(bytes[3], 3);
        assert_eq!(to_message(&ty, &bytes).unwrap(), message);
    }

    #[test]
    fn reads_what_it_writes() {
        let ty = outer_type();
        let message = sample();
        let bytes = unsafe { ty.serialize((&raw const message).cast()) }.unwrap();
        assert_eq!(to_message(&ty, &bytes).unwrap(), message);
        // Over a message that holds other values.
        let mut out = sample();
        out.seq = vec![1, 2, 3];
        out.name = b"other".to_vec();
        unsafe { ty.deserialize(&bytes, (&raw mut out).cast()) }.unwrap();
        assert_eq!(out, message);
    }

    #[test]
    fn reads_both_byte_orders() {
        let ty = outer_type();
        assert_eq!(to_message(&ty, SAMPLE_LE).unwrap(), sample());
        #[rustfmt::skip]
        let big: &[u8] = &[
            0x00, 0x00, 0x00, 0x00,
            0x01, 0x00, 0xff, 0xfe,
            0, 0, 0, 0, 0x3f, 0xf8, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 3, b'h', b'i', 0, 0,
            0, 0, 0, 1, 0, 0, 0x30, 0x42,
            0, 1, 0, 2, 0, 3, 0, 0,
            0, 0, 0, 1, 0, 0, 0, 7,
            9, 0, 0, 0, 0, 0, 0, 10,
            0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 2,
            0, 0, 0, 2, b'a', 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0,
            0, 0, 0, 0,
        ];
        assert_eq!(to_message(&ty, big).unwrap(), sample());
    }

    #[test]
    fn a_bool_read_is_0_or_1() {
        let ty = outer_type();
        let mut bytes = SAMPLE_LE.to_vec();
        bytes[4] = 0x7f;
        let mut out = std::mem::MaybeUninit::<Outer>::new(Outer::default());
        unsafe { ty.deserialize(&bytes, out.as_mut_ptr().cast()) }.unwrap();
        let flag = unsafe {
            out.as_ptr()
                .cast::<u8>()
                .add(offset_of!(Outer, flag))
                .read()
        };
        assert_eq!(flag, 1);
        unsafe { out.assume_init_drop() };
    }

    #[test]
    fn refuses_bad_payloads() {
        let ty = outer_type();
        for len in 0..SAMPLE_LE.len() {
            assert!(to_message(&ty, &SAMPLE_LE[..len]).is_err(), "cut at {len}");
        }
        // Not plain CDR: PL_CDR_LE.
        let mut other = SAMPLE_LE.to_vec();
        other[1] = 0x03;
        assert!(to_message(&ty, &other).is_err());
        // A sequence longer than the payload.
        let mut long = SAMPLE_LE.to_vec();
        long[44..48].copy_from_slice(&u32::MAX.to_le_bytes());
        assert!(to_message(&ty, &long).is_err());
        // A wide character that is not a UTF-16 code unit.
        let mut wide = SAMPLE_LE.to_vec();
        wide[34] = 1;
        let e = to_message(&ty, &wide).unwrap_err();
        assert!(e.0.contains("Outer.wide"), "{e}");
    }

    #[test]
    fn keeps_bounds() {
        let ty = outer_type();
        let mut message = sample();
        message.few = vec![1, 2, 3];
        let e = unsafe { ty.serialize((&raw const message).cast()) }.unwrap_err();
        assert!(e.0.contains("Outer.few"), "{e}");
        let mut message = sample();
        message.names[1] = b"12345".to_vec();
        let e = unsafe { ty.serialize((&raw const message).cast()) }.unwrap_err();
        assert!(e.0.contains("Outer.names"), "{e}");
        // The same from a payload.
        let mut bytes = SAMPLE_LE.to_vec();
        let at = bytes.len() - 4;
        bytes[at] = 3;
        bytes.extend_from_slice(&[1, 2, 3, 0]);
        assert!(to_message(&ty, &bytes).is_err());
    }

    #[test]
    fn refuses_bad_descriptions() {
        assert!(unsafe { MessageType::from_desc(std::ptr::null()) }.is_err());
        let bad = |change: fn(&mut [MemberDesc])| {
            with_outer(change, |d| unsafe { MessageType::from_desc(d) }).unwrap_err()
        };
        bad(|m| m[0].kind = 99);
        bad(|m| m[0].kind = kind::LONG_DOUBLE);
        bad(|m| m[0].container = 9);
        bad(|m| m[6].size = None);
        bad(|m| m[6].resize = std::ptr::null());
        bad(|m| m[7].nested = std::ptr::null());
        bad(|m| m[1].name = std::ptr::null());
        let mut d = type_desc(c"T", 0, &[]);
        d.namespace = c"just_a_package".as_ptr();
        assert!(unsafe { MessageType::from_desc(&d) }.is_err());
        d.namespace = c"pkg::srv".as_ptr();
        let ty = unsafe { MessageType::from_desc(&d) }.unwrap();
        assert_eq!(ty.ros_name(), "pkg/srv/T");
    }
}
