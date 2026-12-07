// Copyright 2026 Grancypher. All rights reserved.
//
// bookmark_store 单测。
//
// 重点钉两件事：
//   1. 同级顺序 = 列表位置（旧版没有 Order 字段，这一点在 JSON 里看不出来）
//   2. 拖动重排的三种落点，父级与插入位置都要对得上旧版 MoveBookmarkAsync
// 顺序错了不会报错，只会「拖了没反应」或者「重启后顺序乱跳」。

#include "grancypher/core/bookmark_store.h"

#include <string>
#include <vector>

#include "grancypher/core/url_check.h"
#include "grancypher/core/floating_bookmark_policy.h"
#include "grancypher/core/tarou_panel_policy.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

Bookmark MakeUrl(const std::string& id,
                 const std::string& parent_id,
                 const std::string& title) {
  Bookmark bookmark;
  bookmark.id = id;
  if (!parent_id.empty()) {
    bookmark.parent_id = parent_id;
  }
  bookmark.title = title;
  bookmark.url = "https://gbf.example/" + id;
  return bookmark;
}

Bookmark MakeFolder(const std::string& id,
                    const std::string& parent_id,
                    const std::string& title) {
  Bookmark bookmark;
  bookmark.id = id;
  if (!parent_id.empty()) {
    bookmark.parent_id = parent_id;
  }
  bookmark.is_folder = true;
  bookmark.title = title;
  return bookmark;
}

std::vector<std::string> Ids(const std::vector<const Bookmark*>& items) {
  std::vector<std::string> ids;
  ids.reserve(items.size());
  for (const Bookmark* bookmark : items) {
    ids.push_back(bookmark->id);
  }
  return ids;
}

// "id@depth"，一眼看出层级。
std::vector<std::string> Shape(const std::vector<BookmarkStore::Row>& rows) {
  std::vector<std::string> shape;
  shape.reserve(rows.size());
  for (const BookmarkStore::Row& row : rows) {
    shape.push_back(row.bookmark->id + "@" + std::to_string(row.depth));
  }
  return shape;
}

// A          (顶层书签)
// F          (顶层文件夹)
//   C1       (F 里的书签)
//   G        (F 里的文件夹)
//     D1     (G 里的书签)
// B          (顶层书签)
//
// 列表顺序刻意让 C1/G 紧跟在 F 后面——这正是旧版「同级按数组顺序」的样子。
std::vector<Bookmark> SampleBookmarks() {
  return {
      MakeUrl("A", "", "甲"),
      MakeFolder("F", "", "常用"),
      MakeUrl("C1", "F", "子项"),
      MakeFolder("G", "F", "二级"),
      MakeUrl("D1", "G", "孙项"),
      MakeUrl("B", "", "乙"),
  };
}

// ---------------------------------------------------------------------------
// 顺序
// ---------------------------------------------------------------------------

TEST(BookmarkStoreTest, ChildrenKeepListOrder) {
  BookmarkStore store(SampleBookmarks());
  EXPECT_EQ((std::vector<std::string>{"A", "F", "B"}),
            Ids(store.ChildrenOf(std::nullopt)));
  EXPECT_EQ((std::vector<std::string>{"C1", "G"}), Ids(store.ChildrenOf("F")));
  EXPECT_EQ((std::vector<std::string>{"D1"}), Ids(store.ChildrenOf("G")));
}

TEST(BookmarkStoreTest, ChildrenAreNotSortedByTitle) {
  // 旧版没有任何排序：顺序就是列表顺序。按标题排会让「拖动重排」失效。
  std::vector<Bookmark> bookmarks = {MakeUrl("1", "", "Zeta"),
                                     MakeUrl("2", "", "Alpha"),
                                     MakeUrl("3", "", "Mike")};
  BookmarkStore store(bookmarks);
  EXPECT_EQ((std::vector<std::string>{"1", "2", "3"}),
            Ids(store.ChildrenOf(std::nullopt)));
}

