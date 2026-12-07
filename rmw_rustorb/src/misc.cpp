// The small ones: features, the log level.

#include "rmw/features.h"

#include "common.hpp"

extern "C"
{
bool
rmw_feature_supported(rmw_feature_t feature)
{
  // Of a message taken, its sequence number at its publisher is known.
  return feature == RMW_FEATURE_MESSAGE_INFO_PUBLICATION_SEQUENCE_NUMBER;
}

rmw_ret_t
rmw_set_log_severity(rmw_log_severity_t /*severity*/)
{
  // The DDS underneath does not log.
  return RMW_RET_OK;
}
}  // extern "C"
