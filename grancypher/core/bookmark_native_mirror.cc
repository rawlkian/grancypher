// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/core/bookmark_native_mirror.h"

#include <cstdio>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "base/json/json_writer.h"
#include "base/values.h"

namespace grancypher {
namespace {

// 旧版书签没有创建时间；Chrome 时间从 1601 年起算，这里用固定值，
// 保证镜像内容稳定（getRecent 在旧版桥接里本来就是不支持的）。
constexpr char kChromeTime[] = "13300000000000000";
// 见头文件：校验和只影响 BookmarkCodec 的变更标记，CEF 156 实测照常加载。
constexpr char kPlaceholderChecksum[] = "00000000000000000000000000000000";

bool IsHex(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
         (c >= 'A' && c <= 'F');
}

// 32 位十六进制（旧版 Guid.NewGuid().ToString("N")）直接切成 UUID；
// 手改过的非十六进制 ID 用 FNV-1a 生成稳定的替代 GUID。
std::string GuidFromId(const std::string& id) {
  std::string hex;
  if (id.size() == 32) {
    bool all_hex = true;
    for (char c : id) {
      if (!IsHex(c)) {
        all_hex = false;
        break;
      }
    }
    if (all_hex) {
      hex = id;
    }
  }
  if (hex.empty()) {
    std::uint64_t first = 1469598103934665603ULL;
    std::uint64_t second = 1099511628211ULL;
    for (unsigned char c : id) {
      first = (first ^ c) * 1099511628211ULL;
      second = (second ^ c) * 1469598103934665603ULL;
    }
    char buffer[33] = {};
    std::snprintf(buffer, sizeof(buffer), "%016llx%016llx",
                  static_cast<unsigned long long>(first),
                  static_cast<unsigned long long>(second));
    hex = buffer;
  }
  return hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) +
         "-" + hex.substr(16, 4) + "-" + hex.substr(20, 12);
}

base::Value::Dict MakeNode(const Bookmark& bookmark,
                           const std::string& native_id) {
  base::Value::Dict node;
  node.Set("date_added", kChromeTime);
  node.Set("date_last_used", "0");
  node.Set("guid", GuidFromId(bookmark.id));
  node.Set("id", native_id);
  node.Set("name", bookmark.title);
  if (bookmark.is_folder) {
    node.Set("date_modified", kChromeTime);
    node.Set("type", "folder");
  } else {
    node.Set("type", "url");
    node.Set("url", bookmark.url);
    node.Set("visit_count", 0);
  }
  return node;
}

base::Value::Dict MakeRootFolder(const char* native_id,
                                 const char* guid,
                                 const char* name) {
  base::Value::Dict folder;
  folder.Set("date_added", kChromeTime);
  folder.Set("date_last_used", "0");
  folder.Set("date_modified", kChromeTime);
  folder.Set("guid", guid);
  folder.Set("id", native_id);
  folder.Set("name", name);
  folder.Set("type", "folder");
  return folder;
}

}  // namespace

