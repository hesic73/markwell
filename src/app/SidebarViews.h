#pragma once

#include <QColor>
#include <QTreeView>
#include <QTreeWidget>

namespace ot {

/// Colours of the sidebar's lists, from the theme.
struct SidebarColors {
    QColor text;      // the current entry
    QColor muted;     // the others
    QColor current;   // background of the current entry
    QColor bar;       // the bar at the left of the current file
    QColor hover;
};

/// The file tree as Typora draws it: grey names, and the open file on a
/// band across the whole width with a bar at its left edge.
class FileTree : public QTreeView
{
    Q_OBJECT

public:
    explicit FileTree(QWidget *parent = nullptr);
    void setColors(const SidebarColors &colors);

protected:
    void drawRow(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const override;

private:
    SidebarColors m_colors;
};

/// The outline: flat unless folding is turned on, the current heading in bold.
class OutlineTree : public QTreeWidget
{
    Q_OBJECT

public:
    explicit OutlineTree(QWidget *parent = nullptr);
    void setColors(const SidebarColors &colors);
    void setCollapsible(bool on);
    bool isCollapsible() const { return m_collapsible; }

protected:
    void drawRow(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const override;

private:
    SidebarColors m_colors;
    bool m_collapsible = false;
};

} // namespace ot
