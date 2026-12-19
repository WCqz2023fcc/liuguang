#include <gtest/gtest.h>

#include "core/version.h"

TEST(Version, ReportsCompiledVersion) {
  EXPECT_EQ(ft::core::version(), FT_VERSION);
}

TEST(Version, IsNotEmpty) {
  EXPECT_FALSE(ft::core::version().empty());
}
