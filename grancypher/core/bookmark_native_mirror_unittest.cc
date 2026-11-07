// Copyright 2026 Grancypher. All rights reserved.
//
// 原生书签镜像单测。
//
// 镜像错了不会崩，只会让扩展看到错的树：缺项、顺序乱、父子颠倒，
// 或者坏数据把宿主带进无界递归。这里逐条钉住。

#include "grancypher/core/bookmark_native_mirror.h"

#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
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

base::Value::Dict Build(const std::vector<Bookmark>& bookmarks) {
  std::string json;
  std::string error;
  EXPECT_TRUE(BuildNativeBookmarkMirror(bookmarks, &json, &error)) << error;
  auto parsed = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  EXPECT_TRUE(parsed.has_value());
  return parsed.value_or(base::Value::Dict());
}

const base::Value::List& BarChildren(const base::Value::Dict& document) {
  static const base::Value::List kEmpty;
  const base::Value::Dict* roots = document.FindDict("roots");
  if (roots == nullptr) {
    return kEmpty;
  }
  const base::Value::Dict* bar = roots->FindDict("bookmark_bar");
  if (bar == nullptr) {
    return kEmpty;
  }
  const base::Value::List* children = bar->FindList("children");
  return children == nullptr ? kEmpty : *children;
}

std::string NameAt(const base::Value::List& list, std::size_t index) {
  const base::Value::Dict& node = list[index].GetDict();
  const std::string* name = node.FindString("name");
  return name == nullptr ? std::string() : *name;
}

std::string IdOf(const base::Value::Dict& node) {
  const std::string* id = node.FindString("id");
  return id == nullptr ? std::string() : *id;
}

}  // namespace

TEST(BookmarkNativeMirrorTest, EmptyStoreStillWritesAllRoots) {
  base::Value::Dict document = Build({});
  const base::Value::Dict* roots = document.FindDict("roots");
  ASSERT_NE(roots, nullptr);
  EXPECT_TRUE(document.FindString("checksum") != nullptr);
  EXPECT_EQ(document.FindInt("version"), 1);

  const base::Value::Dict* bar = roots->FindDict("bookmark_bar");
  ASSERT_NE(bar, nullptr);
  EXPECT_EQ(IdOf(*bar), "1");
  EXPECT_EQ(*bar->FindString("name"), "Grancypher");
  ASSERT_NE(bar->FindList("children"), nullptr);
  EXPECT_TRUE(bar->FindList("children")->empty());

  const base::Value::Dict* other = roots->FindDict("other");
  ASSERT_NE(other, nullptr);
  EXPECT_EQ(IdOf(*other), "2");
  ASSERT_NE(other->FindList("children"), nullptr);
  EXPECT_TRUE(other->FindList("children")->empty());

  // Chromium 的 BookmarkCodec 缺 synced 根会整份解码失败，模型回落成空树。
  const base::Value::Dict* synced = roots->FindDict("synced");
  ASSERT_NE(synced, nullptr);
  EXPECT_EQ(IdOf(*synced), "3");
  ASSERT_NE(synced->FindList("children"), nullptr);
  EXPECT_TRUE(synced->FindList("children")->empty());
}

TEST(BookmarkNativeMirrorTest, MirrorsHierarchyAndSiblingOrder) {
  base::Value::Dict document = Build({
      MakeUrl("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "", "Top"),
      MakeFolder("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "", "Folder"),
      MakeUrl("cccccccccccccccccccccccccccccccc",
              "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "Child"),
  });
  const base::Value::List& bar = BarChildren(document);
  ASSERT_EQ(bar.size(), 2u);
  EXPECT_EQ(NameAt(bar, 0), "Top");
  EXPECT_EQ(NameAt(bar, 1), "Folder");

  const base::Value::Dict& folder = bar[1].GetDict();
  EXPECT_EQ(IdOf(folder), "5");
  const base::Value::List* children = folder.FindList("children");
  ASSERT_NE(children, nullptr);
  ASSERT_EQ(children->size(), 1u);
  EXPECT_EQ(NameAt(*children, 0), "Child");
  EXPECT_EQ(*(*children)[0].GetDict().FindString("url"),
            "https://gbf.example/cccccccccccccccccccccccccccccccc");
  EXPECT_EQ(*(*children)[0].GetDict().FindString("type"), "url");  // ID 按数组顺序从 4 起；GUID 由 32 位十六进制 ID 直接切分。
  EXPECT_EQ(IdOf(bar[0].GetDict()), "4");
  EXPECT_EQ(*bar[0].GetDict().FindString("guid"),
            "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa");
}

TEST(BookmarkNativeMirrorTest, MissingOrNonFolderParentFallsBackToBar) {
  base::Value::Dict document = Build({
      MakeUrl("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
              "ffffffffffffffffffffffffffffffff", "Orphan"),
      MakeUrl("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "", "ParentUrl"),
      MakeUrl("cccccccccccccccccccccccccccccccc",
              "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "ChildOfUrl"),
  });
  const base::Value::List& bar = BarChildren(document);
  ASSERT_EQ(bar.size(), 3u);
  EXPECT_EQ(NameAt(bar, 0), "Orphan");
  EXPECT_EQ(NameAt(bar, 1), "ParentUrl");
  EXPECT_EQ(NameAt(bar, 2), "ChildOfUrl");
}

TEST(BookmarkNativeMirrorTest, CyclesAreBrokenAndTerminate) {
  base::Value::Dict document = Build({
      MakeFolder("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                 "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "A"),
      MakeFolder("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
                 "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "B"),
      MakeUrl("cccccccccccccccccccccccccccccccc",
              "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "Downstream"),
  });
  const base::Value::List& bar = BarChildren(document);
  ASSERT_EQ(bar.size(), 3u);
  EXPECT_EQ(NameAt(bar, 0), "A");
  EXPECT_EQ(NameAt(bar, 1), "B");
  EXPECT_EQ(NameAt(bar, 2), "Downstream");
}

TEST(BookmarkNativeMirrorTest, DuplicateIdsKeepFirstOnly) {
  base::Value::Dict document = Build({
      MakeUrl("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "", "First"),
      MakeUrl("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "", "Second"),
  });
  const base::Value::List& bar = BarChildren(document);
  ASSERT_EQ(bar.size(), 1u);
  EXPECT_EQ(NameAt(bar, 0), "First");
}

TEST(BookmarkNativeMirrorTest, NonHexIdGetsStableGuid) {
  base::Value::Dict first = Build({MakeUrl("legacy-id", "", "Old")});
  base::Value::Dict second = Build({MakeUrl("legacy-id", "", "Old")});
  const base::Value::List& bar = BarChildren(first);
  ASSERT_EQ(bar.size(), 1u);
  const std::string* guid = bar[0].GetDict().FindString("guid");
  ASSERT_NE(guid, nullptr);
  EXPECT_EQ(guid->size(), 36u);
  EXPECT_EQ(*guid, *BarChildren(second)[0].GetDict().FindString("guid"));
}

}  // namespace grancypher
