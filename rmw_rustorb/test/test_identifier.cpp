#include <gtest/gtest.h>

#include "rmw/rmw.h"

TEST(Identifier, is_rmw_rustorb)
{
  EXPECT_STREQ(rmw_get_implementation_identifier(), "rmw_rustorb");
  // The same pointer each time: rmw compares identifiers by address too.
  EXPECT_EQ(rmw_get_implementation_identifier(), rmw_get_implementation_identifier());
}

TEST(Identifier, serialization_format_is_cdr)
{
  EXPECT_STREQ(rmw_get_serialization_format(), "cdr");
}