TEST(BookmarkStoreTest, SidebarFiltersByFlag) {
  std::vector<Bookmark> bookmarks = SampleBookmarks();
  bookmarks[0].show_in_sidebar = true;
  bookmarks[5].show_in_sidebar = false;  // B 不显示
  BookmarkStore store(bookmarks);
  // 文件夹里的项默认也带 ShowInSidebar，除非拖进文件夹时被撤下。
  EXPECT_EQ((std::vector<std::string>{"A", "F", "C1", "G", "D1"}),
            Ids(store.SidebarBookmarks()));
}

TEST(BookmarkStoreTest, FlattenTreeReportsDepth) {
  BookmarkStore store(SampleBookmarks());
  EXPECT_EQ((std::vector<std::string>{"A@0", "F@0", "C1@1", "G@1", "D1@2",
                                      "B@0"}),
            Shape(store.FlattenTree()));
}

TEST(BookmarkStoreTest, FlattenFoldersSkipsLeaves) {
  BookmarkStore store(SampleBookmarks());
  EXPECT_EQ((std::vector<std::string>{"F@0", "G@1"}),
            Shape(store.FlattenFolders()));
}

TEST(BookmarkStoreTest, FlattenSurvivesCyclicData) {
  // 外部工具改坏的父子环：必须刹住，不能无限递归。
  std::vector<Bookmark> bookmarks = {MakeFolder("A", "B", "甲"),
                                     MakeFolder("B", "A", "乙")};
  BookmarkStore store(bookmarks);
  EXPECT_TRUE(store.FlattenTree().empty());
  EXPECT_FALSE(store.Diagnose().cyclic_ids.empty());
}

// ---------------------------------------------------------------------------
// 祖先判定
// ---------------------------------------------------------------------------

TEST(BookmarkStoreTest, IsDescendantOfWalksUp) {
  BookmarkStore store(SampleBookmarks());
  EXPECT_TRUE(store.IsDescendantOf("C1", "F"));
  EXPECT_TRUE(store.IsDescendantOf("D1", "F"));  // 隔代也算
  EXPECT_TRUE(store.IsDescendantOf("D1", "G"));
  EXPECT_FALSE(store.IsDescendantOf("F", "C1"));  // 方向不能反
  EXPECT_FALSE(store.IsDescendantOf("A", "F"));
  EXPECT_FALSE(store.IsDescendantOf("A", "A"));
  EXPECT_FALSE(store.IsDescendantOf("ghost", "F"));
}

TEST(BookmarkStoreTest, IsDescendantOfTerminatesOnCycle) {
  std::vector<Bookmark> bookmarks = {MakeFolder("A", "B", "甲"),
                                     MakeFolder("B", "A", "乙")};
  BookmarkStore store(bookmarks);
  EXPECT_FALSE(store.IsDescendantOf("A", "missing"));
}

// ---------------------------------------------------------------------------
// 体检
// ---------------------------------------------------------------------------

TEST(BookmarkStoreTest, DiagnoseHealthyData) {
  BookmarkStore store(SampleBookmarks());
  EXPECT_TRUE(store.Diagnose().IsHealthy());
}

TEST(BookmarkStoreTest, DiagnoseFindsOrphansAndDuplicates) {
  std::vector<Bookmark> bookmarks = {MakeUrl("A", "ghost", "孤儿"),
                                     MakeUrl("A", "", "重复 Id")};
  BookmarkStore store(bookmarks);
  const BookmarkStore::Diagnostics diagnostics = store.Diagnose();
  EXPECT_FALSE(diagnostics.IsHealthy());
  EXPECT_EQ((std::vector<std::string>{"A"}), diagnostics.duplicate_ids);
  EXPECT_FALSE(diagnostics.orphan_ids.empty());
}

// ---------------------------------------------------------------------------
// 新增
// ---------------------------------------------------------------------------

TEST(BookmarkStoreTest, AddAppendsToEnd) {
  BookmarkStore store(SampleBookmarks());
  std::string error;
  const std::string id = store.Add(MakeUrl("", "", "新书签"), &error);
  ASSERT_FALSE(id.empty()) << error;
  EXPECT_EQ(32u, id.size());  // Guid "N" 格式

  const std::vector<const Bookmark*> top = store.ChildrenOf(std::nullopt);
  ASSERT_EQ(4u, top.size());
  EXPECT_EQ(id, top.back()->id);  // 追加在末尾
}

