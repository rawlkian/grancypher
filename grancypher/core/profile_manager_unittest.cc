// Copyright 2026 Grancypher. All rights reserved.
//
// profile_manager 单测。
//
// 重点不是覆盖率，而是把「磁盘契约」钉住：
//   * 旧版目录布局能不能被认出来
//   * location.json 的字段名、null、枚举数字格式
//   * startup-profile.json 与 --profile 的解析优先级
// 这三样一旦漂移，用户升级后账户列表就空了。

#include "grancypher/core/profile_manager.h"

#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif

namespace grancypher {
namespace {

class ProfileManagerTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    data_directory_ = temp_dir_.GetPath().Append(FILE_PATH_LITERAL("data"));
    program_directory_ =
        temp_dir_.GetPath().Append(FILE_PATH_LITERAL("program"));
    ASSERT_TRUE(base::CreateDirectory(data_directory_));
    ASSERT_TRUE(base::CreateDirectory(program_directory_));
  }

  ProfileManager MakeManager() const {
    return ProfileManager(data_directory_, program_directory_);
  }

  base::FilePath Path(const std::string& relative) const {
    return data_directory_.AppendASCII(relative);
  }

  std::string ReadFile(const base::FilePath& path) const {
    std::string contents;
    EXPECT_TRUE(base::ReadFileToString(path, &contents));
    return contents;
  }

  base::ScopedTempDir temp_dir_;
  base::FilePath data_directory_;
  base::FilePath program_directory_;
};

// ---------------------------------------------------------------------------
// 名称校验
// ---------------------------------------------------------------------------

TEST_F(ProfileManagerTest, IsValidNameAcceptsLegacyCharacters) {
  EXPECT_TRUE(ProfileManager::IsValidName("Default"));
  EXPECT_TRUE(ProfileManager::IsValidName("Account_0123456789abcdef"));
  EXPECT_TRUE(ProfileManager::IsValidName("工作号"));
  EXPECT_TRUE(ProfileManager::IsValidName("my-profile_2"));
  // 48 个字符是上限，49 个就不行。
  EXPECT_TRUE(ProfileManager::IsValidName(std::string(48, 'a')));
  EXPECT_FALSE(ProfileManager::IsValidName(std::string(49, 'a')));
}

TEST_F(ProfileManagerTest, IsValidNameRejectsUnsafeNames) {
  EXPECT_FALSE(ProfileManager::IsValidName(""));
  EXPECT_FALSE(ProfileManager::IsValidName("has space"));
  EXPECT_FALSE(ProfileManager::IsValidName("dot.name"));
  EXPECT_FALSE(ProfileManager::IsValidName("slash/name"));
  EXPECT_FALSE(ProfileManager::IsValidName("back\\slash"));
  // Windows 保留设备名（大小写不敏感）。
  EXPECT_FALSE(ProfileManager::IsValidName("CON"));
  EXPECT_FALSE(ProfileManager::IsValidName("nul"));
  EXPECT_FALSE(ProfileManager::IsValidName("LPT9"));
}

TEST_F(ProfileManagerTest, IsValidDisplayNameAllowsSpaces) {
  std::string normalized;
  EXPECT_TRUE(ProfileManager::IsValidDisplayName("  主号  ", &normalized));
  EXPECT_EQ("主号", normalized);
  EXPECT_TRUE(ProfileManager::IsValidDisplayName("My Main Account", &normalized));
  EXPECT_FALSE(ProfileManager::IsValidDisplayName("   ", &normalized));
  EXPECT_FALSE(ProfileManager::IsValidDisplayName(std::string(49, 'a'),
                                                  &normalized));
}

// ---------------------------------------------------------------------------
// 枚举与路径
// ---------------------------------------------------------------------------

TEST_F(ProfileManagerTest, ListAlwaysContainsDefaultFirst) {
  ProfileManager manager = MakeManager();
  const std::vector<std::string> profiles = manager.List();
  ASSERT_EQ(1u, profiles.size());
  EXPECT_EQ(ProfileManager::kDefaultProfile, profiles[0]);
}

TEST_F(ProfileManagerTest, DisplayOrderPersistsAcrossMovesAndProfileChanges) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const std::vector<std::string> initial{"Default", "Work"};
  EXPECT_EQ(initial, manager.ListInDisplayOrder());
  ASSERT_TRUE(manager.MoveInDisplayOrder("Work", true, &error)) << error;
  const std::vector<std::string> work_first{"Work", "Default"};
  EXPECT_EQ(work_first, MakeManager().ListInDisplayOrder());
  EXPECT_EQ(initial, MakeManager().List());

  ASSERT_TRUE(manager.MoveInDisplayOrder("Work", false, &error)) << error;
  EXPECT_EQ(initial, MakeManager().ListInDisplayOrder());
  ASSERT_TRUE(manager.Create("Alpha", AppLanguage::kEnglish, &error)) << error;
  const std::vector<std::string> added{"Default", "Work", "Alpha"};
  EXPECT_EQ(added, MakeManager().ListInDisplayOrder());
  ASSERT_TRUE(manager.Delete("Work", /*delete_cache=*/false, &error)) << error;
  const std::vector<std::string> removed{"Default", "Alpha"};
  EXPECT_EQ(removed, MakeManager().ListInDisplayOrder());
}

TEST_F(ProfileManagerTest, CreateWritesLegacyCompatibleLayout) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;

  const base::FilePath directory = manager.ProfileDirectory("Work");
  EXPECT_TRUE(base::PathExists(directory.AppendASCII("settings.json")));
  EXPECT_TRUE(base::PathExists(directory.AppendASCII("bookmarks.json")));

  const std::vector<std::string> profiles = manager.List();
  ASSERT_EQ(2u, profiles.size());
  EXPECT_EQ(ProfileManager::kDefaultProfile, profiles[0]);
  EXPECT_EQ("Work", profiles[1]);
  // 大小写不敏感地归一到已有身份。
  EXPECT_EQ("Work", manager.ProfileDirectory("work").BaseName().AsUTF8Unsafe());
}

