#include "ElaTextPrivate.h"

#include "ElaText.h"
#include "ElaTheme.h"
#include <QTimer>
ElaTextPrivate::ElaTextPrivate(QObject* parent)
    : QObject{parent}
{
}

ElaTextPrivate::~ElaTextPrivate()
{
}

void ElaTextPrivate::onThemeChanged(ElaThemeType::ThemeMode themeMode)
{
    Q_Q(ElaText);
    _themeMode = themeMode;
    QPalette palette = q->palette();
    // Grancypher：允许宿主把单个 ElaText 固定成一种颜色（标题栏强调色）。
    // 普通文本没有这个属性，仍走主题色。
    const QVariant override = q->property("GrancypherTextColor");
    const QColor color = override.isValid() && override.value<QColor>().isValid()
                             ? override.value<QColor>()
                             : ElaThemeColor(_themeMode, BasicText);
    palette.setColor(QPalette::Text, color);
    palette.setColor(QPalette::WindowText, color);
    q->setPalette(palette);
}
