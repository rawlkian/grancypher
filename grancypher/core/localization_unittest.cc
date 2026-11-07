// Copyright 2026 Grancypher. All rights reserved.
//
// localization 单测：词典命中、原文回退、带占位符的状态消息。
// 词典是旧版 UI 文案的契约，键写错一条就永远翻译不到。

#include "grancypher/core/localization.h"

#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

TEST(LocalizationTest, SimplifiedChineseReturnsSource) {
  EXPECT_EQ("设置", Localize("设置", AppLanguage::kSimplifiedChinese));
  EXPECT_EQ("未收录的原文",
            Localize("未收录的原文", AppLanguage::kSimplifiedChinese));
}

TEST(LocalizationTest, TranslatesKnownKeys) {
  EXPECT_EQ("設定", Localize("设置", AppLanguage::kTraditionalChinese));
  EXPECT_EQ("Settings", Localize("设置", AppLanguage::kEnglish));
  EXPECT_EQ("設定", Localize("设置", AppLanguage::kJapanese));
}

TEST(LocalizationTest, UnknownTextFallsBackToSource) {
  const std::string unknown = "这条文案不在旧版词典里";
  EXPECT_EQ(unknown, Localize(unknown, AppLanguage::kEnglish));
  EXPECT_FALSE(HasTranslation(unknown));
}

TEST(LocalizationTest, FormatsPlaceholderTemplates) {
  EXPECT_EQ("Select profile: 主账号",
            Localize("选择配置：主账号", AppLanguage::kEnglish));
  EXPECT_EQ("已刪除 3 個設定檔",
            Localize("已删除 3 个配置",
                    AppLanguage::kTraditionalChinese));
  EXPECT_EQ("2 個のプロファイルを削除しました",
            Localize("已删除 2 个配置", AppLanguage::kJapanese));
}

TEST(LocalizationTest, MultiplePlaceholdersKeepOrder) {
  EXPECT_EQ("Visible: 3 / 8",
            Localize("已显示 3 / 8", AppLanguage::kEnglish));
}

TEST(LocalizationTest, DisplayNamesAreStable) {
  EXPECT_STREQ("简体中文",
               AppLanguageDisplayName(AppLanguage::kSimplifiedChinese));
  EXPECT_STREQ("繁體中文",
               AppLanguageDisplayName(AppLanguage::kTraditionalChinese));
  EXPECT_STREQ("English", AppLanguageDisplayName(AppLanguage::kEnglish));
  EXPECT_STREQ("日本語", AppLanguageDisplayName(AppLanguage::kJapanese));
}

TEST(LocalizationTest, EmptyAndWhitespace) {
  EXPECT_EQ("", Localize("", AppLanguage::kEnglish));
  EXPECT_EQ("   ", Localize("   ", AppLanguage::kEnglish));
}

// 重写后的界面用了不少旧版目录没有的新措辞，这些条目在补充词典里。
TEST(LocalizationTest, ExtraCatalogCoversRewriteLabels) {
  EXPECT_EQ("Logs", Localize("日志", AppLanguage::kEnglish));
  EXPECT_EQ("Cache", Localize("缓存", AppLanguage::kEnglish));
  EXPECT_EQ("Bookmark bar style",
            Localize("书签栏形态", AppLanguage::kEnglish));
  EXPECT_EQ("快取", Localize("缓存", AppLanguage::kTraditionalChinese));
  EXPECT_EQ("ブックマークバーの表示形式",
            Localize("书签栏形态", AppLanguage::kJapanese));
  EXPECT_TRUE(HasTranslation("日志"));
}

// Qt 的 .arg() 用 %1 占位。未填值时应原样保留，填过值的应把值带回译文。
TEST(LocalizationTest, QtPercentPlaceholders) {
  EXPECT_EQ("Version %1", Localize("版本 %1", AppLanguage::kEnglish));
  EXPECT_EQ("Version 156.0.0",
            Localize("版本 156.0.0", AppLanguage::kEnglish));
  EXPECT_EQ("Delete \"日课\"?",
            Localize("确定删除「日课」？", AppLanguage::kEnglish));
}

