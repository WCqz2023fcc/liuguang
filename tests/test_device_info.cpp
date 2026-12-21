#include <gtest/gtest.h>

#include <optional>
#include <string>

#include "core/error.h"
#include "domain/device_info.h"
#include "test_util.h"

using namespace ft;

TEST(DeviceInfoParser, ParsesRealAliothGetprop) {
  const auto parsed = domain::parse_getprop(
      read_fixture("device_info_getprop_alioth.txt"));
  ASSERT_TRUE(parsed.ok()) << parsed.error().message;
  const auto& properties = parsed.value();
  EXPECT_EQ(properties.at("ro.product.brand"), "Redmi");
  EXPECT_EQ(properties.at("ro.product.manufacturer"), "Xiaomi");
  EXPECT_EQ(properties.at("ro.product.marketname"), "Redmi K40");
  EXPECT_EQ(properties.at("ro.product.model"), "M2012K11AC");
  EXPECT_EQ(properties.at("ro.product.device"), "alioth");
  EXPECT_EQ(properties.at("ro.build.version.release"), "13");
  EXPECT_EQ(properties.at("ro.build.version.incremental"), "V816.0.10.0.TKHCNXM");
  EXPECT_EQ(properties.at("ro.build.date"),
            "Wed Oct 29 11:14:48 UTC 2025");
  EXPECT_EQ(properties.at("ro.soc.model"), "SM8250");
  EXPECT_EQ(properties.at("ro.product.cpu.abi"), "arm64-v8a");
  EXPECT_EQ(properties.at("ro.boot.slot_suffix"), "_b");
  EXPECT_EQ(properties.at("ro.boot.flash.locked"), "0");
  EXPECT_EQ(properties.at("ro.secureboot.lockstate"), "unlocked");
  EXPECT_EQ(properties.at("ro.boot.verifiedbootstate"), "orange");
  EXPECT_EQ(properties.at("ro.bootloader"), "unknown");
}

TEST(DeviceInfoParser, IgnoresMultiLineAndMalformedGetpropLines) {
  const auto parsed = domain::parse_getprop(
      "[a]: [1]\n"
      "[multi]: [first line\n"
      "second line]\n"
      "not a property\n"
      "[empty]: []\n"
      "[b]: [value with ] bracket]\n");
  ASSERT_TRUE(parsed.ok()) << parsed.error().message;
  const auto& properties = parsed.value();
  EXPECT_EQ(properties.at("a"), "1");
  EXPECT_EQ(properties.at("empty"), "");
  EXPECT_EQ(properties.at("b"), "value with ] bracket");
  EXPECT_EQ(properties.find("multi"), properties.end());
}

TEST(DeviceInfoParser, RejectsGetpropWithoutProperties) {
  const auto parsed = domain::parse_getprop("not getprop output\n");
  ASSERT_FALSE(parsed.ok());
  EXPECT_EQ(parsed.error().code, core::ErrorCode::ParseError);
  EXPECT_NE(parsed.error().message.find("getprop"), std::string::npos);
}

TEST(DeviceInfoParser, ParsesRealWmSize) {
  const auto parsed =
      domain::parse_wm_size(read_fixture("device_info_wm_size_alioth.txt"));
  ASSERT_TRUE(parsed.ok()) << parsed.error().message;
  EXPECT_EQ(parsed.value().width, 1080);
  EXPECT_EQ(parsed.value().height, 2400);
}

TEST(DeviceInfoParser, PrefersWmSizeOverride) {
  const auto parsed = domain::parse_wm_size(
      "Physical size: 1080x2400\n"
      "Override size: 720x1600\n");
  ASSERT_TRUE(parsed.ok()) << parsed.error().message;
  EXPECT_EQ(parsed.value().width, 720);
  EXPECT_EQ(parsed.value().height, 1600);
}

TEST(DeviceInfoParser, RejectsMalformedWmSize) {
  const auto missing = domain::parse_wm_size("Physical size: unknown\n");
  ASSERT_FALSE(missing.ok());
  EXPECT_EQ(missing.error().code, core::ErrorCode::ParseError);

  const auto empty = domain::parse_wm_size("Density: 440\n");
  ASSERT_FALSE(empty.ok());
  EXPECT_EQ(empty.error().code, core::ErrorCode::ParseError);
}

