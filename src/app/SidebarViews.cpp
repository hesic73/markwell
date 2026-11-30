#include "SidebarViews.h"

#include <QHeaderView>
#include <QPainter>

namespace ot {

namespace {

/// Typora marks rows across the whole sidebar, not from the indentation on.
QStyleOptionViewItem paintBand(QPainter *painter, const QStyleOptionViewItem &option, const QWidget *viewport,
                               const SidebarColors &colors, bool current, bool bar)
{
    const QRect band(0, option.rect.top(), viewport->width(), option.rect.height());
    if (current && colors.current.isValid()) {
        painter->fillRect(band, colors.current);
        if (bar)
            painter->fillRect(QRect(0, band.top(), 4, band.height()), colors.bar);
    } else if (option.state & QStyle::State_MouseOver) {
        painter->fillRect(band, colors.hover);
    }
    QStyleOptionViewItem plain = option;
    plain.state &= ~(QStyle::State_Selected | QStyle::State_MouseOver | QStyle::State_HasFocus);
    plain.palette.setColor(QPalette::Text, current ? colors.text : colors.muted);
    plain.palette.setColor(QPalette::WindowText, current ? colors.text : colors.muted);
    return plain;
}

} // namespace

FileTree::FileTree(QWidget *parent)
    : QTreeView(parent)
{
    setObjectName(QStringLiteral("fileTree"));
    header()->hide();
    setFrameShape(QFrame::NoFrame);
    setAnimated(true);
    setIndentation(16);
    setMouseTracking(true);
    setUniformRowHeights(true);
    setFocusPolicy(Qt::NoFocus);
    // The current entry is drawn by drawRow(); Qt's selection would paint over it.
    setSelectionMode(QAbstractItemView::NoSelection);
    QFont small = font();
    small.setPixelSize(14);
    setFont(small);
}

void FileTree::setColors(const SidebarColors &colors)
{
    m_colors = colors;
    viewport()->update();
}

void FileTree::drawRow(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const bool current = index.row() == currentIndex().row() && index.parent() == currentIndex().parent()
        && currentIndex().isValid();
    QTreeView::drawRow(painter, paintBand(painter, option, viewport(), m_colors, current, true), index);
}

void FileTree::drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const
{
    // A small chevron for folders, in the names' grey.
    if (!model() || !model()->hasChildren(index))
        return;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(m_colors.muted, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF c(rect.right() - 7, rect.center().y() + 0.5);
    if (isExpanded(index))
        painter->drawPolyline(QList<QPointF>{c + QPointF(-3.5, -1.5), c + QPointF(0, 2), c + QPointF(3.5, -1.5)});
    else
        painter->drawPolyline(QList<QPointF>{c + QPointF(-1.5, -3.5), c + QPointF(2, 0), c + QPointF(-1.5, 3.5)});
    painter->restore();
}

OutlineTree::OutlineTree(QWidget *parent)
    : QTreeWidget(parent)
{
    setObjectName(QStringLiteral("outline"));
    setHeaderHidden(true);
    setFrameShape(QFrame::NoFrame);
    setIndentation(14);
    setRootIsDecorated(false);
    setItemsExpandable(false);
    setMouseTracking(true);
    setUniformRowHeights(true);
    setFocusPolicy(Qt::NoFocus);
    // The current entry is drawn by drawRow(); Qt's selection would paint over it.
    setSelectionMode(QAbstractItemView::NoSelection);
    QFont small = font();
    small.setPixelSize(14);
    setFont(small);
}

void OutlineTree::setColors(const SidebarColors &colors)
{
    m_colors = colors;
    viewport()->update();
}

void OutlineTree::setCollapsible(bool on)
{
    m_collapsible = on;
    setRootIsDecorated(on);
    setItemsExpandable(on);
    expandAll();
    viewport()->update();
}

void OutlineTree::drawRow(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    // The heading the caret is under is bold; no band, as in Typora.
    const bool current = index.row() == currentIndex().row() && index.parent() == currentIndex().parent()
        && currentIndex().isValid();
    SidebarColors colors = m_colors;
    colors.current = QColor();
    colors.muted = colors.text;
    QStyleOptionViewItem plain = paintBand(painter, option, viewport(), colors, current, false);
    plain.font.setBold(current);
    QTreeWidget::drawRow(painter, plain, index);
}

void OutlineTree::drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const
{
    if (!m_collapsible || !model()->hasChildren(index))
        return;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(m_colors.muted, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF c(rect.right() - 6, rect.center().y() + 0.5);
    if (isExpanded(index))
        painter->drawPolyline(QList<QPointF>{c + QPointF(-3.5, -1.5), c + QPointF(0, 2), c + QPointF(3.5, -1.5)});
    else
        painter->drawPolyline(QList<QPointF>{c + QPointF(-1.5, -3.5), c + QPointF(2, 0), c + QPointF(-1.5, 3.5)});
    painter->restore();
}

} // namespace ot