TEST(BookmarkStoreTest, AddRejectsEmptyTitleAndBadUrl) {
  BookmarkStore store(SampleBookmarks());
  std::string error;

  EXPECT_TRUE(store.Add(MakeUrl("", "", "   "), &error).empty());
  EXPECT_EQ("名称不能为空。", error);

  Bookmark bad = MakeUrl("", "", "标题");
  bad.url = "javascript:alert(1)";
  EXPECT_TRUE(store.Add(bad, &error).empty());
  EXPECT_EQ("请输入有效的 HTTP 或 HTTPS 网址。", error);

  bad.url = "gbf.example";
  EXPECT_TRUE(store.Add(bad, &error).empty());
}

TEST(BookmarkStoreTest, AddFolderClearsUrl) {
  BookmarkStore store(SampleBookmarks());
  std::string error;
  Bookmark folder = MakeFolder("", "", "新文件夹");
  folder.url = "https://should-be-cleared.example/";
  const std::string id = store.Add(folder, &error);
  ASSERT_FALSE(id.empty()) << error;
  ASSERT_TRUE(store.Find(id) != nullptr);
  EXPECT_TRUE(store.Find(id)->url.empty());
}

TEST(BookmarkStoreTest, AddRejectsUnknownParent) {
  BookmarkStore store(SampleBookmarks());
  std::string error;
  EXPECT_TRUE(store.Add(MakeUrl("", "ghost", "标题"), &error).empty());
  EXPECT_EQ("上级文件夹不存在。", error);
}

// ---------------------------------------------------------------------------
// 编辑
// ---------------------------------------------------------------------------

TEST(BookmarkStoreTest, UpdateKeepsListPosition) {
  BookmarkStore store(SampleBookmarks());
  Bookmark edited = *store.Find("B");
  edited.title = "改名了";
  std::string error;
  ASSERT_TRUE(store.Update("B", edited, &error)) << error;

  EXPECT_EQ("改名了", store.Find("B")->title);
  // 只改父级不动位置——旧版就是这样。
  EXPECT_EQ((std::vector<std::string>{"A", "F", "B"}),
            Ids(store.ChildrenOf(std::nullopt)));
}

TEST(BookmarkStoreTest, UpdateRejectsMovingFolderIntoItself) {
  BookmarkStore store(SampleBookmarks());
  Bookmark edited = *store.Find("F");
  edited.parent_id = "F";
  std::string error;
  EXPECT_FALSE(store.Update("F", edited, &error));
  EXPECT_EQ("不能将文件夹移入自身或下级文件夹。", error);
}

TEST(BookmarkStoreTest, UpdateRejectsMovingFolderIntoDescendant) {
  BookmarkStore store(SampleBookmarks());
  Bookmark edited = *store.Find("F");
  edited.parent_id = "G";  // G 是 F 的子文件夹
  std::string error;
  EXPECT_FALSE(store.Update("F", edited, &error));
  EXPECT_EQ("不能将文件夹移入自身或下级文件夹。", error);
}

TEST(BookmarkStoreTest, UpdateAllowsMovingIntoOtherFolder) {
  BookmarkStore store(SampleBookmarks());
  Bookmark edited = *store.Find("A");
  edited.parent_id = "G";
  std::string error;
  ASSERT_TRUE(store.Update("A", edited, &error)) << error;
  // 改父级不动列表位置：A 还在数组第 0 位，于是排到了 D1 前面。
  // 这是旧版行为（Save 只改 ParentId），不是 bug。
  EXPECT_EQ((std::vector<std::string>{"A", "D1"}),
            Ids(store.ChildrenOf("G")));
}