TEST_F(ProfileManagerTest, CreateRejectsDuplicateName) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  EXPECT_FALSE(manager.Create("work", AppLanguage::kEnglish, &error));
  EXPECT_FALSE(error.empty());
}

TEST_F(ProfileManagerTest, CreateNamedProfileUsesGeneratedIdentity) {
  ProfileManager manager = MakeManager();
  std::string error;
  const std::optional<std::string> identity = manager.CreateNamedProfile(
      "主号", AppLanguage::kSimplifiedChinese, &error);
  ASSERT_TRUE(identity.has_value()) << error;

  // 身份形如 Account_<32 位十六进制>，与目录名解耦。
  EXPECT_EQ(0u, identity->rfind("Account_", 0));
  EXPECT_EQ(40u, identity->size());
  EXPECT_TRUE(base::PathExists(
      manager.ProfileDirectory(*identity).AppendASCII("settings.json")));
  EXPECT_EQ(std::optional<std::string>("主号"),
            manager.DisplayName(*identity));

  // 同一个显示名不能再建一个。
  EXPECT_FALSE(manager.CreateNamedProfile("主号", AppLanguage::kEnglish, &error)
                   .has_value());
}

TEST_F(ProfileManagerTest, ListPicksUpRelocatedDirectory) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;

  // 模拟用户把目录搬到别处：目录名不再是身份名，靠 location.json 认领。
  const base::FilePath relocated =
      temp_dir_.GetPath().AppendASCII("elsewhere");
  ASSERT_TRUE(base::CreateDirectory(relocated));
  ASSERT_TRUE(base::CopyFile(
      manager.ProfileDirectory("Work").AppendASCII("settings.json"),
      relocated.AppendASCII("settings.json")));
  ASSERT_TRUE(base::DeleteFile(
      manager.ProfileDirectory("Work").AppendASCII("settings.json")));

  ProfileLocation location;
  location.directory = relocated.AsUTF8Unsafe();
  ASSERT_TRUE(manager.WriteLocation("Work", location));

  const std::vector<std::string> profiles = manager.List();
  ASSERT_EQ(2u, profiles.size());
  EXPECT_EQ("Work", profiles[1]);
  EXPECT_EQ(relocated, manager.ProfileDirectory("Work"));
}

// ---------------------------------------------------------------------------
// 位置注册表格式
// ---------------------------------------------------------------------------

TEST_F(ProfileManagerTest, LocationJsonMatchesLegacyShape) {
  ProfileManager manager = MakeManager();
  ProfileLocation location;
  location.display_name = "主号";
  location.pending_mode = ProfileRelocationMode::kExisting;
  location.cookies_co_located = true;
  ASSERT_TRUE(manager.WriteLocation("Work", location));

  const std::string json =
      ReadFile(manager.LocationPath("Work"));
  // 七个键全写、null 也写 null。
  EXPECT_TRUE(std::string_view(json).find("\"Directory\": null") !=
              std::string_view::npos);
  EXPECT_TRUE(std::string_view(json).find("\"PendingDirectory\": null") !=
              std::string_view::npos);
  // 枚举写数字（旧版这个序列化器没挂 JsonStringEnumConverter）。
  EXPECT_TRUE(std::string_view(json).find("\"PendingMode\": 2") !=
              std::string_view::npos);
  EXPECT_TRUE(std::string_view(json).find("\"CookiesCoLocated\": true") !=
              std::string_view::npos);

  const ProfileLocation read_back = manager.ReadLocation("Work");
  EXPECT_EQ(std::optional<std::string>("主号"), read_back.display_name);
  EXPECT_EQ(ProfileRelocationMode::kExisting, read_back.pending_mode);
  EXPECT_TRUE(read_back.cookies_co_located);
  EXPECT_FALSE(read_back.directory.has_value());
}

TEST_F(ProfileManagerTest, LocationJsonToleratesStringEnum) {
  ProfileManager manager = MakeManager();
  const base::FilePath path = manager.LocationPath("Work");
  ASSERT_TRUE(base::CreateDirectory(path.DirName()));
  ASSERT_TRUE(base::WriteFile(path, R"({"PendingMode":"New"})"));
  EXPECT_EQ(ProfileRelocationMode::kNew,
            manager.ReadLocation("Work").pending_mode);
}

// ---------------------------------------------------------------------------
// 启动配置
// ---------------------------------------------------------------------------

TEST_F(ProfileManagerTest, StartupProfileDefaultsToDefault) {
  ProfileManager manager = MakeManager();
  EXPECT_EQ(ProfileManager::kDefaultProfile, manager.StartupProfileName());
  EXPECT_EQ(ProfileManager::kDefaultProfile,
            manager.ResolveStartupProfile({"grancypher.exe"}, nullptr));
}

TEST_F(ProfileManagerTest, SetStartupProfilePersists) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  ASSERT_TRUE(manager.SetStartupProfile("Work", &error)) << error;

  EXPECT_EQ("Work", manager.StartupProfileName());
  // 新的实例（模拟下次启动）读到的还是 Work。
  ProfileManager reopened = MakeManager();
  EXPECT_EQ("Work", reopened.StartupProfileName());
}

TEST_F(ProfileManagerTest, SetStartupProfileRejectsUnknownProfile) {
  ProfileManager manager = MakeManager();
  std::string error;
  EXPECT_FALSE(manager.SetStartupProfile("Nope", &error));
  EXPECT_FALSE(error.empty());
}

TEST_F(ProfileManagerTest, StartupProfileFallsBackWhenFileIsDamaged) {
  ProfileManager manager = MakeManager();
  ASSERT_TRUE(base::WriteFile(
      data_directory_.AppendASCII("startup-profile.json"), "{ not json"));
  EXPECT_EQ(ProfileManager::kDefaultProfile, manager.StartupProfileName());
}

