#include "MenuStyle.h"

#include <QAction>
#include <QApplication>
#include <QEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionMenuItem>

namespace ot {

namespace {

constexpr char ContextProperty[] = "otContextMenu";

MenuStyle::Colors &currentColors()
{
    static MenuStyle::Colors colors;
    return colors;
}

/// Measurements of Typora's menus, in pixels.
struct Metrics {
    int row;
    int separator;
    int inset;        // text from the left edge
    int checkedInset; // text from the left edge when the menu has ticks
    int tick;         // tick from the left edge
    int right;        // shortcut or arrow from the right edge
    int radius;
    int fontPixels;
};

constexpr Metrics BarMetrics{33, 17, 20, 48, 22, 20, 8, 15};
constexpr Metrics ContextMetrics{28, 9, 24, 32, 12, 16, 5, 13};

const Metrics &metricsFor(const QWidget *widget)
{
    return MenuStyle::isContextMenu(widget) ? ContextMetrics : BarMetrics;
}

/// Moves a menu so that its panel, not the shadow around it, lines up with
/// where Qt meant to put it. Done on Show, which comes before the window is
/// mapped, so it works for Wayland popups too.
class ShadowOffset : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::Show)
            return false;
        auto *menu = qobject_cast<QMenu *>(watched);
        if (!menu || !menu->isWindow())
            return false;
        QMenu *parentMenu = nullptr;
        for (QObject *object : menu->menuAction()->associatedObjects()) {
            if (auto *candidate = qobject_cast<QMenu *>(object); candidate && candidate->isVisible())
                parentMenu = candidate;
        }
        constexpr int s = MenuStyle::ShadowSize;
        if (parentMenu) {
            // A submenu: let its panel touch its parent's.
            const bool right = menu->x() >= parentMenu->x();
            menu->move(menu->pos() + QPoint(right ? -2 * s + 2 : 2 * s - 2, 0));
        } else {
            menu->move(menu->pos() - QPoint(s, s));
        }
        return false;
    }
};

} // namespace

MenuStyle::MenuStyle()
    : QProxyStyle()
{
}

void MenuStyle::install()
{
    if (qobject_cast<MenuStyle *>(QApplication::style()))
        return;
    QApplication::setStyle(new MenuStyle);
}

void MenuStyle::setColors(const Colors &colors)
{
    currentColors() = colors;
}

const MenuStyle::Colors &MenuStyle::colors()
{
    return currentColors();
}

void MenuStyle::markContextMenu(QMenu *menu)
{
    menu->setProperty(ContextProperty, true);
}

bool MenuStyle::isContextMenu(const QWidget *widget)
{
    // Submenus made with QMenu::addMenu() are children of their menu.
    for (const QWidget *w = widget; w && qobject_cast<const QMenu *>(w); w = w->parentWidget()) {
        if (w->property(ContextProperty).toBool())
            return true;
    }
    return false;
}

void MenuStyle::polish(QWidget *widget)
{
    QProxyStyle::polish(widget);
    if (auto *menu = qobject_cast<QMenu *>(widget)) {
        // Round corners and a shadow need a see-through window.
        menu->setAttribute(Qt::WA_TranslucentBackground);
        menu->setWindowFlag(Qt::FramelessWindowHint);
        menu->setWindowFlag(Qt::NoDropShadowWindowHint);
        QFont font = menu->font();
        font.setPixelSize(metricsFor(menu).fontPixels);
        menu->setFont(font);
        static ShadowOffset *offset = new ShadowOffset(qApp);
        menu->removeEventFilter(offset);
        menu->installEventFilter(offset);
    }
}

int MenuStyle::styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                         QStyleHintReturn *returnData) const
{
    switch (hint) {
    case SH_UnderlineShortcut:
        // Typora never underlines mnemonics; Alt still works.
        return 0;
    case SH_Menu_Scrollable:
        return 1;
    case SH_MenuBar_AltKeyNavigation:
        return 1;
    default:
        return QProxyStyle::styleHint(hint, option, widget, returnData);
    }
}

int MenuStyle::pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const
{
    switch (metric) {
    case PM_MenuPanelWidth:
        return qobject_cast<const QMenu *>(widget) ? ShadowSize : QProxyStyle::pixelMetric(metric, option, widget);
    case PM_MenuHMargin:
        return 0;
    case PM_MenuVMargin:
        return isContextMenu(widget) ? 4 : 6;
    case PM_SubMenuOverlap:
        return 0;
    case PM_MenuDesktopFrameWidth:
        return 0;
    default:
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
}

QSize MenuStyle::sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &size,
                                  const QWidget *widget) const
{
    if (type != CT_MenuItem)
        return QProxyStyle::sizeFromContents(type, option, size, widget);
    const auto *item = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
    if (!item)
        return QProxyStyle::sizeFromContents(type, option, size, widget);
    const Metrics &m = metricsFor(widget);
    if (item->menuItemType == QStyleOptionMenuItem::Separator)
        return QSize(20, m.separator);
    const QFontMetrics fm(item->font);
    int width = (item->menuHasCheckableItems ? m.checkedInset : m.inset)
        + fm.horizontalAdvance(item->text.section(QLatin1Char('\t'), 0, 0).remove(QLatin1Char('&'))) + m.right;
    if (item->reservedShortcutWidth > 0)
        width += 36 + item->reservedShortcutWidth;
    if (item->menuItemType == QStyleOptionMenuItem::SubMenu)
        width += 28;
    return QSize(width, m.row);
}