TEST(BookmarkStoreTest, UpdateValidatesUrlOnlyForLeaves) {
  BookmarkStore store(SampleBookmarks());
  std::string error;

  Bookmark leaf = *store.Find("A");
  leaf.url = "not-a-url";
  EXPECT_FALSE(store.Update("A", leaf, &error));

  // 文件夹不校验地址（旧版同样只对非文件夹校验）。
  Bookmark folder = *store.Find("F");
  folder.url = "not-a-url";
  EXPECT_TRUE(store.Update("F", folder, &error)) << error;
  EXPECT_TRUE(store.Find("F")->url.empty());
}

// ---------------------------------------------------------------------------
// 删除
// ---------------------------------------------------------------------------

TEST(BookmarkStoreTest, RemoveCascadesThreeLevelsDeep) {
  BookmarkStore store(SampleBookmarks());
  // 删 F 要带走 C1、G、D1 —— 只扫一遍会漏掉 D1（三级）。
  EXPECT_EQ(4u, store.Remove("F"));
  EXPECT_EQ((std::vector<std::string>{"A", "B"}),
            Ids(store.ChildrenOf(std::nullopt)));
  EXPECT_TRUE(store.Find("D1") == nullptr);
}

TEST(BookmarkStoreTest, RemoveLeafOnlyRemovesItself) {
  BookmarkStore store(SampleBookmarks());
  EXPECT_EQ(1u, store.Remove("C1"));
  EXPECT_EQ((std::vector<std::string>{"G"}), Ids(store.ChildrenOf("F")));
}

TEST(BookmarkStoreTest, RemoveUnknownIdIsNoop) {
  BookmarkStore store(SampleBookmarks());
  EXPECT_EQ(0u, store.Remove("ghost"));
  EXPECT_EQ(6u, store.bookmarks().size());
}

// ---------------------------------------------------------------------------
// 拖动重排
// ---------------------------------------------------------------------------

TEST(BookmarkStoreTest, MoveBeforeAndAfterSibling) {
  BookmarkStore store({MakeUrl("x", "", "X"), MakeUrl("y", "", "Y"),
                       MakeUrl("z", "", "Z")});
  std::string error;

  ASSERT_TRUE(store.Move("z", "x", DropPosition::kBefore, &error)) << error;
  EXPECT_EQ((std::vector<std::string>{"z", "x", "y"}),
            Ids(store.ChildrenOf(std::nullopt)));

  ASSERT_TRUE(store.Move("x", "y", DropPosition::kAfter, &error)) << error;
  EXPECT_EQ((std::vector<std::string>{"z", "y", "x"}),
            Ids(store.ChildrenOf(std::nullopt)));
}

TEST(BookmarkStoreTest, MoveInsideFolder) {
  BookmarkStore store(SampleBookmarks());
  std::string error;
  Bookmark moving = *store.Find("A");
  moving.show_in_sidebar = true;

  ASSERT_TRUE(store.Move("A", "F", DropPosition::kInside, &error)) << error;

  // 成为 F 的第一个子项（插在目标文件夹之后）。
  EXPECT_EQ((std::vector<std::string>{"A", "C1", "G"}),
            Ids(store.ChildrenOf("F")));
  EXPECT_EQ("F", *store.Find("A")->parent_id);
  // 旧版：拖进文件夹的书签一律从侧栏撤下。
  EXPECT_FALSE(store.Find("A")->show_in_sidebar);
}

TEST(BookmarkStoreTest, MoveOutOfFolderKeepsSiblingOrder) {
  BookmarkStore store(SampleBookmarks());
  std::string error;
  ASSERT_TRUE(store.Move("D1", "A", DropPosition::kAfter, &error)) << error;
  EXPECT_EQ((std::vector<std::string>{"A", "D1", "F", "B"}),
            Ids(store.ChildrenOf(std::nullopt)));
  EXPECT_FALSE(store.Find("D1")->parent_id.has_value());
}

TEST(BookmarkStoreTest, MoveOntoItselfIsSilentlyIgnored) {
  BookmarkStore store(SampleBookmarks());
  std::string error;
  EXPECT_FALSE(store.Move("A", "A", DropPosition::kBefore, &error));
  // 静默忽略：不写错误文案（界面上不该弹框）。
  EXPECT_TRUE(error.empty());
  EXPECT_EQ((std::vector<std::string>{"A", "F", "B"}),
            Ids(store.ChildrenOf(std::nullopt)));
}

