#include "vanta/core/log.hpp"

#include <gtest/gtest.h>

TEST(Log, LevelRoundTrip) {
  using vanta::log::Level;
  const Level old = vanta::log::level();
  vanta::log::set_level(Level::Debug);
  EXPECT_EQ(vanta::log::level(), Level::Debug);
  vanta::log::set_level(Level::Quiet);
  testing::internal::CaptureStderr();
  vanta::log::write(Level::Error, "hidden");
  EXPECT_TRUE(testing::internal::GetCapturedStderr().empty());
  vanta::log::set_level(Level::Info);
  testing::internal::CaptureStderr();
  vanta::log::write(Level::Info, "shown");
  vanta::log::write(Level::Debug, "hidden");
  EXPECT_EQ(testing::internal::GetCapturedStderr(), "[vanta] info: shown\n");
  vanta::log::set_level(old);
}