void MenuStyle::drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                              const QWidget *widget) const
{
    if (element == PE_FrameMenu && qobject_cast<const QMenu *>(widget))
        return;
    if (element != PE_PanelMenu || !qobject_cast<const QMenu *>(widget)) {
        QProxyStyle::drawPrimitive(element, option, painter, widget);
        return;
    }
    const Colors &c = currentColors();
    const Metrics &m = metricsFor(widget);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setCompositionMode(QPainter::CompositionMode_Source);
    painter->fillRect(option->rect, Qt::transparent);
    painter->setCompositionMode(QPainter::CompositionMode_SourceOver);
    const QRectF panel = QRectF(option->rect).adjusted(ShadowSize, ShadowSize, -ShadowSize, -ShadowSize);
    // A soft shadow, a little below the panel: rings that fade outwards.
    painter->setPen(Qt::NoPen);
    for (int i = ShadowSize; i >= 1; --i) {
        QColor ring = c.shadow;
        const qreal fade = 1.0 - qreal(i) / (ShadowSize + 1);
        ring.setAlphaF(c.shadow.alphaF() * fade * fade / 3.0);
        painter->setBrush(ring);
        painter->drawRoundedRect(panel.adjusted(-i, -i + 2, i, i + 2), m.radius + i, m.radius + i);
    }
    painter->setBrush(c.panel);
    QColor edge = c.text;
    edge.setAlphaF(0.08);
    painter->setPen(QPen(edge, 1));
    painter->drawRoundedRect(panel.adjusted(0.5, 0.5, -0.5, -0.5), m.radius, m.radius);
    painter->restore();
}

void MenuStyle::drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                            const QWidget *widget) const
{
    if (element == CE_MenuEmptyArea && qobject_cast<const QMenu *>(widget))
        return;
    const auto *item = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
    if (element != CE_MenuItem || !item || !qobject_cast<const QMenu *>(widget)) {
        QProxyStyle::drawControl(element, option, painter, widget);
        return;
    }
    const Colors &c = currentColors();
    const Metrics &m = metricsFor(widget);
    const QRect r = item->rect;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    if (item->menuItemType == QStyleOptionMenuItem::Separator) {
        painter->setPen(QPen(c.separator, 1));
        const qreal y = r.top() + r.height() / 2 + 0.5;
        painter->drawLine(QPointF(r.left(), y), QPointF(r.right() + 1, y));
        painter->restore();
        return;
    }
    if (item->menuItemType == QStyleOptionMenuItem::EmptyArea) {
        painter->restore();
        return;
    }

    const bool enabled = item->state & State_Enabled;
    const bool selected = (item->state & State_Selected) && enabled;
    if (selected)
        painter->fillRect(r, c.hover);
    const QColor textColor = enabled ? c.text : c.disabled;

    // A tick for what is chosen, or the action's icon in the same place.
    const bool checkable = item->checkType != QStyleOptionMenuItem::NotCheckable;
    if (checkable && item->checked) {
        QPainterPath tick;
        const qreal x = r.left() + m.tick;
        const qreal y = r.top() + r.height() / 2.0;
        tick.moveTo(x, y);
        tick.lineTo(x + 3.5, y + 3.5);
        tick.lineTo(x + 10, y - 4);
        painter->setPen(QPen(textColor, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(tick);
    } else if (!item->icon.isNull()) {
        const int side = 16;
        const QRect iconRect(r.left() + m.tick - 2, r.top() + (r.height() - side) / 2, side, side);
        item->icon.paint(painter, iconRect, Qt::AlignCenter, enabled ? QIcon::Normal : QIcon::Disabled);
    }

    const int left = r.left() + (item->menuHasCheckableItems ? m.checkedInset : m.inset);
    const int right = r.right() - m.right;
    const QString label = item->text.section(QLatin1Char('\t'), 0, 0);
    const QString shortcut = item->text.section(QLatin1Char('\t'), 1);
    painter->setFont(item->font);
    const int flags = Qt::AlignVCenter | Qt::TextSingleLine | Qt::TextHideMnemonic;
    painter->setPen(textColor);
    painter->drawText(QRect(left, r.top(), right - left, r.height()), flags | Qt::AlignLeft, label);
    if (!shortcut.isEmpty()) {
        painter->setPen(enabled ? c.shortcut : c.disabled);
        painter->drawText(QRect(left, r.top(), right - left + 1, r.height()), flags | Qt::AlignRight, shortcut);
    }
    if (item->menuItemType == QStyleOptionMenuItem::SubMenu) {
        // A thin chevron, as in Typora's menu bar; context menus use a small triangle.
        const qreal x = right - 2;
        const qreal y = r.top() + r.height() / 2.0;
        if (MenuStyle::isContextMenu(widget)) {
            QPainterPath arrow;
            arrow.moveTo(x - 1, y - 3.5);
            arrow.lineTo(x + 2.5, y);
            arrow.lineTo(x - 1, y + 3.5);
            arrow.closeSubpath();
            painter->setPen(Qt::NoPen);
            painter->setBrush(textColor);
            painter->drawPath(arrow);
        } else {
            painter->setPen(QPen(enabled ? c.shortcut : c.disabled, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->drawPolyline(QList<QPointF>{{x - 2, y - 4}, {x + 2, y}, {x - 2, y + 4}});
        }
    }
    painter->restore();
}

} // namespace ot