TEST(DeviceInfoParser, BuildsRealAliothDeviceInfo) {
  const auto parsed_properties = domain::parse_getprop(
      read_fixture("device_info_getprop_alioth.txt"));
  ASSERT_TRUE(parsed_properties.ok()) << parsed_properties.error().message;
  const auto parsed_size =
      domain::parse_wm_size(read_fixture("device_info_wm_size_alioth.txt"));
  ASSERT_TRUE(parsed_size.ok()) << parsed_size.error().message;
  const std::string uname = read_fixture("device_info_uname_alioth.txt");
  const std::string enforce = read_fixture("device_info_getenforce_alioth.txt");

  const domain::DeviceInfo info = domain::build_device_info(
      parsed_properties.value(), parsed_size.value(), uname, enforce);
  EXPECT_EQ(info.brand, "Redmi");
  EXPECT_EQ(info.android_version, "13");
  EXPECT_EQ(info.cpu_model, "SM8250");
  EXPECT_EQ(info.cpu_arch, "arm64-v8a");
  ASSERT_TRUE(info.resolution.has_value());
  EXPECT_EQ(info.resolution->width, 1080);
  EXPECT_EQ(info.resolution->height, 2400);
  ASSERT_TRUE(info.unlocked.has_value());
  EXPECT_TRUE(*info.unlocked);
  EXPECT_EQ(info.current_slot, "b");
  EXPECT_EQ(info.kernel_version, "4.19.157-perf-g92c089fc2d37");
  EXPECT_EQ(info.model, "M2012K11AC");
  EXPECT_EQ(info.codename, "alioth");
  EXPECT_EQ(info.build, "V816.0.10.0.TKHCNXM");
  EXPECT_EQ(info.build_date, "2025-10-29 11:14:48 UTC");
  EXPECT_EQ(info.selinux, "Enforcing");
  EXPECT_EQ(info.bootloader, "unlocked");
}

TEST(DeviceInfoParser, BuildsFallbacksWhenPropertiesAreMissing) {
  const domain::DeviceProperties properties = {
      {"ro.product.manufacturer", "Example"},
      {"ro.board.platform", "platform-x"},
      {"ro.boot.verifiedbootstate", "green"},
      {"ro.boot.slot", "b"},
      {"ro.product.marketname", "Market Model"},
      {"ro.product.name", "codename-from-name"},
      {"ro.build.display.id", "BUILD-DISPLAY"},
      {"ro.build.date", "not a ctime value"},
  };
  const domain::DeviceInfo info =
      domain::build_device_info(properties, std::nullopt, "   ", "");
  EXPECT_EQ(info.brand, "Example");
  EXPECT_EQ(info.cpu_model, "platform-x");
  EXPECT_FALSE(info.resolution.has_value());
  ASSERT_TRUE(info.unlocked.has_value());
  EXPECT_FALSE(*info.unlocked);
  EXPECT_EQ(info.current_slot, "b");
  EXPECT_EQ(info.model, "Market Model");
  EXPECT_EQ(info.codename, "codename-from-name");
  EXPECT_EQ(info.build, "BUILD-DISPLAY");
  EXPECT_EQ(info.build_date, "not a ctime value");
  EXPECT_TRUE(info.selinux.empty());
}

TEST(DeviceInfoParser, DerivesLockStateFromFallbacks) {
  domain::DeviceProperties properties = {{"ro.boot.verifiedbootstate", "orange"}};
  EXPECT_TRUE(domain::build_device_info(properties, std::nullopt, "", "").unlocked.value());

  properties = {{"ro.secureboot.lockstate", "unlocked"}};
  EXPECT_TRUE(domain::build_device_info(properties, std::nullopt, "", "").unlocked.value());

  properties = {{"ro.boot.flash.locked", "1"}};
  EXPECT_FALSE(domain::build_device_info(properties, std::nullopt, "", "").unlocked.value());

  properties = {};
  EXPECT_FALSE(
      domain::build_device_info(properties, std::nullopt, "", "").unlocked.has_value());
}