TEST_F(ProfileManagerTest, ProfileArgumentOverridesStartupFile) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  ASSERT_TRUE(manager.SetStartupProfile("Work", &error)) << error;

  EXPECT_EQ("Work",
            manager.ResolveStartupProfile({"exe", "--profile", "Work"}, nullptr));
  // 旧版对「不认识的名字」不报错：它被当成一个尚未创建的配置名原样返回。
  EXPECT_EQ("brand-new", manager.ResolveStartupProfile(
                             {"exe", "--profile", "brand-new"}, &error));
  EXPECT_TRUE(error.empty());
  // 只有名字本身非法（这里是空串）才回落到 startup-profile.json 并带回错误。
  EXPECT_EQ("Work", manager.ResolveStartupProfile({"exe", "--profile", ""},
                                                  &error));
  EXPECT_FALSE(error.empty());
}

TEST_F(ProfileManagerTest, ProfileArgumentAcceptsDisplayName) {
  ProfileManager manager = MakeManager();
  std::string error;
  const std::optional<std::string> identity =
      manager.CreateNamedProfile("主号", AppLanguage::kSimplifiedChinese, &error);
  ASSERT_TRUE(identity.has_value()) << error;

  EXPECT_EQ(*identity,
            manager.ResolveProfileArgument("主号", &error)) << error;
  // 固定标识任何时候都能用。
  EXPECT_EQ(*identity, manager.ResolveProfileArgument(*identity, &error));
  // 四种语言的「默认配置」都指向 Default。
  EXPECT_EQ(ProfileManager::kDefaultProfile,
            manager.ResolveProfileArgument("默认配置", &error));
  EXPECT_EQ(ProfileManager::kDefaultProfile,
            manager.ResolveProfileArgument("Default profile", &error));
}

TEST_F(ProfileManagerTest, DuplicateDisplayNameIsRejected) {
  ProfileManager manager = MakeManager();
  std::string error;
  const std::optional<std::string> first =
      manager.CreateNamedProfile("主号", AppLanguage::kEnglish, &error);
  ASSERT_TRUE(first.has_value()) << error;
  const std::optional<std::string> second =
      manager.CreateNamedProfile("副号", AppLanguage::kEnglish, &error);
  ASSERT_TRUE(second.has_value()) << error;

  // 改成一个已存在的显示名要拒绝。
  EXPECT_FALSE(manager.Rename(*second, "主号", &error));
  EXPECT_FALSE(error.empty());
  // 改成自己的名字（不变化）要允许。
  EXPECT_TRUE(manager.Rename(*second, "副号", &error)) << error;
}

// ---------------------------------------------------------------------------
// 旧版迁移
// ---------------------------------------------------------------------------

TEST_F(ProfileManagerTest, MigrateLegacySettingsFile) {
  // 旧版布局：配置直接躺在安装目录里。
  ASSERT_TRUE(base::WriteFile(
      program_directory_.AppendASCII("settings.json"),
      R"({"Language":"English","WindowWidth":900})"));

  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.MigrateLegacyProfile(ProfileManager::kDefaultProfile,
                                           &error))
      << error;

  const base::FilePath target =
      manager.ProfileDirectory(ProfileManager::kDefaultProfile)
          .AppendASCII("settings.json");
  EXPECT_TRUE(base::PathExists(target));
  // 旧文件删掉，避免下次启动又迁移一遍。
  EXPECT_FALSE(base::PathExists(program_directory_.AppendASCII("settings.json")));

  // 内容原样保留，并补上 Cookies 目录（旧版此时是空的）。
  const std::string migrated = ReadFile(target);
  EXPECT_TRUE(std::string_view(migrated).find("\"WindowWidth\": 900") !=
              std::string_view::npos);
  EXPECT_TRUE(std::string_view(migrated).find("\"CookiesDirectory\"") !=
              std::string_view::npos);
}

TEST_F(ProfileManagerTest, MigrateIsIdempotent) {
  ASSERT_TRUE(base::WriteFile(
      program_directory_.AppendASCII("settings.Work.json"),
      R"({"Language":"Japanese"})"));

  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.MigrateLegacyProfile("Work", &error)) << error;
  // 第二次调用应该什么都不做（目标已存在）。
  ASSERT_TRUE(manager.MigrateLegacyProfile("Work", &error)) << error;

  const std::string migrated =
      ReadFile(manager.ProfileDirectory("Work").AppendASCII("settings.json"));
  EXPECT_TRUE(std::string_view(migrated).find("\"Japanese\"") !=
              std::string_view::npos);
}

TEST_F(ProfileManagerTest, ListSeesUnmigratedLegacyProfiles) {
  ASSERT_TRUE(base::WriteFile(
      program_directory_.AppendASCII("settings.Old.json"),
      R"({"Language":"English"})"));
  ProfileManager manager = MakeManager();
  const std::vector<std::string> profiles = manager.List();
  ASSERT_EQ(2u, profiles.size());
  EXPECT_EQ("Old", profiles[1]);
  // 还没迁移时，读的仍然是旧位置。
  EXPECT_EQ(program_directory_.AppendASCII("settings.Old.json"),
            manager.SettingsPath("Old"));
}

// ---------------------------------------------------------------------------
// 租约
// ---------------------------------------------------------------------------

TEST_F(ProfileManagerTest, SharedLeasesDoNotBlockEachOther) {
  ProfileManager manager = MakeManager();
  std::string error;
  std::unique_ptr<ProfileLease> first =
      manager.AcquireLease("Default", /*exclusive=*/false, &error);
  ASSERT_TRUE(first) << error;
  std::unique_ptr<ProfileLease> second =
      manager.AcquireLease("Default", /*exclusive=*/false, &error);
  EXPECT_TRUE(second) << error;
}

#if BUILDFLAG(IS_WIN)
// Windows 的 LockFile 锁在句柄上，同进程内再锁同一区间也会失败，
// 所以能在这里测出「有实例在跑就不能独占」。POSIX 的 fcntl 锁是
// 进程级的，同进程重复加锁会成功，这条只能在跨进程下验证。
TEST_F(ProfileManagerTest, ExclusiveLeaseBlocksWhileSharedHeld) {
  ProfileManager manager = MakeManager();
  std::string error;
  std::unique_ptr<ProfileLease> shared =
      manager.AcquireLease("Default", /*exclusive=*/false, &error);
  ASSERT_TRUE(shared) << error;
  EXPECT_TRUE(manager.IsInUse("Default"));
  EXPECT_FALSE(manager.AcquireLease("Default", /*exclusive=*/true, &error));
}

