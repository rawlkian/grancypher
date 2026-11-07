#ifndef ELAWORKSPACE_ELAWIDGETTOOLS_ELAFLUENTICON_H_
#define ELAWORKSPACE_ELAWIDGETTOOLS_ELAFLUENTICON_H_

// Grancypher 本地扩展：把 Ela 的图标从 ElaAwesome（FontAwesome 子集）
// 换成 Windows 原生的 Fluent 图标字体。
//
// 为什么这么做：ElaAwesome 的图标是 FontAwesome 风格（实心、圆润），
// 和 Windows 11 的 Fluent 线性图标放在一起风格打架。而 Fluent 图标
// 字体是系统自带的，不需要打包任何资源，也不增加体积。
//
// 字体选择顺序：
//   1. Segoe Fluent Icons —— Windows 11 自带，就是系统设置/资源管理器用的那套
//   2. Segoe MDL2 Assets  —— Windows 10 自带，是 Fluent 的前身
// 两者的**常用码位完全一致**（Fluent 是 MDL2 的超集，只在 E9xx 以上新增），
// 所以同一张映射表在 Win10 / Win11 上都能用。
//
// 都找不到时 IsAvailable() 返回 false，调用方必须回退到原来的 ElaAwesome，
// 否则图标会变成方框。

#include <QColor>
#include <QFont>
#include <QString>
#include <QRectF>
class QPainter;

#include "ElaWidgetToolsDef.h"

namespace ElaFluentIcon {

// 图标字体族名。系统里一个都没有时返回空字符串。
QString FontFamily();

// 有没有可用的 Fluent 字体。
bool IsAvailable();

// ElaIconType → Fluent 码位。没收录的返回 0（调用方应回退）。
char16_t GlyphFor(ElaIconType::IconName icon);

// Shared resolution for buttons, menu glyphs and QIcon generation.
QFont FontFor(ElaIconType::IconName icon, int pixelSize);
QChar SymbolFor(ElaIconType::IconName icon);

// Original legacy vector contours, without a font or added outline stroke.
bool PaintLegacyTool(QPainter& painter, ElaIconType::IconName icon,
                     const QRectF& bounds, const QColor& color,
                     bool unpinned = false);

// 直接按码位取。宿主自己要用图标时从这里拿，别硬写十六进制。
namespace Glyph {
// 导航
constexpr char16_t kGlobalNav = 0xE700;   // 汉堡菜单
constexpr char16_t kBack = 0xE72B;
constexpr char16_t kForward = 0xE72A;
constexpr char16_t kUp = 0xE74A;
constexpr char16_t kHome = 0xE80F;
constexpr char16_t kRefresh = 0xE72C;
constexpr char16_t kChevronLeft = 0xE76B;
constexpr char16_t kChevronRight = 0xE76C;
constexpr char16_t kChevronDown = 0xE70D;
constexpr char16_t kChevronUp = 0xE70E;
constexpr char16_t kMore = 0xE712;

// 窗口
constexpr char16_t kChromeMinimize = 0xE921;
constexpr char16_t kChromeMaximize = 0xE922;
constexpr char16_t kChromeRestore = 0xE923;
constexpr char16_t kChromeClose = 0xE8BB;
constexpr char16_t kCancel = 0xE711;
constexpr char16_t kPin = 0xE718;
constexpr char16_t kUnpin = 0xE77A;

// 内容
constexpr char16_t kFavoriteStar = 0xE734;
constexpr char16_t kFavoriteStarFill = 0xE735;
constexpr char16_t kSettings = 0xE713;
constexpr char16_t kAdd = 0xE710;
constexpr char16_t kDelete = 0xE74D;
constexpr char16_t kEdit = 0xE70F;
constexpr char16_t kFolder = 0xE8B7;
constexpr char16_t kSave = 0xE74E;
constexpr char16_t kOpenFile = 0xE8E5;
constexpr char16_t kGlobe = 0xE774;
constexpr char16_t kSync = 0xE895;
constexpr char16_t kDownload = 0xE896;
constexpr char16_t kSearch = 0xE721;
constexpr char16_t kInfo = 0xE946;
constexpr char16_t kWarning = 0xE7BA;
constexpr char16_t kAccept = 0xE8FB;
}  // namespace Glyph

}  // namespace ElaFluentIcon

#endif  // ELAWORKSPACE_ELAWIDGETTOOLS_ELAFLUENTICON_H_