TEST(BookmarkStoreTest, MoveFolderIntoOwnDescendantIsSilentlyIgnored) {
  BookmarkStore store(SampleBookmarks());
  std::string error;
  EXPECT_FALSE(store.Move("F", "D1", DropPosition::kInside, &error));
  EXPECT_TRUE(error.empty());
  // 树没被破坏。
  EXPECT_EQ((std::vector<std::string>{"A@0", "F@0", "C1@1", "G@1", "D1@2",
                                      "B@0"}),
            Shape(store.FlattenTree()));
}

TEST(BookmarkStoreTest, MoveInsideNonFolderIsRejected) {
  BookmarkStore store(SampleBookmarks());
  std::string error;
  EXPECT_FALSE(store.Move("B", "A", DropPosition::kInside, &error));
  EXPECT_EQ("目标不是文件夹。", error);
}

TEST(BookmarkStoreTest, MoveUnknownIdsReportError) {
  BookmarkStore store(SampleBookmarks());
  std::string error;
  EXPECT_FALSE(store.Move("ghost", "A", DropPosition::kBefore, &error));
  EXPECT_EQ("书签不存在。", error);
  error.clear();
  EXPECT_FALSE(store.Move("A", "ghost", DropPosition::kBefore, &error));
  EXPECT_EQ("书签不存在。", error);
}

// ---------------------------------------------------------------------------
// 地址校验（书签用的是 url_check 的 IsHttpUrl）
// ---------------------------------------------------------------------------

TEST(BookmarkUrlTest, OnlyHttpAndHttpsAccepted) {
  EXPECT_TRUE(IsHttpUrl("https://gbf.example/"));
  EXPECT_TRUE(IsHttpUrl("http://game.granbluefantasy.jp/#mypage"));
  EXPECT_FALSE(IsHttpUrl("ftp://gbf.example/"));
  EXPECT_FALSE(IsHttpUrl("file:///C:/x.png"));
  EXPECT_FALSE(IsHttpUrl("javascript:alert(1)"));
  EXPECT_FALSE(IsHttpUrl("gbf.example"));
  EXPECT_FALSE(IsHttpUrl(""));
  EXPECT_FALSE(IsHttpUrl("https://"));
}

TEST(FloatingBookmarkTest, PinnedReorderPreservesParentAndPinsSource) {
  Bookmark child = MakeUrl("child", "folder", "Child");
  child.show_in_sidebar = false;
  BookmarkStore store({MakeFolder("folder", "", "Folder"), child, MakeUrl("root", "", "Root")});
  std::string error;
  EXPECT_TRUE(store.MovePinned("child", "root", true, &error));
  EXPECT_EQ("folder", store.Find("child")->parent_id.value());
  EXPECT_TRUE(store.Find("child")->show_in_sidebar);
  EXPECT_EQ("child", store.bookmarks().back().id);
}

TEST(FloatingBookmarkTest, BackgroundDropPinsBeforeFirstVisible) {
  Bookmark a = MakeUrl("a", "", "A"); a.show_in_sidebar = false;
  Bookmark child = MakeUrl("child", "f", "Child"); child.show_in_sidebar = false;
  BookmarkStore store({a, MakeFolder("f", "", "F"), MakeUrl("b", "", "B"), child});
  std::string error;
  EXPECT_TRUE(store.MovePinned("child", "", true, &error));
  EXPECT_EQ("child", store.bookmarks()[1].id);
  EXPECT_EQ("f", store.Find("child")->parent_id.value());
  EXPECT_FALSE(store.MovePinned("child", "child", false, &error));
  EXPECT_FALSE(store.MovePinned("missing", "b", true, &error));
  EXPECT_FALSE(store.MovePinned("b", "missing", true, &error));
}

