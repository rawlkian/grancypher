// Copyright 2026 Grancypher. All rights reserved.
//
// 书签图标：文字图标 / 图片 / 文件夹 / 首字。
//
// ===========================================================================
// 来源：旧版两个文件，规则逐条照搬
// ===========================================================================
//
//   Services/BookmarkVisuals.cs    —— 选哪种图标、首字怎么取
//   Services/BookmarkTextIcon.cs   —— 文字图标怎么画
//
// 旧版的文字图标是**光栅**出来的：开一个 96×96 的 DIB，用 GDI 画字，再逐像素
// 把「底色 / 描边 / 字」三层合成成一张 WriteableBitmap。这里不那样做——Qt 的
// 抗锯齿路径足够好，而且光栅一次要多一块 96×96×4 的缓存、缩放时还要重采样。
// 改成直接 QPainter 画，但**所有数值（圆角半径、三种配色的混合系数、字号档位、
// 三字四字的分行位置）全部保持原值**，所以视觉上等价。
//
// 一个细节：旧版描边不是 1px 线，而是「最外 3.5px 向内渐变」——这是为了让
// 96px 的图缩到 16px 时描边还剩半个像素、不至于消失。这里换算成
// `pen = size * 3.5 / 96`，小尺寸下再兜底 1px。
//
// ===========================================================================
// 图标颜色：没挑过色的书签跟随强调色
// ===========================================================================
//
// IconColor 为空、或者正好是旧版写死的默认值 #88AEE0，都表示「没为这条书签
// 单独挑过颜色」——旧版建书签时把**当时**的强调色烤进了数据，改强调色不会回头
// 改这些值。这两种情况在绘制时解析成主题的 PrimaryNormal，所以换强调色以后
// 文字图标 / 文件夹 / 首字三类图标会一起走（首字图标旧版是三档写死的蓝，连
// IconColor 都不看）。
// 唯一被牺牲的档：色板里的「晴空蓝」也是 #88AEE0，强调色不是它时会被带成强调色。
// 换色时不需要额外的重画钩子：ApplyAccentColor 会对所有控件调 update()。
//
// ===========================================================================
// 远程图标（IconSource 是 http/https）
// ===========================================================================
//
// 旧版是 BitmapImage 异步加载。这里用 Qt6Network 异步拉，拉回来存进缓存并
// 通知观察者重画。**观察者用 token 注册/注销**，因为书签栏和悬浮栏会同时存在，
// 而且都可能比这个缓存先销毁——直接存一个 std::function 会在控件析构后回调
// 到野指针。

#ifndef GRANCYPHER_HOST_BOOKMARK_VISUALS_H_
#define GRANCYPHER_HOST_BOOKMARK_VISUALS_H_

#include <functional>
#include <map>
#include <set>
#include <string>

#include <QPixmap>
#include <QRectF>

#include "grancypher/core/app_settings.h"

class QPainter;
class QNetworkAccessManager;

namespace grancypher {

// 旧版 Bookmark.NormalizeIconText：最多保留 4 个「字素」（emoji / 组合字符
// 算一个整体），超出的截掉。
std::string NormalizeIconText(const std::string& text);

// 旧版 BookmarkVisuals.Initials：标题首字。
// CJK / 韩文 / 全角标点 取 1 个字，其余（拉丁字母等）取 2 个。
std::string BookmarkInitials(const std::string& title);

// 图标绘制 + 图片缓存。
//
// 线程安全：只在 UI 线程用。网络回调也回到 UI 线程（QNetworkAccessManager
// 的信号默认在它自己的线程，这里它的线程就是 UI 线程）。
class BookmarkIconCache {
 public:
  BookmarkIconCache();
  ~BookmarkIconCache();

  BookmarkIconCache(const BookmarkIconCache&) = delete;
  BookmarkIconCache& operator=(const BookmarkIconCache&) = delete;

  // 注册「有图标下载完成，该重画了」。返回的 token 用于注销。
  int AddObserver(std::function<void()> callback);
  void RemoveObserver(int token);

  // 把 |bookmark| 的图标画进 |rect|（按短边居中成正方形）。
  // |dark| 是当前的明暗主题，决定文字图标 / 首字图标的三档配色方向。
  void Paint(QPainter* painter, const QRectF& rect, const Bookmark& bookmark,
             bool dark);

 private:
  // IconSource 指向的图。远程图没下载完时返回空。
  QPixmap SourcePixmap(const std::string& source);
  void RequestRemote(const std::string& url);
  void NotifyObservers();

  QNetworkAccessManager* network_ = nullptr;
  std::map<std::string, QPixmap> images_;
  std::set<std::string> pending_;   // 已发起、还没回来的 URL
  std::set<std::string> failed_;    // 拉失败过，别无限重试
  std::map<int, std::function<void()>> observers_;
  int next_observer_id_ = 1;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_BOOKMARK_VISUALS_H_