TEST_F(ProfileManagerTest, ExclusiveLeaseIsReusableAfterRelease) {
  ProfileManager manager = MakeManager();
  std::string error;
  {
    std::unique_ptr<ProfileLease> lease =
        manager.AcquireLease("Default", /*exclusive=*/true, &error);
    ASSERT_TRUE(lease) << error;
  }
  EXPECT_FALSE(manager.IsInUse("Default"));
  std::unique_ptr<ProfileLease> again =
      manager.AcquireLease("Default", /*exclusive=*/true, &error);
  EXPECT_TRUE(again) << error;
}
#endif  // BUILDFLAG(IS_WIN)

// ---------------------------------------------------------------------------
// 目录迁移（E5）
// ---------------------------------------------------------------------------

TEST_F(ProfileManagerTest, ScheduleRelocationOnlyWritesPendingState) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("relocated");

  ASSERT_TRUE(manager.ScheduleRelocation("Work", target,
                                         ProfileRelocationMode::kMove, &error))
      << error;
  EXPECT_EQ(std::optional<std::string>(target.AsUTF8Unsafe()),
            manager.PendingRelocation("Work"));
  EXPECT_EQ(ProfileRelocationMode::kMove,
            manager.PendingRelocationMode("Work"));
  // 只是登记待办：目录还没动，注册表也还没切。
  EXPECT_FALSE(manager.ReadLocation("Work").directory.has_value());
  EXPECT_TRUE(base::DirectoryExists(manager.ProfileDirectory("Work")));
  EXPECT_FALSE(base::PathExists(target));

  // 选回原目录等于撤销待办。
  ASSERT_TRUE(manager.ScheduleRelocation(
      "Work", manager.ProfileDirectory("Work"), ProfileRelocationMode::kMove,
      &error)) << error;
  EXPECT_FALSE(manager.PendingRelocation("Work").has_value());
  EXPECT_FALSE(manager.PendingRelocationMode("Work").has_value());
}

TEST_F(ProfileManagerTest, ScheduleRelocationRejectsUnsafeTargets) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source = manager.ProfileDirectory("Work");

  // 新旧目录互相包含。
  EXPECT_FALSE(manager.ScheduleRelocation(
      "Work", source.AppendASCII("nested"), ProfileRelocationMode::kNew,
      &error));
  EXPECT_FALSE(manager.ScheduleRelocation(
      "Work", manager.ProfileRoot(), ProfileRelocationMode::kNew, &error));
  // 程序目录及其父目录不能被选成配置目录。
  EXPECT_FALSE(manager.ScheduleRelocation(
      "Work", program_directory_, ProfileRelocationMode::kNew, &error));
  // Existing 模式必须真的有一份配置。
  const base::FilePath empty = temp_dir_.GetPath().AppendASCII("empty");
  ASSERT_TRUE(base::CreateDirectory(empty));
  EXPECT_FALSE(manager.ScheduleRelocation(
      "Work", empty, ProfileRelocationMode::kExisting, &error));
  // 非空目录不能当 Move/New 的目标。
  ASSERT_TRUE(base::WriteFile(empty.AppendASCII("stray.txt"), "x"));
  EXPECT_FALSE(manager.ScheduleRelocation(
      "Work", empty, ProfileRelocationMode::kMove, &error));
  EXPECT_FALSE(manager.PendingRelocation("Work").has_value());
}

TEST_F(ProfileManagerTest, MoveRelocationCopiesDataAndDeletesSource) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source = manager.ProfileDirectory("Work");
  ASSERT_TRUE(base::CreateDirectory(source.AppendASCII("Local Storage")));
  ASSERT_TRUE(
      base::WriteFile(source.AppendASCII("Local Storage/data.txt"), "leveldb"));
  ASSERT_TRUE(base::WriteFile(source.AppendASCII("extra.txt"), "profile"));

  // Cookies 独立存放（旧版 D 盘 Cookies 的常见形态）。
  const base::FilePath separate_cookies =
      temp_dir_.GetPath().AppendASCII("cookies-outside");
  ASSERT_TRUE(base::CreateDirectory(separate_cookies));
  ASSERT_TRUE(base::WriteFile(separate_cookies.AppendASCII("Cookies"), "login"));
  {
    auto settings =
        grancypher::LoadSettings(source.AppendASCII("settings.json"), &error);
    ASSERT_TRUE(settings.has_value()) << error;
    settings->cookies_directory = separate_cookies.AsUTF8Unsafe();
    ASSERT_TRUE(grancypher::SaveSettings(source.AppendASCII("settings.json"),
                                         *settings, &error))
        << error;
  }

  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("relocated");
  ASSERT_TRUE(manager.ScheduleRelocation("Work", target,
                                         ProfileRelocationMode::kMove, &error))
      << error;
  ASSERT_TRUE(manager.TryCompletePendingRelocation("Work", &error)) << error;

  EXPECT_FALSE(base::DirectoryExists(source));
  EXPECT_FALSE(base::DirectoryExists(separate_cookies));
  EXPECT_TRUE(base::PathExists(target.AppendASCII("settings.json")));
  EXPECT_TRUE(base::PathExists(target.AppendASCII("bookmarks.json")));
  EXPECT_TRUE(base::PathExists(target.AppendASCII("extra.txt")));
  EXPECT_TRUE(
      base::PathExists(target.AppendASCII("Local Storage").AppendASCII(
          "data.txt")));
  EXPECT_TRUE(
      base::PathExists(target.AppendASCII("WebView2").AppendASCII("Cookies")));

  auto migrated =
      grancypher::LoadSettings(target.AppendASCII("settings.json"), &error);
  ASSERT_TRUE(migrated.has_value()) << error;
  EXPECT_EQ(target.AppendASCII("WebView2").AsUTF8Unsafe(),
            migrated->cookies_directory);
  EXPECT_TRUE(migrated->program_data_directory.empty());

  const ProfileLocation location = manager.ReadLocation("Work");
  EXPECT_EQ(std::optional<std::string>(target.AsUTF8Unsafe()),
            location.directory);
  EXPECT_FALSE(location.pending_directory.has_value());
  EXPECT_TRUE(location.cookies_co_located);
  EXPECT_EQ(target, manager.ProfileDirectory("Work"));
  EXPECT_FALSE(
      base::PathExists(target.AppendASCII(".grancypher-relocation-in-progress")));
  EXPECT_FALSE(manager.TryCompletePendingRelocation("Work", &error));
}