bool BuildNativeBookmarkMirror(const std::vector<Bookmark>& bookmarks,
                               std::string* json,
                               std::string* error) {
  if (json == nullptr) {
    if (error != nullptr) {
      *error = "缺少输出参数";
    }
    return false;
  }

  // 第一条同 ID 的记录胜出；空 ID 无法建立父子关系，直接跳过。
  std::unordered_map<std::string, std::size_t> index_by_id;
  std::vector<std::size_t> ordered;
  ordered.reserve(bookmarks.size());
  for (std::size_t i = 0; i < bookmarks.size(); ++i) {
    const std::string& id = bookmarks[i].id;
    if (id.empty() || index_by_id.count(id) != 0) {
      continue;
    }
    index_by_id.emplace(id, i);
    ordered.push_back(i);
  }

  // 原生 ID：1 = 书签栏，2 = 其他书签，3 = 移动端书签（Chromium 的
  // BookmarkCodec 要求三个根都在，缺一个就整份文件解码失败），
  // 宿主节点从 4 起按数组顺序。
  std::unordered_map<std::string, std::string> native_id;
  native_id.reserve(ordered.size());
  for (std::size_t position = 0; position < ordered.size(); ++position) {
    native_id.emplace(bookmarks[ordered[position]].id,
                      std::to_string(position + 4));
  }

  // 每条记录的有效父级（宿主节点 ID；空串表示挂到书签栏）。
  std::unordered_map<std::string, std::string> effective_parent;
  for (std::size_t i : ordered) {
    const Bookmark& bookmark = bookmarks[i];
    std::string parent;
    if (bookmark.parent_id) {
      auto found = index_by_id.find(*bookmark.parent_id);
      if (found != index_by_id.end() &&
          bookmarks[found->second].is_folder) {
        // 沿祖先链检查环。环里和环下游的项都降级到书签栏，
        // 与旧版 ExtensionBookmarks 的处理一致。
        std::unordered_set<std::string> seen{bookmark.id};
        const Bookmark* cursor = &bookmarks[found->second];
        bool cyclic = false;
        while (cursor != nullptr) {
          if (!seen.insert(cursor->id).second) {
            cyclic = true;
            break;
          }
          if (!cursor->parent_id) {
            break;
          }
          auto up = index_by_id.find(*cursor->parent_id);
          if (up == index_by_id.end()) {
            break;
          }
          cursor = &bookmarks[up->second];
        }
        if (!cyclic) {
          parent = bookmarks[found->second].id;
        }
      }
    }
    effective_parent.emplace(bookmark.id, parent);
  }

  std::unordered_map<std::string, std::vector<std::string>> children;
  for (std::size_t i : ordered) {
    const std::string& id = bookmarks[i].id;
    children[effective_parent[id]].push_back(id);
  }

  std::unordered_map<std::string, const Bookmark*> by_id;
  by_id.reserve(ordered.size());
  for (std::size_t i : ordered) {
    by_id.emplace(bookmarks[i].id, &bookmarks[i]);
  }

  // 有效父级图已经无环，这里仍然带 visited 兜底，避免坏数据把宿主带进
  // 无界递归。
  std::unordered_set<std::string> emitted;
  const auto emit = [&](const std::string& id, auto&& self) -> base::Value::Dict {
    const Bookmark* bookmark = by_id.at(id);
    base::Value::Dict node = MakeNode(*bookmark, native_id.at(id));
    if (bookmark->is_folder) {
      base::Value::List list;
      auto found = children.find(id);
      if (found != children.end()) {
        for (const std::string& child : found->second) {
          if (emitted.insert(child).second) {
            list.Append(self(child, self));
          }
        }
      }
      node.Set("children", std::move(list));
    }
    return node;
  };

  base::Value::List bar_children;
  auto top = children.find(std::string());
  if (top != children.end()) {
    for (const std::string& id : top->second) {
      if (emitted.insert(id).second) {
        bar_children.Append(emit(id, emit));
      }
    }
  }

  base::Value::Dict bar =
      MakeRootFolder("1", "00000000-0000-4000-8000-000000000001", "Grancypher");
  bar.Set("children", std::move(bar_children));
  base::Value::Dict other = MakeRootFolder(
      "2", "00000000-0000-4000-8000-000000000002", "Other bookmarks");
  other.Set("children", base::Value::List());
  base::Value::Dict synced = MakeRootFolder(
      "3", "00000000-0000-4000-8000-000000000003", "Mobile bookmarks");
  synced.Set("children", base::Value::List());

  base::Value::Dict roots;
  roots.Set("bookmark_bar", std::move(bar));
  roots.Set("other", std::move(other));
  roots.Set("synced", std::move(synced));

  base::Value::Dict document;
  document.Set("checksum", kPlaceholderChecksum);
  document.Set("roots", std::move(roots));
  document.Set("version", 1);

  if (!base::JSONWriter::WriteWithOptions(
          document, base::JSONWriter::OPTIONS_PRETTY_PRINT, json)) {
    if (error != nullptr) {
      *error = "序列化原生书签失败";
    }
    return false;
  }
  return true;
}

}  // namespace grancypher