TEST(LocalizationTest, QtPercentPlaceholdersKeepValues) {
  EXPECT_EQ("Cache folder: C:\\P\\Default\n3 files, 12 MB used; 40 GB free on the drive.",
            Localize(
                "缓存目录：C:\\P\\Default\n3 个文件，占用 12 MB；所在磁盘剩余 40 GB。",
                AppLanguage::kEnglish));
  EXPECT_EQ("快取可讀取：7 個檔案，共 2 MB。",
            Localize("缓存可读：7 个文件，共 2 MB。",
                     AppLanguage::kTraditionalChinese));
  // 设置「数据」页的三行缓存面板（多一个「分类」行）。
  EXPECT_EQ(
      "Cache folder: C:\\P\\Default\n3 files, 12 MB used; 40 GB free on the "
      "drive.\nCategories: Cache / Code Cache / GPUCache",
      Localize(
          "缓存目录：C:\\P\\Default\n3 个文件，占用 12 MB；所在磁盘剩余 40 GB。"
          "\n分类：Cache / Code Cache / GPUCache",
          AppLanguage::kEnglish));
}

// 百分号出现在普通句子里不能被当成 %n 模板。
TEST(LocalizationTest, PercentSignIsLiteralInPlainText) {
  const std::string source =
      "35% – 100%。低于 100% 时整个窗口（含游戏画面）一起变淡；此时窗口变成分层窗口，"
      "Mica 与亚克力会退回不透明表面。应用后生效。";
  const std::string text = Localize(source, AppLanguage::kEnglish);
  EXPECT_TRUE(HasTranslation(source));
  EXPECT_NE(std::string::npos, text.find("35% – 100%"));
  EXPECT_NE(std::string::npos, text.find("100%"));
  EXPECT_NE(source, text);
}

TEST(LocalizationTest, NestedErrorPrefixesKeepUserPaths) {
  EXPECT_EQ("Save failed: Cannot save bookmarks file: D:\\书签\\bookmarks.json",
            Localize("保存失败：无法写入书签文件：D:\\书签\\bookmarks.json",
                     AppLanguage::kEnglish));
  EXPECT_EQ("Current account: 设置",
            Localize("当前账户：设置", AppLanguage::kEnglish));
  EXPECT_EQ("Cannot save bookmarks file: 设置",
            Localize("无法写入书签文件：设置", AppLanguage::kEnglish));
}

TEST(LocalizationTest, MixedStatusLinesTranslateIndependently) {
  EXPECT_EQ("Managed cache cleared.\nUnknown\nD:\\用户数据\\文件",
            Localize("托管缓存已清空。\n未知\nD:\\用户数据\\文件",
                     AppLanguage::kEnglish));
}

TEST(LocalizationTest, AboutDescriptionInEveryLanguage) {
  const std::string source = "专为《碧蓝幻想》设计的桌面浏览器。";
  for (auto language : {AppLanguage::kTraditionalChinese,
                        AppLanguage::kEnglish, AppLanguage::kJapanese}) {
    EXPECT_NE(source, Localize(source, language));
    EXPECT_FALSE(Localize(source, language).empty());
  }
}

TEST(LocalizationTest, AccessibleMoveActionsTranslateCatalogLabels) {
  EXPECT_EQ("Move Back up", Localize("上移 后退", AppLanguage::kEnglish));
  EXPECT_EQ("Move Settings down", Localize("下移 设置", AppLanguage::kEnglish));
}

TEST(LocalizationTest, PopulatedCacheStatusDoesNotCaptureFollowingLines) {
  EXPECT_EQ("2 entries, using 3 MB; 4 GB free on disk.\n"
            "Session: 5 hits / 6 misses (45% hit rate), 7 writes (8 MB), 9 MB served from cache.\n"
            "Memory cache: disabled.",
      Localize("2 个条目，占用 3 MB；所在磁盘剩余 4 GB。\n"
               "会话：命中 5 / 未命中 6（命中率 45%），写入 7 次 8 MB，已从缓存送出 9 MB。\n"
               "内存：已关闭。", AppLanguage::kEnglish));
  EXPECT_EQ("2 files, 3 MB used; Unknown free on the drive.",
      Localize("2 个文件，占用 3 MB；所在磁盘剩余 未知。", AppLanguage::kEnglish));
}

}  // namespace
}  // namespace grancypher