#if BUILDFLAG(IS_WIN)
// 故障注入：复制中途遇到被独占打开的文件时必须失败、保留待办；解锁后
// 下一次启动从标记处续做，而不是把半份配置当成完成。
TEST_F(ProfileManagerTest, RelocationCopyFailureRetainsPendingAndResumes) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source = manager.ProfileDirectory("Work");
  const base::FilePath locked = source.AppendASCII("locked.bin");
  ASSERT_TRUE(base::WriteFile(locked, "locked"));
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("relocated-on-retry");

  HANDLE hold = ::CreateFileW(locked.value().c_str(), GENERIC_READ,
                              /*dwShareMode=*/0, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  ASSERT_TRUE(hold != INVALID_HANDLE_VALUE);

  ASSERT_TRUE(manager.ScheduleRelocation("Work", target,
                                         ProfileRelocationMode::kMove, &error))
      << error;
  EXPECT_FALSE(manager.TryCompletePendingRelocation("Work", &error));
  EXPECT_TRUE(error.find("无法复制文件") != std::string::npos) << error;
  EXPECT_TRUE(manager.PendingRelocation("Work").has_value());
  EXPECT_TRUE(base::DirectoryExists(source));
  EXPECT_TRUE(base::PathExists(
      target.AppendASCII(".grancypher-relocation-in-progress")));

  ASSERT_TRUE(::CloseHandle(hold));
  ASSERT_TRUE(manager.TryCompletePendingRelocation("Work", &error)) << error;
  EXPECT_EQ("locked", ReadFile(target.AppendASCII("locked.bin")));
  EXPECT_FALSE(base::DirectoryExists(source));
  EXPECT_FALSE(manager.PendingRelocation("Work").has_value());
  EXPECT_EQ(target, manager.ProfileDirectory("Work"));
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(ProfileManagerTest, NewRelocationCreatesFreshConfiguration) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kJapanese, &error)) << error;
  const base::FilePath source = manager.ProfileDirectory("Work");
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("fresh-target");
  ASSERT_TRUE(base::CreateDirectory(target));

  ASSERT_TRUE(manager.ScheduleRelocation("Work", target,
                                         ProfileRelocationMode::kNew, &error))
      << error;
  ASSERT_TRUE(manager.TryCompletePendingRelocation("Work", &error)) << error;

  // 源配置原样保留，新目录拿到一份全新的空白配置。
  EXPECT_TRUE(base::DirectoryExists(source));
  EXPECT_TRUE(base::PathExists(target.AppendASCII("settings.json")));
  EXPECT_TRUE(base::PathExists(target.AppendASCII("bookmarks.json")));
  const std::string fresh = ReadFile(target.AppendASCII("settings.json"));
  EXPECT_TRUE(fresh.find("\"Language\": \"Japanese\"") != std::string::npos)
      << fresh;
  EXPECT_EQ(target, manager.ProfileDirectory("Work"));
  EXPECT_TRUE(manager.ReadLocation("Work").cookies_co_located);
}

TEST_F(ProfileManagerTest, FreshRelocationKeepsWelcomeChoicesWithoutPrivateData) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Welcome", AppLanguage::kEnglish, &error));
  const auto source = manager.ProfileDirectory("Welcome");
  AppSettings chosen;
  chosen.language = AppLanguage::kEnglish;
  chosen.cache_directory = temp_dir_.GetPath().AppendASCII("shared-cache").AsUTF8Unsafe();
  chosen.local_cache_enabled = false;
  chosen.high_dpi_optimization_enabled = false;
  chosen.home_url = "https://steam.granbluefantasy.com/#mypage";
  Bookmark private_bookmark;
  private_bookmark.id = "private";
  private_bookmark.title = "not transferred";
  chosen.bookmarks.push_back(private_bookmark);
  chosen.unknown_fields.Set("PrivateValue", "not transferred");
  ASSERT_TRUE(SaveSettings(source.AppendASCII("settings.json"), chosen, &error));
  const auto target = temp_dir_.GetPath().AppendASCII("welcome-fresh");
  ASSERT_TRUE(manager.ScheduleRelocation("Welcome", target, ProfileRelocationMode::kNew, &error));
  ASSERT_TRUE(manager.TryCompletePendingRelocation("Welcome", &error));
  const auto fresh = LoadSettings(target.AppendASCII("settings.json"), &error);
  ASSERT_TRUE(fresh.has_value());
  EXPECT_EQ(chosen.cache_directory, fresh->cache_directory);
  EXPECT_FALSE(fresh->local_cache_enabled);
  EXPECT_FALSE(fresh->high_dpi_optimization_enabled);
  EXPECT_EQ(chosen.home_url, fresh->home_url);
  EXPECT_TRUE(fresh->bookmarks.empty());
  EXPECT_TRUE(fresh->unknown_fields.FindString("PrivateValue") == nullptr);
  EXPECT_TRUE(base::DirectoryExists(source));
}

TEST_F(ProfileManagerTest, ExistingRelocationSwitchesWithoutCopying) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source = manager.ProfileDirectory("Work");
  const base::FilePath existing =
      temp_dir_.GetPath().AppendASCII("existing-profile");
  ASSERT_TRUE(base::CreateDirectory(existing));
  grancypher::AppSettings other;
  other.language = AppLanguage::kTraditionalChinese;
  ASSERT_TRUE(grancypher::SaveSettings(existing.AppendASCII("settings.json"),
                                       other, &error))
      << error;

  ASSERT_TRUE(manager.ScheduleRelocation(
      "Work", existing, ProfileRelocationMode::kExisting, &error))
      << error;
  ASSERT_TRUE(manager.TryCompletePendingRelocation("Work", &error)) << error;

  // 接管已有目录：不复制、不删除源，只改注册表。
  EXPECT_TRUE(base::DirectoryExists(source));
  EXPECT_EQ(existing, manager.ProfileDirectory("Work"));
  const ProfileLocation location = manager.ReadLocation("Work");
  EXPECT_EQ(std::optional<std::string>(existing.AsUTF8Unsafe()),
            location.directory);
  EXPECT_FALSE(location.pending_directory.has_value());
  EXPECT_TRUE(location.cookies_co_located);
}

