#include "grancypher/host/host_log.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {
// Isolate the log files from the developer's application logs, both the
// working-directory host log and the per-profile Logs/ directory.
class LogDirectory {
 public:
  LogDirectory()
      : previous_(std::filesystem::current_path()),
        runtime_(RuntimeLogEnabled()),
        debug_(DebugLogEnabled()),
        profile_(g_host_profile_directory),
        log_directory_(g_host_log_directory) {
    path_ = std::filesystem::temp_directory_path() /
        ("grancypher_log_test_" + std::to_string(std::random_device{}()));
    profile_path_ = path_ / "profile";
    std::filesystem::create_directories(profile_path_);
    std::filesystem::current_path(path_);
  }
  ~LogDirectory() {
    g_debug_log_enabled.store(debug_);
    SetRuntimeLogEnabled(runtime_);
    g_host_profile_directory = profile_;
    g_host_log_directory = log_directory_;
    std::filesystem::current_path(previous_);
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }

  void Configure(bool runtime_enabled) {
    ConfigureHostLog(profile_path_.wstring(), runtime_enabled);
  }
  std::filesystem::path profile() const { return profile_path_; }
  std::filesystem::path debug_log() const {
    return profile_path_ / "Logs" / "debug.log";
  }
  std::filesystem::path marker() const {
    return profile_path_ / "debug.enabled";
  }
  std::filesystem::path runtime_log() const {
    const auto directory = profile_path_ / "Logs";
    std::error_code error;
    if (!std::filesystem::exists(directory, error)) {
      return {};
    }
    for (const auto& entry :
         std::filesystem::directory_iterator(directory, error)) {
      const std::string name = entry.path().filename().string();
      if (name.rfind("app-", 0) == 0 && entry.path().extension() == ".log") {
        return entry.path();
      }
    }
    return {};
  }
  std::string ReadHost() const { return Read(path_ / "grancypher_host.log"); }
  std::string ReadDebug() const { return Read(debug_log()); }
  std::string ReadRuntime() const { return Read(runtime_log()); }

 private:
  static std::string Read(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
  }

  std::filesystem::path previous_, path_, profile_path_;
  bool runtime_, debug_;
  std::wstring profile_, log_directory_;
};

TEST(HostLogTest, DisabledLoggingCreatesNoFiles) {
  LogDirectory directory;
  directory.Configure(false);
  SetRuntimeLogEnabled(false);
  LogCdp("hidden-cdp");
  LogPage("hidden-page");
  LogCef("engine-error");
  const auto text = directory.ReadHost();
  EXPECT_EQ(std::string::npos, text.find("hidden-"));
  EXPECT_TRUE(text.empty());
  EXPECT_FALSE(std::filesystem::exists("grancypher_host.log"));
  // Without runtime logs or Debug mode nothing may appear in the profile.
  EXPECT_TRUE(directory.ReadRuntime().empty());
  EXPECT_TRUE(directory.ReadDebug().empty());
}

TEST(HostLogTest, DisabledLoggingDoesNotEvaluateMessages) {
  LogDirectory directory;
  directory.Configure(false);
  int evaluated = 0;
  const auto message = [&] { ++evaluated; return std::string("message"); };
  LogApp(message());
  LogCef(message());
  LogWin(message());
  LogPage(message());
  LogCdp(message());
  EXPECT_EQ(0, evaluated);
  SetRuntimeLogEnabled(true);
  LogApp(message());
  EXPECT_EQ(1, evaluated);
  EXPECT_NE(std::string::npos, directory.ReadHost().find("message"));
}

TEST(HostLogTest, ToggleTakesEffectWithoutRestart) {
  LogDirectory directory;
  directory.Configure(false);
  SetRuntimeLogEnabled(true);
  LogCdp("visible-cdp");
  LogPage("visible-page");
  SetRuntimeLogEnabled(false);
  LogPage("hidden-page");
  const auto host = directory.ReadHost();
  EXPECT_NE(std::string::npos, host.find("visible-cdp"));
  EXPECT_NE(std::string::npos, host.find("visible-page"));
  EXPECT_EQ(std::string::npos, host.find("hidden-page"));

  const auto runtime = directory.ReadRuntime();
  EXPECT_FALSE(runtime.empty());
  EXPECT_NE(std::string::npos, runtime.find("visible-cdp"));
  EXPECT_EQ(std::string::npos, runtime.find("hidden-page"));
  // app-*.log lines start with an ISO 8601 local timestamp.
  EXPECT_EQ('2', runtime.front());
}

TEST(HostLogTest, DebugModeCreatesMarkerAndWritesDebugLog) {
  LogDirectory directory;
  directory.Configure(false);
  EXPECT_FALSE(DebugLogEnabled());
  EXPECT_TRUE(SetDebugLogEnabled(true));
  EXPECT_TRUE(DebugLogEnabled());
  EXPECT_TRUE(std::filesystem::exists(directory.marker()));

  LogPage("script-error");
  const auto debug = directory.ReadDebug();
  EXPECT_NE(std::string::npos, debug.find("Debug logging enabled."));
  EXPECT_NE(std::string::npos, debug.find("[PID "));
  EXPECT_NE(std::string::npos, debug.find("script-error"));
  // Debug mode alone must not create the runtime log.
  EXPECT_TRUE(directory.ReadRuntime().empty());

  EXPECT_TRUE(SetDebugLogEnabled(false));
  EXPECT_FALSE(DebugLogEnabled());
  EXPECT_FALSE(std::filesystem::exists(directory.marker()));
  const auto after = directory.ReadDebug();
  EXPECT_NE(std::string::npos, after.find("Debug logging disabled by user."));
  LogPage("after-disable");
  EXPECT_EQ(std::string::npos, directory.ReadDebug().find("after-disable"));
}

TEST(HostLogTest, DebugMarkerSurvivesRestart) {
  LogDirectory directory;
  directory.Configure(false);
  ASSERT_TRUE(SetDebugLogEnabled(true));
  LogApp("before-restart");

  // Simulate a restart: re-read the marker from disk, runtime logs still off.
  directory.Configure(false);
  EXPECT_TRUE(DebugLogEnabled());
  LogApp("after-restart");
  const auto debug = directory.ReadDebug();
  EXPECT_NE(std::string::npos, debug.find("before-restart"));
  EXPECT_NE(std::string::npos, debug.find("after-restart"));
}

TEST(HostLogTest, RuntimeLogIsDatedAndGated) {
  LogDirectory directory;
  directory.Configure(false);
  LogApp("not-recorded");
  EXPECT_TRUE(directory.runtime_log().empty());

  SetRuntimeLogEnabled(true);
  LogApp("recorded");
  const auto runtime = directory.ReadRuntime();
  EXPECT_FALSE(runtime.empty());
  EXPECT_NE(std::string::npos, runtime.find("recorded"));
  EXPECT_EQ(std::string::npos, runtime.find("not-recorded"));
  const std::string name = directory.runtime_log().filename().string();
  EXPECT_EQ(8u, name.size() - std::string("app-.log").size());
}
}  // namespace
}  // namespace grancypher
