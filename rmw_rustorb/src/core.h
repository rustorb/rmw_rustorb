// The functions of the core (core/, Rust), as the rmw functions call them.
#ifndef RMW_RUSTORB__CORE_H_
#define RMW_RUSTORB__CORE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/// The identifier of this rmw implementation: a string that lives as long
/// as the library.
const char * rrmw_identifier(void);

/// The serialization format of the messages: "cdr".
const char * rrmw_serialization_format(void);

/// Why the last rrmw function that failed on this thread failed. Valid
/// until the next failure on the thread.
const char * rrmw_last_error(void);

// ---- Message types (core/src/types.rs) ----

struct rrmw_type_desc;

/// A member of a message. The kinds are the field types of the
/// introspection type supports (ROS_TYPE_*).
typedef struct rrmw_member_desc
{
  const char * name;
  uint8_t kind;
  /// One of RRMW_SINGLE, RRMW_ARRAY, RRMW_SEQUENCE, RRMW_BOUNDED_SEQUENCE.
  uint8_t container;
  /// The length of an array, or the bound of a bounded sequence.
  size_t array_size;
  /// The bound of a bounded string, or 0.
  size_t string_bound;
  uint32_t offset;
  /// The type of a member that is a message.
  const struct rrmw_type_desc * nested;
  size_t (* size)(const void *);
  const void * (* get_const)(const void *, size_t);
  void * (* get)(void *, size_t);
  void (* fetch)(const void *, size_t, void *);
  void (* assign)(void *, size_t, const void *);
  /// bool (*)(void *, size_t) in C, void (*)(void *, size_t) in C++.
  const void * resize;
} rrmw_member_desc;

#define RRMW_SINGLE 0
#define RRMW_ARRAY 1
#define RRMW_SEQUENCE 2
#define RRMW_BOUNDED_SEQUENCE 3

/// The strings of one language: their size in memory, and how to read
/// and set them.
typedef struct rrmw_string_ops
{
  size_t string_size;
  size_t wstring_size;
  void (* str_get)(const void *, const uint8_t **, size_t *);
  bool (* str_set)(void *, const uint8_t *, size_t);
  void (* wstr_get)(const void *, const uint16_t **, size_t *);
  bool (* wstr_set)(void *, const uint16_t *, size_t);
} rrmw_string_ops;

/// A message type.
typedef struct rrmw_type_desc
{
  /// "pkg__msg" (C) or "pkg::msg" (C++).
  const char * message_namespace;
  const char * name;
  /// Whether the messages are C++ objects.
  bool cpp;
  size_t size_of;
  uint32_t member_count;
  const rrmw_member_desc * members;
  const rrmw_string_ops * ops;
} rrmw_type_desc;

/// A message type the core has taken in.
typedef struct rrmw_type rrmw_type;

/// Takes a description in: all of it is copied, only its functions must
/// stay. NULL when it cannot be used (rrmw_last_error).
const rrmw_type * rrmw_type_new(const rrmw_type_desc * desc);

void rrmw_type_free(const rrmw_type * type);

/// Serializes a message. `reserve` is called once with the length of the
/// payload and gives where to write it (NULL: no memory).
bool rrmw_serialize(
  const rrmw_type * type, const void * message,
  void * context, uint8_t * (*reserve)(void * context, size_t len));

/// Reads a payload into an initialized message.
bool rrmw_deserialize(
  const rrmw_type * type, const uint8_t * data, size_t len, void * message);

#ifdef __cplusplus
}
#endif

#endif  // RMW_RUSTORB__CORE_H_