TEST_F(ProfileManagerTest, RelocationRejectsInvalidExistingSettings) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath existing =
      temp_dir_.GetPath().AppendASCII("bogus-profile");
  ASSERT_TRUE(base::CreateDirectory(existing));
  ASSERT_TRUE(base::WriteFile(existing.AppendASCII("settings.json"),
                              R"({"NotAGrancypherKey": 1})"));

  EXPECT_FALSE(manager.ScheduleRelocation(
      "Work", existing, ProfileRelocationMode::kExisting, &error));
  // 空对象同样不算配置。
  ASSERT_TRUE(base::WriteFile(existing.AppendASCII("settings.json"), "{}"));
  EXPECT_FALSE(manager.ScheduleRelocation(
      "Work", existing, ProfileRelocationMode::kExisting, &error));
  // 已知字段是 null（旧版非可空属性）也不行。
  ASSERT_TRUE(base::WriteFile(existing.AppendASCII("settings.json"),
                              R"({"HomeUrl": null})"));
  EXPECT_FALSE(manager.ScheduleRelocation(
      "Work", existing, ProfileRelocationMode::kExisting, &error));
}

TEST_F(ProfileManagerTest, ScheduleCacheCopyWritesPendingStateOnly) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source =
      temp_dir_.GetPath().AppendASCII("current-cache");
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("new-cache");
  ASSERT_TRUE(base::CreateDirectory(source));

  ASSERT_TRUE(
      manager.ScheduleCacheCopy("Work", source, target, &error)) << error;
  ProfileLocation location = manager.ReadLocation("Work");
  EXPECT_EQ(std::optional<std::string>(source.AsUTF8Unsafe()),
            location.pending_cache_source);
  EXPECT_EQ(std::optional<std::string>(target.AsUTF8Unsafe()),
            location.pending_cache_target);
  // 只登记待办：缓存和设置都没动。
  EXPECT_FALSE(base::PathExists(target));
  EXPECT_EQ(manager.data_directory().AppendASCII("Cache"),
            manager.CacheDirectory("Work"));

  // 选回当前目录等于撤销待办。
  ASSERT_TRUE(manager.ScheduleCacheCopy("Work", source, source, &error));
  location = manager.ReadLocation("Work");
  EXPECT_FALSE(location.pending_cache_source.has_value());
  EXPECT_FALSE(location.pending_cache_target.has_value());

  // Cancel 同样清空待办，且没有待办时是空操作。
  ASSERT_TRUE(manager.ScheduleCacheCopy("Work", source, target, &error));
  manager.CancelCacheCopy("Work");
  EXPECT_FALSE(manager.ReadLocation("Work").pending_cache_source.has_value());
  manager.CancelCacheCopy("Work");
}

TEST_F(ProfileManagerTest, ScheduleCacheCopyRejectsOverlaps) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source =
      temp_dir_.GetPath().AppendASCII("current-cache");
  ASSERT_TRUE(base::CreateDirectory(source));
  const base::FilePath profile = manager.ProfileDirectory("Work");

  EXPECT_FALSE(manager.ScheduleCacheCopy(
      "Work", source, profile.AppendASCII("cache"), &error));
  EXPECT_FALSE(manager.ScheduleCacheCopy(
      "Work", source, profile.DirName(), &error));
  EXPECT_FALSE(
      manager.ScheduleCacheCopy("Work", source, source.AppendASCII("sub"),
                                &error));
  EXPECT_FALSE(manager.ScheduleCacheCopy("Work", source, source.DirName(),
                                         &error));
  // 其他账户的配置目录也不能被缓存目标包住。
  ASSERT_TRUE(manager.Create("Other", AppLanguage::kEnglish, &error)) << error;
  EXPECT_FALSE(manager.ScheduleCacheCopy(
      "Work", source, manager.ProfileDirectory("Other"), &error));
  EXPECT_FALSE(manager.ReadLocation("Work").pending_cache_source.has_value());
}

TEST_F(ProfileManagerTest, CompleteCacheCopyCopiesAndSwitchesSettings) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source =
      temp_dir_.GetPath().AppendASCII("current-cache");
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("new-cache");
  ASSERT_TRUE(base::CreateDirectory(
      source.AppendASCII("ManagedResources").AppendASCII("ab")));
  ASSERT_TRUE(base::WriteFile(
      source.AppendASCII("ManagedResources").AppendASCII("ab").AppendASCII(
          "body.bin"),
      "payload"));
  ASSERT_TRUE(base::WriteFile(source.AppendASCII("Cache_Data"), "disk"));
  // 目标里已有的同名文件保留（旧版 overwrite:false）。
  ASSERT_TRUE(base::CreateDirectory(target));
  ASSERT_TRUE(base::WriteFile(target.AppendASCII("Cache_Data"), "kept"));

  ASSERT_TRUE(
      manager.ScheduleCacheCopy("Work", source, target, &error)) << error;
  ASSERT_TRUE(manager.TryCompletePendingCacheCopy("Work", &error)) << error;

  EXPECT_EQ("payload",
            ReadFile(source.AppendASCII("ManagedResources")
                         .AppendASCII("ab")
                         .AppendASCII("body.bin")));
  EXPECT_EQ("payload",
            ReadFile(target.AppendASCII("ManagedResources")
                         .AppendASCII("ab")
                         .AppendASCII("body.bin")));
  EXPECT_EQ("kept", ReadFile(target.AppendASCII("Cache_Data")));
  // 源目录保留：旧版只复制、不删除。
  EXPECT_TRUE(base::DirectoryExists(source));
  EXPECT_EQ(target, manager.CacheDirectory("Work"));
  const ProfileLocation location = manager.ReadLocation("Work");
  EXPECT_FALSE(location.pending_cache_source.has_value());
  EXPECT_FALSE(location.pending_cache_target.has_value());
  // 没有待办后再次调用是空操作。
  EXPECT_FALSE(manager.TryCompletePendingCacheCopy("Work", &error));
}

