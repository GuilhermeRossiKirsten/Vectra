#include "vanta/core/error.hpp"

#include <gtest/gtest.h>

TEST(Error, ResultCarriesValue) {
  vanta::Result<int> r = 7;
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(*r, 7);
}

TEST(Error, ResultCarriesError) {
  vanta::Result<int> r = vanta::make_error(vanta::ErrorCode::InvalidFormat, "bad");
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, vanta::ErrorCode::InvalidFormat);
  EXPECT_EQ(vanta::to_string(r.error().code), "invalid-format");
}
