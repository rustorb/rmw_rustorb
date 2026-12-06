// The functions of the core (core/, Rust), as the rmw functions call them.
#ifndef RMW_RUSTORB__CORE_H_
#define RMW_RUSTORB__CORE_H_

#ifdef __cplusplus
extern "C"
{
#endif

/// The identifier of this rmw implementation: a string that lives as long
/// as the library.
const char * rrmw_identifier(void);

/// The serialization format of the messages: "cdr".
const char * rrmw_serialization_format(void);

#ifdef __cplusplus
}
#endif

#endif  // RMW_RUSTORB__CORE_H_