TEST_F(ProfileManagerTest, CompleteCacheCopyCreatesMissingTarget) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source =
      temp_dir_.GetPath().AppendASCII("never-created-cache");
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("new-cache");
  ASSERT_TRUE(
      manager.ScheduleCacheCopy("Work", source, target, &error)) << error;
  ASSERT_TRUE(manager.TryCompletePendingCacheCopy("Work", &error)) << error;
  EXPECT_TRUE(base::DirectoryExists(target));
  EXPECT_EQ(target, manager.CacheDirectory("Work"));
}

#if BUILDFLAG(IS_WIN)
// 故障注入：缓存复制失败时设置与待办都不变；解锁后重试补齐文件再切换。
TEST_F(ProfileManagerTest, CacheCopyFailureRetainsPendingAndResumes) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source =
      temp_dir_.GetPath().AppendASCII("cache-source");
  ASSERT_TRUE(base::CreateDirectory(source));
  const base::FilePath locked = source.AppendASCII("locked.bin");
  ASSERT_TRUE(base::WriteFile(locked, "locked"));
  const base::FilePath target = temp_dir_.GetPath().AppendASCII("cache-new");

  HANDLE hold = ::CreateFileW(locked.value().c_str(), GENERIC_READ,
                              /*dwShareMode=*/0, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  ASSERT_TRUE(hold != INVALID_HANDLE_VALUE);

  ASSERT_TRUE(
      manager.ScheduleCacheCopy("Work", source, target, &error)) << error;
  EXPECT_FALSE(manager.TryCompletePendingCacheCopy("Work", &error));
  EXPECT_TRUE(error.find("无法复制文件") != std::string::npos) << error;
  EXPECT_TRUE(manager.ReadLocation("Work").pending_cache_source.has_value());
  EXPECT_EQ(manager.data_directory().AppendASCII("Cache"),
            manager.CacheDirectory("Work"));

  ASSERT_TRUE(::CloseHandle(hold));
  ASSERT_TRUE(manager.TryCompletePendingCacheCopy("Work", &error)) << error;
  EXPECT_EQ("locked", ReadFile(target.AppendASCII("locked.bin")));
  EXPECT_EQ(target, manager.CacheDirectory("Work"));
  const ProfileLocation location = manager.ReadLocation("Work");
  EXPECT_FALSE(location.pending_cache_source.has_value());
  EXPECT_FALSE(location.pending_cache_target.has_value());
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(ProfileManagerTest, CompleteCacheCopyWaitsForRunningInstances) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source =
      temp_dir_.GetPath().AppendASCII("current-cache");
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("new-cache");
  ASSERT_TRUE(base::CreateDirectory(source));
  ASSERT_TRUE(
      manager.ScheduleCacheCopy("Work", source, target, &error)) << error;

  // 当前配置仍被共享租约持有：独占拿不到，搬移顺延。
  std::unique_ptr<ProfileLease> shared =
      manager.AcquireLease("Work", /*exclusive=*/false, &error);
  ASSERT_TRUE(shared) << error;
  EXPECT_FALSE(manager.TryCompletePendingCacheCopy("Work", &error));
  EXPECT_FALSE(error.empty());
  EXPECT_TRUE(manager.ReadLocation("Work").pending_cache_source.has_value());
  shared.reset();

  ASSERT_TRUE(manager.TryCompletePendingCacheCopy("Work", &error)) << error;
  EXPECT_EQ(target, manager.CacheDirectory("Work"));
}

TEST_F(ProfileManagerTest, RelocationWaitsForRunningInstances) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("relocated");
  ASSERT_TRUE(manager.ScheduleRelocation("Work", target,
                                         ProfileRelocationMode::kMove, &error))
      << error;

  std::unique_ptr<ProfileLease> shared =
      manager.AcquireLease("Work", /*exclusive=*/false, &error);
  ASSERT_TRUE(shared) << error;
  EXPECT_FALSE(manager.TryCompletePendingRelocation("Work", &error));
  EXPECT_FALSE(error.empty());
  EXPECT_TRUE(manager.PendingRelocation("Work").has_value());
  EXPECT_FALSE(base::PathExists(target));

  shared.reset();
  ASSERT_TRUE(manager.TryCompletePendingRelocation("Work", &error)) << error;
  EXPECT_EQ(target, manager.ProfileDirectory("Work"));
}

TEST_F(ProfileManagerTest, RelocationResumesFromMarker) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath source = manager.ProfileDirectory("Work");
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("relocated");
  ASSERT_TRUE(manager.ScheduleRelocation("Work", target,
                                         ProfileRelocationMode::kMove, &error))
      << error;

  // 模拟「复制完、改完注册表之前被杀死」：目标有配置和标记，源已消失。
  ASSERT_TRUE(base::CreateDirectory(target));
  ASSERT_TRUE(base::CopyFile(source.AppendASCII("settings.json"),
                             target.AppendASCII("settings.json")));
  ASSERT_TRUE(base::WriteFile(
      target.AppendASCII(".grancypher-relocation-in-progress"), "Work"));
  ASSERT_TRUE(base::DeletePathRecursively(source));

  ASSERT_TRUE(manager.TryCompletePendingRelocation("Work", &error)) << error;
  EXPECT_EQ(target, manager.ProfileDirectory("Work"));
  EXPECT_FALSE(manager.PendingRelocation("Work").has_value());
  EXPECT_FALSE(
      base::PathExists(target.AppendASCII(".grancypher-relocation-in-progress")));
}

TEST_F(ProfileManagerTest, RelocationRefusesNonEmptyTargetWithoutMarker) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("relocated");
  ASSERT_TRUE(manager.ScheduleRelocation("Work", target,
                                         ProfileRelocationMode::kMove, &error))
      << error;
  ASSERT_TRUE(base::CreateDirectory(target));
  ASSERT_TRUE(base::WriteFile(target.AppendASCII("stray.txt"), "x"));

  EXPECT_FALSE(manager.TryCompletePendingRelocation("Work", &error));
  EXPECT_TRUE(error.find("不再为空") != std::string::npos) << error;
  EXPECT_TRUE(manager.PendingRelocation("Work").has_value());
}

