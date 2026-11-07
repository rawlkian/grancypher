// L3 环境报告：网卡速率的显示格式。
//
// 枚举本身要 Windows + IP Helper，只能在真实程序里跑；这里固定的是旧版
// Get-NetAdapter 的 LinkSpeed 文本（1 Gbps / 2.5 Gbps / 100 Mbps），
// 避免报告里出现 1000000000 bps 这种没人愿意读的数字。

#include "grancypher/host/network_config_win.h"

#include <cstdint>
#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

TEST(NetworkConfigTest, FormatsCommonLinkSpeeds) {
  EXPECT_EQ("100 Mbps", FormatLinkSpeed(100ull * 1000 * 1000));
  EXPECT_EQ("1 Gbps", FormatLinkSpeed(1000ull * 1000 * 1000));
  EXPECT_EQ("2.5 Gbps", FormatLinkSpeed(2500ull * 1000 * 1000));
  EXPECT_EQ("10 Gbps", FormatLinkSpeed(10ull * 1000 * 1000 * 1000));
}

TEST(NetworkConfigTest, KeepsFractionalMegabits) {
  EXPECT_EQ("866.7 Mbps", FormatLinkSpeed(866700000));
  EXPECT_EQ("54 Mbps", FormatLinkSpeed(54000000));
}

TEST(NetworkConfigTest, RoundsToThreeDecimals) {
  // 4.294967295 Gbps 是 32 位全 1 的理论上限，Linux 虚拟机里会见到。
  EXPECT_EQ("4.295 Gbps", FormatLinkSpeed(4294967295));
}

TEST(NetworkConfigTest, FallsBackToSmallerUnits) {
  EXPECT_EQ("1.5 Kbps", FormatLinkSpeed(1500));
  EXPECT_EQ("1 bps", FormatLinkSpeed(1));
}

TEST(NetworkConfigTest, ZeroIsUnknownNotZeroGbps) {
  EXPECT_EQ("未知", FormatLinkSpeed(0));
}

}  // namespace
}  // namespace grancypher
