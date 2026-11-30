#pragma once

#include <QColor>
#include <QProxyStyle>

class QMenu;

namespace ot {

/// Menus drawn as Typora draws them: no mnemonic underlines, a light panel
/// with rounded corners and a soft shadow, roomy rows, grey shortcuts. Menus
/// from the menu bar use larger rows than context menus, which are marked
/// with markContextMenu().
class MenuStyle : public QProxyStyle
{
    Q_OBJECT

public:
    struct Colors {
        QColor panel{0xfa, 0xfa, 0xfa};
        QColor text{0x33, 0x33, 0x33};
        QColor disabled{0xb0, 0xb0, 0xb0};
        QColor shortcut{0x77, 0x77, 0x77};
        QColor hover{0xe8, 0xe8, 0xe8};
        QColor separator{0xe1, 0xe1, 0xe1};
        QColor shadow{0, 0, 0, 60};
    };

    /// Installs the style for the whole application, once.
    static void install();
    static void setColors(const Colors &colors);
    static const Colors &colors();
    /// Context menus are smaller: 13 px text in 28 px rows.
    static void markContextMenu(QMenu *menu);
    static bool isContextMenu(const QWidget *widget);

    /// Room around the panel for its shadow.
    static constexpr int ShadowSize = 8;

    void polish(QWidget *widget) override;
    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                  QStyleHintReturn *returnData) const override;
    int pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const override;
    QSize sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &size,
                           const QWidget *widget) const override;
    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget) const override;
    void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                     const QWidget *widget) const override;

private:
    MenuStyle();
};

} // namespace ot
