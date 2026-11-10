#include "ElaFluentIcon.h"

#include <QFontInfo>
#include <QPainter>
#include "ElaLegacyToolPaths.h"

namespace ElaFluentIcon {

bool PaintLegacyTool(QPainter& painter, ElaIconType::IconName icon,
                     const QRectF& bounds, const QColor& color, bool unpinned)
{
    const bool forward = icon == ElaIconType::ArrowRight;
    const QPainterPath path = unpinned && icon == ElaIconType::Thumbtack
        ? UnpinnedToolPath() : LegacyToolPath(forward ? ElaIconType::ArrowLeft : icon);
    if (path.isEmpty()) return false;
    const QRectF source = path.boundingRect();
    // 「收藏当前页」的轮廓是书签主体加右上方徽标。按自身包围盒缩放会把
    // 书签主体压小、整体挤向左下，和旁边的普通书签对不齐；这里统一以
    // 普通书签的轮廓作为缩放与对齐基准，徽标允许略微出框。
    const QRectF reference = icon == ElaIconType::Star
        ? LegacyToolPath(ElaIconType::BookBookmark).boundingRect() : source;
    // The open-in-new-window square has more visual mass than the adjacent
    // rounded tools. Apply optical sizing without shrinking its hit target.
    const qreal opticalScale = icon == ElaIconType::WindowRestore ? 0.92 : 1.0;
    const qreal scale = opticalScale * qMin(bounds.width() / reference.width(), bounds.height() / reference.height());
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(bounds.center());
    painter.scale(forward ? -scale : scale, scale);
    painter.translate(-reference.center());
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawPath(path);
    painter.restore();
    return true;
}

QString FontFamily()
{
    // 只解析一次：QFontInfo 会实例化平台字体引擎，反复调有开销。
    static const QString family = [] {
        const char* candidates[] = {"Segoe Fluent Icons", "Segoe MDL2 Assets"};
        for (const char* candidate : candidates)
        {
            const QString name = QString::fromLatin1(candidate);
            // 字体不存在时 QFontInfo 会返回回退字体的族名，所以要比较族名，
            // 不能只看 QFont 是否"有效"——QFont 永远有效。
            if (QFontInfo(QFont(name)).family().compare(name, Qt::CaseInsensitive) == 0)
            {
                return name;
            }
        }
        return QString();
    }();
    return family;
}

bool IsAvailable()
{
    return !FontFamily().isEmpty();
}

char16_t GlyphFor(ElaIconType::IconName icon)
{
    using namespace Glyph;
    switch (icon)
    {
    // ---- 导航 ----
    case ElaIconType::Bars:
        return kGlobalNav;
    case ElaIconType::ArrowLeft:
        return kBack;
    case ElaIconType::ArrowRight:
        return kForward;
    case ElaIconType::ArrowUp:
        return kChevronUp;
    case ElaIconType::ArrowDown:
        return kChevronDown;
    case ElaIconType::ArrowRotateRight:
        return kRefresh;
    case ElaIconType::House:
        return kHome;
    case ElaIconType::AngleLeft:
        return kChevronLeft;
    case ElaIconType::AngleRight:
        return kChevronRight;
    case ElaIconType::AngleDown:
    case ElaIconType::ChevronDown:
        return kChevronDown;
    case ElaIconType::AngleUp:
        return kChevronUp;
    case ElaIconType::Ellipsis:
        return kMore;

    // ---- 窗口按钮 ----
    case ElaIconType::Xmark:
        return kChromeClose;
    case ElaIconType::Dash:
        return kChromeMinimize;
    case ElaIconType::Square:
        return kChromeMaximize;
    case ElaIconType::WindowRestore:
        return kChromeRestore;
    case ElaIconType::Sidebar:
        return 0xE8A0; // OpenPane
    case ElaIconType::Split:
        return 0xE89A; // TwoPage: side-by-side views
    case ElaIconType::MoonStars:
        return 0xE708; // QuietHours
    case ElaIconType::Thumbtack:
        return kPin;

    // ---- 内容 ----
    case ElaIconType::Star:
        return kFavoriteStar;
    case ElaIconType::Gear:
        return kSettings;
    case ElaIconType::GearComplex:
        return kSettings;
    case ElaIconType::PuzzlePiece:
        return 0xE71B; // Extension（拼图块）
    case ElaIconType::Plus:
        return kAdd;
    case ElaIconType::Minus:
        return 0xE738; // Remove
    case ElaIconType::Trash:
        return kDelete;
    case ElaIconType::Pen:
        return kEdit;
    case ElaIconType::Folder:
        return kFolder;
    case ElaIconType::FloppyDisk:
        return kSave;
    case ElaIconType::Globe:
        return kGlobe;
    // 竖栏「重新适配游戏画面」：Segoe 没有 Crop，用 FitPage 表达「内容贴合窗口」。
    // Fluent 字体缺失时 ElaIconButton 回退到 ElaAwesome，那份字体里 0xEBB6 正是裁切图标。
    case ElaIconType::Crop:
        return 0xE9A6; // FitPage
    case ElaIconType::Rotate:
        return kRefresh;
    case ElaIconType::Download:
        return kDownload;
    case ElaIconType::MagnifyingGlass:
        return kSearch;
    case ElaIconType::CircleInfo:
        return kInfo;
    case ElaIconType::TriangleExclamation:
        return kWarning;
    case ElaIconType::Check:
        return kAccept;
    case ElaIconType::HouseChimney:
        return kHome;

    default:
        return 0;
    }
}

QFont FontFor(ElaIconType::IconName icon, int pixelSize)
{
    QFont font(GlyphFor(icon) != 0 && IsAvailable()
                   ? FontFamily() : QStringLiteral("ElaAwesome"));
    font.setPixelSize(pixelSize);
    font.setWeight(QFont::Normal);
    return font;
}

QChar SymbolFor(ElaIconType::IconName icon)
{
    const char16_t glyph = GlyphFor(icon);
    return QChar(glyph != 0 && IsAvailable() ? glyph : static_cast<char16_t>(icon));
}

}  // namespace ElaFluentIcon
