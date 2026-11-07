#ifndef ELAWORKSPACE_ELAWIDGETTOOLS_ELAICONBUTTON_H_
#define ELAWORKSPACE_ELAWIDGETTOOLS_ELAICONBUTTON_H_

#include <QPushButton>

#include "ElaWidgetToolsDef.h"
#include "ElaWidgetToolsExport.h"
#include "ElaPropertyMacro.h"
class ElaIconButtonPrivate;
class ELA_EXPORT ElaIconButton : public QPushButton
{
    Q_OBJECT
    ELA_PIMPL_Q(ElaIconButton)
    ELA_PROPERTY_Q_H(int, BorderRadius)
    ELA_PROPERTY_Q_H(qreal, Opacity);
    ELA_PROPERTY_Q_H(QColor, LightHoverColor);
    ELA_PROPERTY_Q_H(QColor, DarkHoverColor);
    ELA_PROPERTY_Q_H(QColor, LightIconColor);
    ELA_PROPERTY_Q_H(QColor, DarkIconColor);
    ELA_PROPERTY_Q_H(QColor, LightHoverIconColor);
    ELA_PROPERTY_Q_H(QColor, DarkHoverIconColor);
    ELA_PROPERTY_Q_H(bool, IsSelected);

public:
    ElaIconButton(const QPixmap& pix, QWidget* parent = nullptr);
    ElaIconButton(ElaIconType::IconName awesome, QWidget* parent = nullptr);
    ElaIconButton(ElaIconType::IconName awesome, int pixelSize, QWidget* parent = nullptr);
    ElaIconButton(ElaIconType::IconName awesome, int pixelSize, int fixedWidth, int fixedHeight, QWidget* parent = nullptr);
    ~ElaIconButton();
    void setAwesome(ElaIconType::IconName awesome);
    ElaIconType::IconName getAwesome() const;

    void setPixmap(const QPixmap& pix);

    // Grancypher：改用 Fluent 图标字体（Segoe Fluent Icons / Segoe MDL2
    // Assets）渲染。设成非 0 之后 paintEvent 会忽略 awesome 图标，
    // 但**颜色仍然走原来的 LightIconColor / DarkIconColor / hover 逻辑**，
    // 所以 Dawn/Dusk 切换和悬停高亮都不受影响。
    // 系统里没有 Fluent 字体时自动回退到 ElaAwesome，不会出现方框。
    void setFluentGlyph(char16_t glyph);
    Q_REQUIRED_RESULT char16_t getFluentGlyph() const;

    // Grancypher：图标整体绕中心旋转（角度）。用来让同一个字形表达两种
    // 状态，例如图钉——0° 是斜着（未置顶），-45° 是横着（已置顶）。
    void setGlyphRotation(qreal degrees);

protected:
    virtual bool event(QEvent* event) override;
    virtual void paintEvent(QPaintEvent* event) override;

private:
    void AnimateHighlight();
    char16_t _fluentGlyph{0};
    qreal _glyphRotation{0};
};

#endif // ELAWORKSPACE_ELAWIDGETTOOLS_ELAICONBUTTON_H_
