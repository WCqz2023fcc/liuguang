#include <gtest/gtest.h>

#include <cstdint>

#include "core/error.h"
#include "domain/device_metrics.h"
#include "test_util.h"

using namespace ft;

namespace {

std::uint64_t KiB(std::uint64_t value) { return value * 1024U; }

}  // namespace

TEST(DeviceMetricsParser, DfParsesDataRow) {
  const auto result = domain::parse_df_storage(read_fixture("device_metrics_df.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().total_bytes, KiB(131072000));
  EXPECT_EQ(result.value().used_bytes, KiB(65536000));
  EXPECT_EQ(result.value().available_bytes, KiB(65536000));
  EXPECT_EQ(result.value().used_percent, 50);
}

TEST(DeviceMetricsParser, DfParsesRealAliothUserMount) {
  const auto result =
      domain::parse_df_storage(read_fixture("device_metrics_df_alioth.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().total_bytes, KiB(236378076));
  EXPECT_EQ(result.value().used_bytes, KiB(32755840));
  EXPECT_EQ(result.value().available_bytes, KiB(203491164));
  EXPECT_EQ(result.value().used_percent, 14);
}

TEST(DeviceMetricsParser, ParsesRealAliothMetricsFormats) {
  const auto memory =
      domain::parse_meminfo(read_fixture("device_metrics_meminfo_alioth.txt"));
  ASSERT_TRUE(memory.ok()) << memory.error().message;
  EXPECT_EQ(memory.value().total_bytes, KiB(11783380));
  EXPECT_EQ(memory.value().available_bytes, KiB(8315812));
  EXPECT_EQ(memory.value().used_percent, 29);

  const auto battery =
      domain::parse_battery_dumpsys(read_fixture("device_metrics_battery_alioth.txt"));
  ASSERT_TRUE(battery.ok()) << battery.error().message;
  EXPECT_EQ(battery.value().percent, 80);
  ASSERT_TRUE(battery.value().temperature_c.has_value());
  EXPECT_NEAR(*battery.value().temperature_c, 29.0, 1e-9);

  const auto cpu =
      domain::parse_cpu_frequencies(read_fixture("device_metrics_cpu_alioth.txt"));
  ASSERT_TRUE(cpu.ok()) << cpu.error().message;
  ASSERT_EQ(cpu.value().size(), 8U);
  EXPECT_EQ(cpu.value()[0].core, 0);
  EXPECT_EQ(cpu.value()[0].current_mhz, 1805);
  EXPECT_EQ(cpu.value()[0].max_mhz, 1805);
  EXPECT_EQ(cpu.value()[1].current_mhz, 1517);
  EXPECT_EQ(cpu.value()[1].percent, 84);
  EXPECT_EQ(cpu.value()[7].current_mhz, 845);
  EXPECT_EQ(cpu.value()[7].max_mhz, 3187);
  EXPECT_EQ(cpu.value()[7].percent, 27);
}

TEST(DeviceMetricsParser, DfRejectsMissingDataRow) {
  const auto result = domain::parse_df_storage(
      "Filesystem 1K-blocks Used Available Use% Mounted on\n");
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ParseError);
  EXPECT_NE(result.error().message.find("/data"), std::string::npos);
}

TEST(DeviceMetricsParser, DfRejectsInconsistentCounts) {
  const auto result = domain::parse_df_storage(
      "Filesystem 1K-blocks Used Available Use% Mounted on\n"
      "/dev/block/dm-9 1000 2000 0 200% /data\n");
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ParseError);
  EXPECT_NE(result.error().message.find("used space above total"), std::string::npos);
}

TEST(DeviceMetricsParser, DfSkipsNonNumericRows) {
  const auto result = domain::parse_df_storage(
      "Filesystem 1K-blocks Used Available Use% Mounted on\n"
      "/dev/block/dm-9 - - - - /data\n");
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, core::ErrorCode::ParseError);
}

TEST(DeviceMetricsParser, MeminfoUsesMemAvailable) {
  const auto result = domain::parse_meminfo(read_fixture("device_metrics_meminfo.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const std::uint64_t total = KiB(11965432);
  const std::uint64_t available = KiB(7654321);
  EXPECT_EQ(result.value().total_bytes, total);
  EXPECT_EQ(result.value().available_bytes, available);
  EXPECT_EQ(result.value().used_bytes, total - available);
  EXPECT_EQ(result.value().used_percent, 36);
}

TEST(DeviceMetricsParser, MeminfoFallsBackToFreeBuffersCached) {
  const auto result = domain::parse_meminfo(
      "MemTotal:       6000 kB\n"
      "MemFree:        1000 kB\n"
      "Buffers:         200 kB\n"
      "Cached:          300 kB\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().total_bytes, KiB(6000));
  EXPECT_EQ(result.value().available_bytes, KiB(1500));
  EXPECT_EQ(result.value().used_bytes, KiB(4500));
  EXPECT_EQ(result.value().used_percent, 75);
}

TEST(DeviceMetricsParser, MeminfoClampsAvailableToTotal) {
  const auto result = domain::parse_meminfo(
      "MemTotal: 100 kB\n"
      "MemAvailable: 200 kB\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().available_bytes, KiB(100));
  EXPECT_EQ(result.value().used_bytes, 0U);
  EXPECT_EQ(result.value().used_percent, 0);
}

TEST(DeviceMetricsParser, MeminfoRejectsMissingValues) {
  const auto failed = domain::parse_meminfo("MemFree: 100 kB\n");
  ASSERT_FALSE(failed.ok());
  EXPECT_EQ(failed.error().code, core::ErrorCode::ParseError);

  const auto no_available = domain::parse_meminfo("MemTotal: 100 kB\n");
  ASSERT_FALSE(no_available.ok());
  EXPECT_EQ(no_available.error().code, core::ErrorCode::ParseError);
}

TEST(DeviceMetricsParser, BatteryParsesLevelScaleAndTemperature) {
  const auto result = domain::parse_battery_dumpsys(
      read_fixture("device_metrics_battery.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().percent, 76);
  ASSERT_TRUE(result.value().temperature_c.has_value());
  EXPECT_NEAR(*result.value().temperature_c, 33.9, 1e-9);
}

TEST(DeviceMetricsParser, BatteryDefaultsScaleAndAllowsMissingTemperature) {
  const auto result = domain::parse_battery_dumpsys(
      "Current Battery Service state:\n"
      "  level: 42\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().percent, 42);
  EXPECT_FALSE(result.value().temperature_c.has_value());
}

TEST(DeviceMetricsParser, BatteryRejectsMissingOrMalformedLevel) {
  const auto missing = domain::parse_battery_dumpsys("scale: 100\n");
  ASSERT_FALSE(missing.ok());
  EXPECT_EQ(missing.error().code, core::ErrorCode::ParseError);

  const auto malformed = domain::parse_battery_dumpsys("level: full\nscale: 100\n");
  ASSERT_FALSE(malformed.ok());
  EXPECT_EQ(malformed.error().code, core::ErrorCode::ParseError);
}

TEST(DeviceMetricsParser, CpuParsesFixture) {
  const auto result = domain::parse_cpu_frequencies(read_fixture("device_metrics_cpu.txt"));
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().size(), 8U);
  EXPECT_EQ(result.value()[0].core, 0);
  EXPECT_EQ(result.value()[0].current_mhz, 595);
  EXPECT_EQ(result.value()[0].max_mhz, 2016);
  EXPECT_EQ(result.value()[0].percent, 30);
  EXPECT_EQ(result.value()[1].current_mhz, 2016);
  EXPECT_EQ(result.value()[1].percent, 100);
  EXPECT_EQ(result.value()[3].current_mhz, 2011);
  EXPECT_EQ(result.value()[3].percent, 100);
  EXPECT_EQ(result.value()[7].current_mhz, 633);
  EXPECT_EQ(result.value()[7].percent, 31);
}

TEST(DeviceMetricsParser, CpuSortsAndFallsBackToCurrentMax) {
  const auto result = domain::parse_cpu_frequencies(
      "4 1500000 0\n"
      "0 3000000 2000000\n");
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().size(), 2U);
  EXPECT_EQ(result.value()[0].core, 0);
  EXPECT_EQ(result.value()[0].current_mhz, 3000);
  EXPECT_EQ(result.value()[0].max_mhz, 2000);
  EXPECT_EQ(result.value()[0].percent, 100);
  EXPECT_EQ(result.value()[1].core, 4);
  EXPECT_EQ(result.value()[1].max_mhz, 1500);
  EXPECT_EQ(result.value()[1].percent, 100);
}

TEST(DeviceMetricsParser, CpuRejectsMalformedDuplicateAndEmptyOutput) {
  const auto malformed = domain::parse_cpu_frequencies("0 100000\n");
  ASSERT_FALSE(malformed.ok());
  EXPECT_EQ(malformed.error().code, core::ErrorCode::ParseError);

  const auto duplicate = domain::parse_cpu_frequencies(
      "0 1000000 2000000\n"
      "0 1500000 2000000\n");
  ASSERT_FALSE(duplicate.ok());
  EXPECT_EQ(duplicate.error().code, core::ErrorCode::ParseError);
  EXPECT_NE(duplicate.error().message.find("duplicate CPU core"), std::string::npos);

  const auto empty = domain::parse_cpu_frequencies("");
  ASSERT_FALSE(empty.ok());
  EXPECT_EQ(empty.error().code, core::ErrorCode::ParseError);
}
