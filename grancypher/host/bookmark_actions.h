// Copyright 2026 Grancypher. All rights reserved.
//
// 书签的交互动作：右键菜单、文件夹弹出菜单、编辑对话框。
//
// 书签栏（内嵌 Top/Bottom）、悬浮栏、以及后面的书签管理器窗口都要用同一套，
// 所以从这里出，不要在各自的控件里各写一份——旧版这三处的菜单项就是共用
// CreateBookmarkContextMenu 的。
//
// 菜单项与旧版一致：
//   编辑书签
//   以当前页面替换 / 在新弹窗中打开 / 在新窗口中打开（文件夹没有）
//   从侧边栏隐藏
//   ─────
//   删除书签

#ifndef GRANCYPHER_HOST_BOOKMARK_ACTIONS_H_
#define GRANCYPHER_HOST_BOOKMARK_ACTIONS_H_

#include <functional>
#include <string>

#include <QPoint>
#include <QSize>

#include "grancypher/core/app_settings.h"

class QWidget;
class QMenu;

namespace grancypher {
class BookmarkIconCache;
void SetBookmarkMenuIconCache(BookmarkIconCache* cache);

class BookmarkStore;

// 菜单定位：菜单内容建好后按**实际尺寸**算左上角。调用方拿 QSize 再决定
// 往哪边弹，不会因为固定假设的宽度在菜单旁边留出一段空隙。
using MenuPlacement = std::function<QPoint(const QSize& popup_size)>;

// 就地编辑一个书签。返回 true 表示用户点了保存并且已经写进 |store|。
bool EditBookmarkDialog(QWidget* parent, Bookmark* bookmark);

// 「编辑书签」改由书签管理器（C8）接管。不设置时退回 EditBookmarkDialog。
// 旧版右键「编辑书签」就是 OpenBookmarkManager(bookmark)，不是就地对话框。
void SetBookmarkEditHandler(std::function<void(const std::string& id)> handler);

// 溢出菜单末尾的「管理书签…」。不设置时不显示该项。
void SetBookmarkManagerHandler(std::function<void()> handler);

// 溢出菜单顶部的「收藏当前页面」。不设置时不显示该项。
void SetBookmarkAddHandler(std::function<void()> handler);
void SetBookmarkOpenHandler(std::function<void(const std::string&, bool popup)> handler);
void AddBookmarkOpenActions(QMenu* menu, BookmarkStore* store, const std::string& id);

// 右键菜单。|current_url| 为空表示当前没有可用的页面地址（「替换」置灰）。
// |on_changed| 在书签真的被改动之后调，调用方负责落盘 + 重建界面。
// |on_closed| 在菜单收起时调（悬浮栏用它维持「菜单开着别收面板」）。
void ShowBookmarkContextMenu(
    QWidget* anchor,
    const QPoint& global,
    BookmarkStore* store,
    const std::string& bookmark_id,
    const std::function<std::string()>& current_url,
    const std::function<void()>& on_changed,
    const std::function<void()>& on_closed = {});

// 文件夹的层级弹出菜单。子文件夹 → 子菜单，书签 → 导航。
void ShowBookmarkFolderMenu(
    QWidget* anchor,
    const QPoint& global,
    BookmarkStore* store,
    const std::string& folder_id,
    const std::function<void(const std::string& url)>& navigate,
    const std::function<void()>& on_closed = {});
void ShowBookmarkFolderMenu(
    QWidget* anchor,
    const MenuPlacement& place,
    BookmarkStore* store,
    const std::string& folder_id,
    const std::function<void(const std::string& url)>& navigate,
    const std::function<void()>& on_closed = {});

// 「更多书签」用：跳过前 |skip| 条，把剩下的平铺成菜单。
void ShowBookmarkOverflowMenu(
    QWidget* anchor,
    const QPoint& global,
    BookmarkStore* store,
    int skip,
    const std::function<void(const std::string& url)>& navigate,
    const std::function<void()>& on_closed = {});
void ShowBookmarkOverflowMenu(
    QWidget* anchor,
    const MenuPlacement& place,
    BookmarkStore* store,
    int skip,
    const std::function<void(const std::string& url)>& navigate,
    const std::function<void()>& on_closed = {});

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_BOOKMARK_ACTIONS_H_
