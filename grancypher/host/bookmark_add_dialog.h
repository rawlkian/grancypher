// Copyright 2026 Grancypher. All rights reserved.
//
// 「收藏当前页面」的轻量对话框。
//
// 旧版点星标会开书签管理器并带一个草稿；对「存一下这个页面」这种高频小动作
// 来说，整扇管理器太重（还要重建树、加载图标、切编辑区）。这里只问三件事：
// 名称、网址、放哪个文件夹，外加「显示在侧边栏」，保存即写进 BookmarkStore。
//
// 与书签管理器的关系：管理器仍然是完整编辑器；这里保存后走同一个
// SetBookmarkChangedCallback → 落盘 + 重建书签栏，不产生第二份数据源。

#ifndef GRANCYPHER_HOST_BOOKMARK_ADD_DIALOG_H_
#define GRANCYPHER_HOST_BOOKMARK_ADD_DIALOG_H_

#include <string>

class QWidget;

namespace grancypher {

class BookmarkStore;

// 返回 true 表示用户点了「收藏」，并且已经通过 store->Add 写入 |store|。
// 新书签不写图标底色，留空表示跟随当前强调色（见 bookmark_visuals.h）。
// |created_id| 可选，返回新书签的 id。
struct BookmarkCreationOptions {
  bool folder = false;
  bool manager = false;
  std::string parent_id;
};

bool ShowAddBookmarkDialog(QWidget* parent,
                           BookmarkStore* store,
                           const std::string& title,
                           const std::string& url,
                           std::string* created_id = nullptr,
                           const BookmarkCreationOptions& options = {});

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_BOOKMARK_ADD_DIALOG_H_