// ---------------------------------------------------------------------------
// 删除配置（E1）
// ---------------------------------------------------------------------------

TEST_F(ProfileManagerTest, DeleteRemovesProfileCookiesAndLocation) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath directory = manager.ProfileDirectory("Work");
  const base::FilePath cookies = directory.AppendASCII("WebView2");
  ASSERT_TRUE(base::CreateDirectory(cookies));
  ASSERT_TRUE(base::WriteFile(cookies.AppendASCII("Cookies"), "x"));

  ASSERT_TRUE(manager.Delete("Work", /*delete_cache=*/false, &error)) << error;
  EXPECT_FALSE(base::PathExists(directory));
  EXPECT_FALSE(base::PathExists(cookies));
  EXPECT_FALSE(base::PathExists(manager.LocationPath("Work")));
  EXPECT_EQ(1u, manager.List().size());
}

TEST_F(ProfileManagerTest, DeleteRefusesDefaultAndStartupProfile) {
  ProfileManager manager = MakeManager();
  std::string error;
  EXPECT_FALSE(manager.Delete(ProfileManager::kDefaultProfile,
                              /*delete_cache=*/false, &error));
  EXPECT_FALSE(error.empty());

  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  ASSERT_TRUE(manager.SetStartupProfile("Work", &error)) << error;
  EXPECT_FALSE(manager.Delete("Work", /*delete_cache=*/false, &error));
  EXPECT_TRUE(base::DirectoryExists(manager.ProfileDirectory("Work")));
}

TEST_F(ProfileManagerTest, DeleteRefusesProfileHeldByAnotherInstance) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;

  std::unique_ptr<ProfileLease> shared =
      manager.AcquireLease("Work", /*exclusive=*/false, &error);
  ASSERT_TRUE(shared) << error;
  EXPECT_FALSE(manager.Delete("Work", /*delete_cache=*/false, &error));
  EXPECT_TRUE(base::DirectoryExists(manager.ProfileDirectory("Work")));

  shared.reset();
  ASSERT_TRUE(manager.Delete("Work", /*delete_cache=*/false, &error)) << error;
  EXPECT_EQ(1u, manager.List().size());
}

TEST_F(ProfileManagerTest, DeleteRefusesCookiesUsedByAnotherProfile) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  ASSERT_TRUE(manager.Create("Other", AppLanguage::kEnglish, &error)) << error;

  // 把 Work 的 Cookies 指到别的账户目录上：删 Work 绝不能带走 Other。
  const base::FilePath settings_path = manager.SettingsPath("Work");
  auto work = LoadSettings(settings_path, &error);
  ASSERT_TRUE(work.has_value()) << error;
  work->cookies_directory =
      manager.ProfileDirectory("Other").AsUTF8Unsafe();
  ASSERT_TRUE(SaveSettings(settings_path, *work, &error)) << error;

  EXPECT_FALSE(manager.Delete("Work", /*delete_cache=*/false, &error));
  EXPECT_FALSE(error.empty());
  EXPECT_TRUE(base::DirectoryExists(manager.ProfileDirectory("Other")));
  EXPECT_TRUE(base::DirectoryExists(manager.ProfileDirectory("Work")));
}

TEST_F(ProfileManagerTest, DeleteRefusesSharedCache) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;

  // Default 与 Work 都没配 CacheDirectory，共用 <data>/Cache。
  EXPECT_FALSE(manager.Delete("Work", /*delete_cache=*/true, &error));
  EXPECT_TRUE(error.find("共用") != std::string::npos) << error;
  EXPECT_TRUE(base::DirectoryExists(manager.ProfileDirectory("Work")));
}

TEST_F(ProfileManagerTest, DeleteRemovesPrivateCacheWhenAsked) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath cache =
      temp_dir_.GetPath().AppendASCII("private-cache");
  ASSERT_TRUE(base::CreateDirectory(cache));
  ASSERT_TRUE(base::WriteFile(cache.AppendASCII("blob"), "x"));

  const base::FilePath settings_path = manager.SettingsPath("Work");
  auto work = LoadSettings(settings_path, &error);
  ASSERT_TRUE(work.has_value()) << error;
  work->cache_directory = cache.AsUTF8Unsafe();
  ASSERT_TRUE(SaveSettings(settings_path, *work, &error)) << error;

  ASSERT_TRUE(manager.Delete("Work", /*delete_cache=*/true, &error)) << error;
  EXPECT_FALSE(base::PathExists(cache));
  EXPECT_FALSE(base::PathExists(manager.ProfileDirectory("Work")));
}

TEST_F(ProfileManagerTest, DeleteRemovesRelocatedDirectory) {
  ProfileManager manager = MakeManager();
  std::string error;
  ASSERT_TRUE(manager.Create("Work", AppLanguage::kEnglish, &error)) << error;
  const base::FilePath target =
      temp_dir_.GetPath().AppendASCII("relocated");
  ASSERT_TRUE(manager.ScheduleRelocation("Work", target,
                                         ProfileRelocationMode::kMove, &error))
      << error;
  ASSERT_TRUE(manager.TryCompletePendingRelocation("Work", &error)) << error;
  ASSERT_TRUE(base::DirectoryExists(target));

  ASSERT_TRUE(manager.Delete("Work", /*delete_cache=*/false, &error)) << error;
  EXPECT_FALSE(base::PathExists(target));
  EXPECT_FALSE(base::PathExists(manager.LocationPath("Work")));
  EXPECT_EQ(1u, manager.List().size());
}

TEST_F(ProfileManagerTest, DeleteReportsMissingProfile) {
  ProfileManager manager = MakeManager();
  std::string error;
  EXPECT_FALSE(manager.Delete("Nope", /*delete_cache=*/false, &error));
  EXPECT_TRUE(error.find("不存在") != std::string::npos) << error;
}

}  // namespace
}  // namespace grancypher
