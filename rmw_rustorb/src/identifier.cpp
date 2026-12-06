// rmw_get_implementation_identifier and rmw_get_serialization_format.

#include "rmw/rmw.h"

#include "core.h"

extern "C"
{
const char *
rmw_get_implementation_identifier(void)
{
  return rrmw_identifier();
}

const char *
rmw_get_serialization_format(void)
{
  return rrmw_serialization_format();
}
}  // extern "C"