TEST(FloatingBookmarkTest, CompactLeftExpandsLeftKeepingRightAnchor) {
  auto collapsed = PlaceFloatingBookmarks(300, 100, 400, 600, 0, 0, 1000, 800,
      44, 200, 44, 240, 0, 0, true, true, true, true);
  auto expanded = PlaceFloatingBookmarks(300, 100, 400, 600, 0, 0, 1000, 800,
      240, 200, 44, 240, 0, 0, true, true, true, true);
  EXPECT_TRUE(collapsed.left); EXPECT_TRUE(expanded.left);
  EXPECT_EQ(collapsed.x + collapsed.width, expanded.x + expanded.width);
  EXPECT_EQ(60, expanded.x);
  EXPECT_EQ(240, expanded.width);
}

TEST(FloatingBookmarkTest, AutoFlipUsesExpandedWidthEvenWhileCollapsed) {
  auto p = PlaceFloatingBookmarks(850, 100, 100, 500, 0, 0, 1000, 800,
      44, 200, 44, 240, 0, 0, true, true, true, false);
  EXPECT_TRUE(p.left); EXPECT_EQ(806, p.x);
}

TEST(FloatingBookmarkTest, FreeCompactLeftKeepsRightAnchorWhenExpanding) {
  auto collapsed = PlaceFloatingBookmarks(300, 100, 400, 600, 0, 0, 1000, 800,
      44, 200, 44, 240, -100, 0, true, false, false, true);
  auto expanded = PlaceFloatingBookmarks(300, 100, 400, 600, 0, 0, 1000, 800,
      240, 200, 44, 240, -100, 0, true, false, false, true);
  EXPECT_EQ(collapsed.x + collapsed.width, expanded.x + expanded.width);
}

TEST(FloatingBookmarkTest, FreeCompactLeftStripFitsNarrowWorkArea) {
  const auto p = PlaceFloatingBookmarks(0, 0, 320, 500, 0, 0, 320, 600,
      720, 200, 88, 720, 2000, 30, true, false, true, true);
  EXPECT_TRUE(p.left);
  EXPECT_EQ(0, p.x);
  EXPECT_EQ(320, p.x + p.width);
}

TEST(FloatingBookmarkTest, NeitherSideFitsChoosesMoreSpaceAndLimitsWidth) {
  auto p = PlaceFloatingBookmarks(400, 100, 350, 500, 0, 0, 800, 800,
      500, 200, 44, 500, 0, 0, false, true, true, false);
  EXPECT_TRUE(p.left); EXPECT_EQ(400, p.width); EXPECT_EQ(0, p.x);
}

TEST(FloatingBookmarkTest, LockedSideCanExtendOffscreenButYRemainsReachable) {
  auto p = PlaceFloatingBookmarks(20, 100, 600, 500, 0, 0, 800, 800,
      240, 200, 44, 240, 0, 9999, false, true, false, true);
  EXPECT_TRUE(p.left); EXPECT_EQ(-220, p.x); EXPECT_EQ(400, p.y);
}

TEST(FloatingBookmarkTest, DockingNeverClampsAcrossOwnerWhenScreenHasNoRoom) {
  for (bool preferred_left : {false, true}) {
    auto p = PlaceFloatingBookmarks(10, 100, 780, 500, 0, 0, 800, 800,
        44, 200, 44, 240, 0, 0, true, true, true, preferred_left);
    EXPECT_TRUE(p.left ? p.x + p.width <= 10 : p.x >= 790);
  }
}

TEST(FloatingBookmarkTest, FreePositionStaysInWorkAreaIncludingNegativeMonitorOrigin) {
  auto p = PlaceFloatingBookmarks(-800, 100, 600, 500, -1000, -100, 1000, 800,
      240, 200, 44, 240, -9999, 9999, false, false, false, true);
  EXPECT_EQ(-1000, p.x); EXPECT_EQ(500, p.y);
}

TEST(FloatingBookmarkTest, ResizeKeepsChosenSideAndDefaultIsCompact) {
  auto p = PlaceFloatingBookmarks(850, 100, 100, 500, 0, 0, 1000, 800,
      240, 200, 44, 240, 0, 0, false, true, true, false, true);
  EXPECT_FALSE(p.left);
  EXPECT_EQ(BookmarkFloatDisplay::kIcons, AppSettings().bookmark_float_display);
}

