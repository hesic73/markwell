#include "WordCountPopover.h"

#include <QGridLayout>
#include <QLabel>
#include <QScreen>

namespace markwell {

WordCountPopover::WordCountPopover(QWidget *parent)
    : QFrame(parent, Qt::Popup)
{
    setObjectName(QStringLiteral("wordCount"));
    m_grid = new QGridLayout(this);
    m_grid->setContentsMargins(0, 8, 0, 8);
    m_grid->setHorizontalSpacing(18);
    m_grid->setVerticalSpacing(4);
    setTheme(EditorTheme::github());
}

void WordCountPopover::setTheme(const EditorTheme &theme)
{
    m_theme = theme;
    const QColor panel = theme.dark ? theme.sidebarBackground : QColor(Qt::white);
    const QColor muted = theme.dark ? theme.muted : QColor(0x77, 0x77, 0x77);
    setStyleSheet(QStringLiteral("#wordCount { background: %1; border: 1px solid %2; }"
                                 "#wordCount QLabel { color: %3; font-size: 13px; background: transparent; }"
                                 "#wordCount QLabel#countHeading { color: %4; font-size: 12px; padding-left: 20px; }"
                                 "#wordCount QLabel#countNumber { padding-left: 28px; }"
                                 "#wordCount QLabel#countLabel { padding-right: 16px; }"
                                 "#wordCount QFrame#countLine { background: %2; max-height: 1px; min-height: 1px; }")
                      .arg(panel.name(), theme.border.name(), theme.text.name(), muted.name()));
    rebuild();
}

void WordCountPopover::setCounts(const Counts &counts)
{
    m_counts = counts;
    rebuild();
}

void WordCountPopover::rebuild()
{
    while (QLayoutItem *item = m_grid->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    int row = 0;
    const auto heading = [&](const QString &text) {
        auto *label = new QLabel(text);
        label->setObjectName(QStringLiteral("countHeading"));
        m_grid->addWidget(label, row++, 0, 1, 2);
        auto *line = new QFrame;
        line->setObjectName(QStringLiteral("countLine"));
        m_grid->addWidget(line, row++, 0, 1, 2);
    };
    const auto line = [&](int number, const QString &text, const QString &name) {
        auto *value = new QLabel(QLocale().toString(number));
        value->setObjectName(QStringLiteral("countNumber"));
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        value->setProperty("countName", name);
        auto *label = new QLabel(text);
        label->setObjectName(QStringLiteral("countLabel"));
        m_grid->addWidget(value, row, 0);
        m_grid->addWidget(label, row++, 1);
    };
    heading(tr("Total"));
    line(m_counts.minutes, tr("Minutes"), QStringLiteral("Minutes"));
    line(m_counts.lines, tr("Lines"), QStringLiteral("Lines"));
    line(m_counts.words, tr("Words"), QStringLiteral("Words"));
    line(m_counts.characters, tr("Characters"), QStringLiteral("Characters"));
    if (m_counts.selection) {
        m_grid->addItem(new QSpacerItem(0, 8), row++, 0);
        heading(tr("In Selection"));
        line(m_counts.selectedWords, tr("Words"), QStringLiteral("SelectionWords"));
        line(m_counts.selectedCharacters, tr("Characters"), QStringLiteral("SelectionCharacters"));
    }
    adjustSize();
}

QString WordCountPopover::value(const QString &label, bool selection) const
{
    const QString name = selection ? QStringLiteral("Selection") + label : label;
    for (QLabel *value : findChildren<QLabel *>(QStringLiteral("countNumber"))) {
        if (value->property("countName").toString() == name)
            return value->text();
    }
    return {};
}

void WordCountPopover::popUp(QWidget *anchor)
{
    adjustSize();
    const QPoint corner = anchor->mapToGlobal(QPoint(anchor->width(), 0));
    move(corner - QPoint(width(), height() + 4));
    show();
}

} // namespace markwell
