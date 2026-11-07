// Copyright 2026 Grancypher. All rights reserved.

#include "bookmark_store.h"

#include <algorithm>
#include <functional>
#include <utility>

#include "base/strings/string_util.h"
#include "base/uuid.h"
#include "grancypher/core/url_check.h"

namespace grancypher {
namespace {

std::string TrimAscii(const std::string& input) {
  return std::string(base::TrimWhitespaceASCII(input, base::TRIM_ALL));
}

// Guid.NewGuid().ToString("N")：32 位十六进制，无连字符。
std::string NewId() {
  std::string id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  id.erase(std::remove(id.begin(), id.end(), '-'), id.end());
  return id;
}

void SetError(std::string* error, std::string message) {
  if (error) {
    *error = std::move(message);
  }
}

bool Contains(const std::vector<std::string>& values, const std::string& value) {
  return std::find(values.begin(), values.end(), value) != values.end();
}

}  // namespace

BookmarkStore::BookmarkStore() = default;

BookmarkStore::BookmarkStore(std::vector<Bookmark> bookmarks)
    : bookmarks_(std::move(bookmarks)) {}

void BookmarkStore::Reset(std::vector<Bookmark> bookmarks) {
  bookmarks_ = std::move(bookmarks);
}

const Bookmark* BookmarkStore::Find(const std::string& id) const {
  for (const Bookmark& bookmark : bookmarks_) {
    if (bookmark.id == id) {
      return &bookmark;
    }
  }
  return nullptr;
}

std::vector<const Bookmark*> BookmarkStore::ChildrenOf(
    const std::optional<std::string>& parent_id) const {
  std::vector<const Bookmark*> children;
  // 顺序就是列表顺序，不要排序、不要按标题分组。
  for (const Bookmark& bookmark : bookmarks_) {
    if (bookmark.parent_id == parent_id) {
      children.push_back(&bookmark);
    }
  }
  return children;
}

std::vector<const Bookmark*> BookmarkStore::SidebarBookmarks() const {
  std::vector<const Bookmark*> visible;
  for (const Bookmark& bookmark : bookmarks_) {
    if (bookmark.show_in_sidebar) {
      visible.push_back(&bookmark);
    }
  }
  return visible;
}

std::vector<BookmarkStore::Row> BookmarkStore::FlattenTree() const {
  std::vector<Row> rows;
  // 祖先链只沿当前路径累积，兄弟之间互不影响（旧版每层 new 一个 HashSet）。
  std::vector<std::string> ancestors;

  std::function<void(const std::optional<std::string>&, int)> walk =
      [&](const std::optional<std::string>& parent_id, int depth) {
        for (const Bookmark& bookmark : bookmarks_) {
          if (bookmark.parent_id != parent_id) {
            continue;
          }
          // 数据被外部工具改坏成环时，这里必须刹住，不能无限递归。
          if (Contains(ancestors, bookmark.id)) {
            continue;
          }
          rows.push_back(Row{&bookmark, depth});
          if (!bookmark.is_folder) {
            continue;
          }
          ancestors.push_back(bookmark.id);
          walk(bookmark.id, depth + 1);
          ancestors.pop_back();
        }
      };
  walk(std::nullopt, 0);
  return rows;
}

std::vector<BookmarkStore::Row> BookmarkStore::FlattenFolders() const {
  std::vector<Row> rows;
  std::vector<std::string> ancestors;

  std::function<void(const std::optional<std::string>&, int)> walk =
      [&](const std::optional<std::string>& parent_id, int depth) {
        for (const Bookmark& bookmark : bookmarks_) {
          if (bookmark.parent_id != parent_id || !bookmark.is_folder) {
            continue;
          }
          if (Contains(ancestors, bookmark.id)) {
            continue;
          }
          rows.push_back(Row{&bookmark, depth});
          ancestors.push_back(bookmark.id);
          walk(bookmark.id, depth + 1);
          ancestors.pop_back();
        }
      };
  walk(std::nullopt, 0);
  return rows;
}

bool BookmarkStore::IsDescendantOf(const std::string& candidate_id,
                                   const std::string& ancestor_id) const {
  const Bookmark* candidate = Find(candidate_id);
  if (!candidate) {
    return false;
  }
  std::vector<std::string> visited;
  std::optional<std::string> cursor = candidate->parent_id;
  while (cursor) {
    if (*cursor == ancestor_id) {
      return true;
    }
    // 旧版用 visited.Add 的返回值当循环条件，这里同样防环。
    if (Contains(visited, *cursor)) {
      return false;
    }
    visited.push_back(*cursor);
    const Bookmark* parent = Find(*cursor);
    if (!parent) {
      return false;
    }
    cursor = parent->parent_id;
  }
  return false;
}

BookmarkStore::Diagnostics BookmarkStore::Diagnose() const {
  Diagnostics diagnostics;
  for (size_t i = 0; i < bookmarks_.size(); ++i) {
    const std::string& id = bookmarks_[i].id;
    for (size_t j = 0; j < i; ++j) {
      if (bookmarks_[j].id == id) {
        if (!Contains(diagnostics.duplicate_ids, id)) {
          diagnostics.duplicate_ids.push_back(id);
        }
        break;
      }
    }
    if (bookmarks_[i].parent_id && !Find(*bookmarks_[i].parent_id)) {
      diagnostics.orphan_ids.push_back(id);
    }
    // 沿父链上溯，走回已访问过的节点即成环。
    std::vector<std::string> visited;
    std::optional<std::string> cursor = bookmarks_[i].parent_id;
    while (cursor) {
      if (Contains(visited, *cursor)) {
        diagnostics.cyclic_ids.push_back(id);
        break;
      }
      visited.push_back(*cursor);
      const Bookmark* parent = Find(*cursor);
      if (!parent) {
        break;
      }
      cursor = parent->parent_id;
    }
  }
  return diagnostics;
}

std::string BookmarkStore::Add(const Bookmark& draft, std::string* error) {
  const std::string title = TrimAscii(draft.title);
  if (title.empty()) {
    SetError(error, "名称不能为空。");
    return std::string();
  }
  if (!draft.is_folder && !IsHttpUrl(draft.url)) {
    SetError(error, "请输入有效的 HTTP 或 HTTPS 网址。");
    return std::string();
  }
  if (draft.parent_id && !Find(*draft.parent_id)) {
    SetError(error, "上级文件夹不存在。");
    return std::string();
  }

  Bookmark bookmark = draft;
  bookmark.title = title;
  // 文件夹没有地址（旧版保存时也是 `Url = IsFolder ? "" : url`）。
  if (bookmark.is_folder) {
    bookmark.url.clear();
  }
  bookmark.id = NewId();
  while (Find(bookmark.id)) {
    bookmark.id = NewId();
  }
  const std::string new_id = bookmark.id;
  // 追加到末尾 = 该父级下的最后一项。
  bookmarks_.push_back(std::move(bookmark));
  return new_id;
}

bool BookmarkStore::Update(const std::string& id,
                           const Bookmark& edited,
                           std::string* error) {
  const auto target = std::find_if(
      bookmarks_.begin(), bookmarks_.end(),
      [&id](const Bookmark& bookmark) { return bookmark.id == id; });
  if (target == bookmarks_.end()) {
    SetError(error, "书签不存在。");
    return false;
  }
  const std::string title = TrimAscii(edited.title);
  if (title.empty()) {
    SetError(error, "名称不能为空。");
    return false;
  }
  if (!target->is_folder && !IsHttpUrl(edited.url)) {
    SetError(error, "请输入有效的 HTTP 或 HTTPS 网址。");
    return false;
  }
  if (edited.parent_id) {
    if (*edited.parent_id == id) {
      SetError(error, "不能将文件夹移入自身或下级文件夹。");
      return false;
    }
    if (!Find(*edited.parent_id)) {
      SetError(error, "上级文件夹不存在。");
      return false;
    }
    if (IsDescendantOf(*edited.parent_id, id)) {
      SetError(error, "不能将文件夹移入自身或下级文件夹。");
      return false;
    }
  }

  target->title = title;
  // IsFolder 与 Id 不可通过编辑改变：旧版编辑器里也没有这个开关。
  target->url = target->is_folder ? std::string() : edited.url;
  target->parent_id = edited.parent_id;
  target->show_in_sidebar = edited.show_in_sidebar;
  target->icon_source = edited.icon_source;
  target->icon_text = edited.icon_text;
  target->icon_color = edited.icon_color;
  // 注意：只改 ParentId，不改列表位置——旧版就是这样。
  return true;
}

size_t BookmarkStore::Remove(const std::string& id) {
  if (!Find(id)) {
    return 0;
  }
  std::vector<std::string> remove_ids{id};
  // 旧版是「反复扫，直到集合不再增长」，等价于求传递闭包。深层嵌套必须靠
  // 这个循环，只扫一遍会漏掉三级以下的子孙。
  bool grew = true;
  while (grew) {
    grew = false;
    for (const Bookmark& bookmark : bookmarks_) {
      if (!bookmark.parent_id || Contains(remove_ids, bookmark.id)) {
        continue;
      }
      if (Contains(remove_ids, *bookmark.parent_id)) {
        remove_ids.push_back(bookmark.id);
        grew = true;
      }
    }
  }

  const size_t before = bookmarks_.size();
  bookmarks_.erase(
      std::remove_if(bookmarks_.begin(), bookmarks_.end(),
                     [&remove_ids](const Bookmark& bookmark) {
                       return Contains(remove_ids, bookmark.id);
                     }),
      bookmarks_.end());
  return before - bookmarks_.size();
}

bool BookmarkStore::MovePinned(const std::string& source_id,
                               const std::string& target_id, bool after,
                               std::string* error) {
  auto* source = const_cast<Bookmark*>(Find(source_id));
  if (!source) { SetError(error, "书签不存在。"); return false; }
  if (source_id == target_id) return false;
  if (target_id.empty()) {
    const auto first = std::find_if(bookmarks_.begin(), bookmarks_.end(),
        [&](const Bookmark& b) { return b.id != source_id && b.show_in_sidebar; });
    if (first != bookmarks_.end()) {
      const std::string first_id = first->id;
      return MovePinned(source_id, first_id, false, error);
    }
    Bookmark moved = *source;
    moved.show_in_sidebar = true;
    bookmarks_.erase(std::find_if(bookmarks_.begin(), bookmarks_.end(),
        [&](const Bookmark& b) { return b.id == source_id; }));
    bookmarks_.insert(bookmarks_.begin(), std::move(moved));
    return true;
  }
  if (!Find(target_id)) { SetError(error, "目标书签不存在。"); return false; }
  Bookmark moved = *source;
  moved.show_in_sidebar = true;
  bookmarks_.erase(std::find_if(bookmarks_.begin(), bookmarks_.end(),
      [&](const Bookmark& b) { return b.id == source_id; }));
  auto target = std::find_if(bookmarks_.begin(), bookmarks_.end(),
      [&](const Bookmark& b) { return b.id == target_id; });
  bookmarks_.insert(target + (after ? 1 : 0), std::move(moved));
  return true;
}

bool BookmarkStore::Move(const std::string& source_id,
                         const std::string& target_id,
                         DropPosition position,
                         std::string* error) {
  const auto source = std::find_if(
      bookmarks_.begin(), bookmarks_.end(),
      [&source_id](const Bookmark& bookmark) { return bookmark.id == source_id; });
  if (source == bookmarks_.end()) {
    SetError(error, "书签不存在。");
    return false;
  }
  // 拖到自己身上：静默忽略。
  if (source_id == target_id) {
    return false;
  }
  // 拖进自己的后代：静默忽略（否则会把子树从树上切下来）。
  if (IsDescendantOf(target_id, source_id)) {
    return false;
  }
  const auto target = std::find_if(
      bookmarks_.begin(), bookmarks_.end(),
      [&target_id](const Bookmark& bookmark) { return bookmark.id == target_id; });
  if (target == bookmarks_.end()) {
    SetError(error, "书签不存在。");
    return false;
  }
  if (position == DropPosition::kInside && !target->is_folder) {
    SetError(error, "目标不是文件夹。");
    return false;
  }

  const size_t source_index =
      static_cast<size_t>(source - bookmarks_.begin());
  const size_t target_index_raw =
      static_cast<size_t>(target - bookmarks_.begin());
  const std::optional<std::string> target_parent = target->parent_id;

  Bookmark moved = *source;
  bookmarks_.erase(bookmarks_.begin() + source_index);
  // 旧版是「先 Remove 再 IndexOf(target)」，所以下标要按删除后重算。
  const size_t target_index =
      target_index_raw > source_index ? target_index_raw - 1 : target_index_raw;

  if (position == DropPosition::kInside) {
    moved.parent_id = target_id;
    // 旧版：拖进文件夹的书签一律从侧栏撤下（文件夹里的东西不占侧栏位置）。
    moved.show_in_sidebar = false;
    // 插到目标文件夹之后 = 成为它的第一个子项。
    bookmarks_.insert(bookmarks_.begin() + target_index + 1, moved);
  } else {
    moved.parent_id = target_parent;
    const size_t insert_at =
        target_index + (position == DropPosition::kAfter ? 1 : 0);
    bookmarks_.insert(bookmarks_.begin() + insert_at, moved);
  }
  return true;
}

}  // namespace grancypher