TEST(TarouPanelTest, BookmarksTakePriorityOnlyOnTheirOwnSide) {
  const TarouDockRect owner{600, 100, 400, 700}, work{0, 0, 1800, 1000};
  for (bool left : {false, true}) {
    const TarouDockRect bookmark{left ? 550 : 1000, 100, 50, 400};
    const auto same = PlaceTarouPanel(owner, work, bookmark, 320, 500, 20, left, false);
    EXPECT_EQ(left ? 230 : 1050, same.x);
    EXPECT_EQ(120, same.y);
    const auto other = PlaceTarouPanel(owner, work, bookmark, 320, 500, 20, !left, false);
    EXPECT_EQ(left ? 1000 : 280, other.x);
  }
}

TEST(TarouPanelTest, ExpansionKeepsBookmarksBetweenOwnerAndTarou) {
  for (int width : {44, 80, 160, 240}) {
    const auto left = PlaceTarouPanel({600, 100, 400, 700}, {0, 0, 1800, 1000},
        {600 - width, 100, width, 400}, 320, 500, 0, true, false);
    EXPECT_EQ(600 - width, left.x + 320);
    const auto right = PlaceTarouPanel({600, 100, 400, 700}, {0, 0, 1800, 1000},
        {1000, 100, width, 400}, 320, 500, 0, false, false);
    EXPECT_EQ(1000 + width, right.x);
  }
}

TEST(TarouPanelTest, AutoFlipUsesFreeSpaceWithoutCoveringGame) {
  const auto flipped = PlaceTarouPanel({100, 100, 400, 700}, {0, 0, 1200, 1000},
      {500, 100, 50, 300}, 320, 500, 0, true, true);
  EXPECT_FALSE(flipped.left);
  EXPECT_EQ(550, flipped.x);
  const auto locked = PlaceTarouPanel({100, 100, 400, 700}, {0, 0, 1200, 1000},
      {}, 320, 500, 0, true, false);
  EXPECT_EQ(-220, locked.x);
  const auto tight = PlaceTarouPanel({10, 100, 780, 700}, {0, 0, 800, 1000},
      {}, 320, 500, 0, true, true);
  EXPECT_TRUE(tight.left ? tight.x + 320 <= 10 : tight.x >= 790);
}

TEST(TarouPanelTest, UndockedBookmarksDoNotCreateAGap) {
  const auto placed = PlaceTarouPanel({-800, 100, 400, 700}, {-1600, 0, 1600, 1000},
      {-900, 100, 50, 300}, 320, 500, 9999, true, false);
  EXPECT_EQ(-1120, placed.x);
  EXPECT_EQ(300, placed.y);
}

TEST(MobageNavigationTest, PreservesSignedUrlsAcrossPaymentSteps) {
  const std::string query = "?id_token=synthetic%2Btoken%2F%3D&state=a+b#end";
  for (const auto* path : {"_connect_session_gateway", "_coin_buy", "_connect_login"}) {
    EXPECT_EQ("https://www.mbga.jp/" + std::string(path) + query,
              SecureMobageNavigationUrl("http://www.mbga.jp/" + std::string(path) + query));
  }
  EXPECT_EQ("https://WWW.MBGA.JP/", SecureMobageNavigationUrl("HTTP://WWW.MBGA.JP/"));
}

TEST(MobageNavigationTest, ExcludesOtherOrigins) {
  for (const auto* url : {"https://www.mbga.jp/_coin_buy", "http://www.mbga.jp:8080/",
                         "http://www.mbga.jp:80/", "http://user@www.mbga.jp/",
                         "http://www.mbga.jp.evil.test/", "http://mbga.jp/",
                         "http://evil.test/?next=http://www.mbga.jp/", ""}) {
    EXPECT_TRUE(SecureMobageNavigationUrl(url).empty());
  }
}

}  // namespace
}  // namespace grancypher
