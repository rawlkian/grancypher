#include "ElaComboBoxPrivate.h"
#include "ElaComboBox.h"
#include "ElaTheme.h"
#include <QLineEdit>
ElaComboBoxPrivate::ElaComboBoxPrivate(QObject* parent)
    : QObject{parent}
{
}

ElaComboBoxPrivate::~ElaComboBoxPrivate()
{
}

void ElaComboBoxPrivate::onThemeChanged(ElaThemeType::ThemeMode themeMode)
{
    Q_Q(ElaComboBox);
    _themeMode = themeMode;
    // 构造里的 setStyle() 会让 Qt 按当时的主题重解析并定住控件自己的调色板，
    // 之后换主题传不进来。Qt 画 ClearType 文字的混色底色正是从这个调色板取
    // 的：定住的浅色配上新主题的亮字，笔画中心被算成和背景同色，只剩一圈边
    // 缘——运行中切明暗后下拉框的字变成空心就是这个。按当前主题重铺一遍。
    QPalette palette = q->palette();
    palette.setColor(QPalette::Window, ElaThemeColor(_themeMode, WindowBase));
    palette.setColor(QPalette::Base, ElaThemeColor(_themeMode, BasicBase));
    palette.setColor(QPalette::Button, ElaThemeColor(_themeMode, BasicBase));
    palette.setColor(QPalette::Text, ElaThemeColor(_themeMode, BasicText));
    palette.setColor(QPalette::WindowText, ElaThemeColor(_themeMode, BasicText));
    palette.setColor(QPalette::ButtonText, ElaThemeColor(_themeMode, BasicText));
    palette.setColor(QPalette::PlaceholderText, _themeMode == ElaThemeType::Light ? QColor(0x00, 0x00, 0x00, 128) : QColor(0xBA, 0xBA, 0xBA));
    q->setPalette(palette);
    auto lineEdit = q->lineEdit();
    if (lineEdit)
    {
        lineEdit->setPalette(palette);
    }
}
