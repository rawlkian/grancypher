// Copyright 2026 Grancypher. All rights reserved.
//
// 把宿主书签树镜像成 Chromium 原生书签文件（Default/Bookmarks）。
//
// ===========================================================================
// 为什么需要镜像
// ===========================================================================
//
// 宿主自己的书签是 BookmarkStore（settings/bookmarks.json），但扩展的
// `chrome.bookmarks` 读的是 Chromium 的 BookmarkModel。两者本来毫无关系：
// 扩展拿到空树，看不到用户在书签栏里收藏的地址。
//
// 旧版在 WebView2 里用注入脚本把 chrome.bookmarks 转发给宿主
// （ExtensionBookmarksScript）；CEF 没有 Bookmarks CDP 域，也没有在运行时
// 重载 BookmarkModel 的入口，所以这里改用更直接的办法：在 CEF 初始化前
// 把宿主书签写成 Chromium 能解码的 Default/Bookmarks。
//
// ===========================================================================
// 边界
// ===========================================================================
//
// * 只镜像「宿主 → 原生」的读方向。旧版的桥接本身也是只读的：
//   create/update/move/remove 一律报 "read-only"。
// * BookmarkModel 启动时读一次文件，运行中不会重读。因此运行期新增/修改的
//   书签要下次启动才对扩展可见；见 qt_main.cc 的接线注释。
// * 原生 ID 必须是数字字符串，宿主 ID 是 32 位十六进制 GUID，无法直接复用。
//   这里按数组顺序分配稳定数字 ID（从 4 起，1/2 留给 bar/other），
//   扩展拿到的 ID 与宿主的 GUID 不同，但树结构、标题、地址和同级顺序一致。
// * BookmarkCodec 会校验 checksum，但实测（CEF 156）校验不通过仍照常解码，
//   退出时再由内核写回正确值。这里填全零，避免自己实现 MD5 编码。

#ifndef GRANCYPHER_CORE_BOOKMARK_NATIVE_MIRROR_H_
#define GRANCYPHER_CORE_BOOKMARK_NATIVE_MIRROR_H_

#include <string>
#include <vector>

#include "grancypher/core/app_settings.h"

namespace grancypher {

// 生成 Chromium `Default/Bookmarks` 的 JSON 文本。
//
// 顶层书签、父级缺失/非文件夹/成环的项都挂到书签栏（与旧版桥接一致），
// 同级顺序严格按 |bookmarks| 的数组顺序。重复 ID 只保留第一条。
bool BuildNativeBookmarkMirror(const std::vector<Bookmark>& bookmarks,
                               std::string* json,
                               std::string* error);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_BOOKMARK_NATIVE_MIRROR_H_
