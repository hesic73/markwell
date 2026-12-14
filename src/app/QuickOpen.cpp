#include "QuickOpen.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace markwell {

namespace {

/// Higher is a better match. 0 means the name does not contain the query.
int nameScore(const QString &name, const QString &query)
{
    if (query.isEmpty())
        return 1;
    const QString folded = name.toLower();
    const QString needle = query.toLower();
    const int at = folded.indexOf(needle);
    if (at >= 0) {
        // A contiguous match outranks any scattered one, and an earlier one
        // outranks a later one. Matching the whole stem ranks highest.
        int score = 2000 - int(at);
        if (at == 0)
            score += 400;
        const bool stem = folded.size() == needle.size()
            || (folded.size() > needle.size() && folded.at(needle.size()) == QLatin1Char('.'));
        if (at == 0 && stem)
            score += 400;
        return score;
    }
    int score = 100;
    int from = 0;
    int run = 0;
    for (const QChar c : needle) {
        const int found = folded.indexOf(c, from);
        if (found < 0)
            return 0;
        if (found == from) {
            ++run;
            score += 8 + run * 4;
        } else {
            run = 0;
            score += 1;
            if (found == 0 || !folded.at(found - 1).isLetterOrNumber())
                score += 6;
        }
        from = found + 1;
    }
    return score;
}

QString directoryLabel(const QString &path)
{
    const QFileInfo info(path);
    QString name = info.dir().dirName();
    if (name.isEmpty() || name == QLatin1String("."))
        name = info.absolutePath();
    if (!name.endsWith(QLatin1Char('/')))
        name += QLatin1Char('/');
    return name;
}

class MatchDelegate : public QStyledItemDelegate
{
public:
    explicit MatchDelegate(QObject *parent)
        : QStyledItemDelegate(parent)
    {
    }

    void setColors(const QColor &panel, const QColor &text, const QColor &muted, const QColor &selected)
    {
        m_panel = panel;
        m_text = text;
        m_muted = muted;
        m_selected = selected;
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHint(QPainter::TextAntialiasing);
        // Opaque fills: a translucent highlight would show the light viewport through a dark theme.
        const bool selected = option.state & QStyle::State_Selected;
        painter->fillRect(option.rect, selected ? m_selected : m_panel);
        const QRect text = option.rect.adjusted(12, 4, -12, -4);
        QFont nameFont = option.font;
        nameFont.setPixelSize(14);
        painter->setFont(nameFont);
        painter->setPen(m_text);
        painter->drawText(QRect(text.left(), text.top(), text.width(), 18), Qt::AlignLeft | Qt::AlignVCenter,
                          index.data(Qt::DisplayRole).toString());
        QFont dirFont = option.font;
        dirFont.setPixelSize(11);
        painter->setFont(dirFont);
        painter->setPen(m_muted);
        painter->drawText(QRect(text.left(), text.top() + 18, text.width(), 16), Qt::AlignLeft | Qt::AlignVCenter,
                          index.data(Qt::UserRole + 1).toString());
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return QSize(200, 40); }

private:
    QColor m_panel = QColor(0xfa, 0xfa, 0xfa);
    QColor m_text = QColor(0x33, 0x33, 0x33);
    QColor m_muted = QColor(0x88, 0x88, 0x88);
    QColor m_selected = QColor(0xee, 0xee, 0xee);
};

} // namespace

QList<QuickOpenMatch> filterQuickOpen(const QList<QuickOpenCandidate> &candidates, const QString &query, int limit)
{
    QList<QuickOpenMatch> matches;
    QHash<QString, int> indexOf;
    for (const QuickOpenCandidate &candidate : candidates) {
        if (candidate.path.isEmpty())
            continue;
        const QString name = QFileInfo(candidate.path).fileName();
        const int score = nameScore(name, query);
        if (score <= 0)
            continue;
        const auto known = indexOf.constFind(candidate.path);
        if (known != indexOf.cend()) {
            // The same file from the recent list and the folder: keep one row.
            if (candidate.recent)
                matches[*known].recent = true;
            continue;
        }
        indexOf.insert(candidate.path, int(matches.size()));
        QuickOpenMatch match;
        match.path = candidate.path;
        match.name = name;
        match.directory = directoryLabel(candidate.path);
        match.recent = candidate.recent;
        match.score = score;
        matches.append(match);
    }
    std::stable_sort(matches.begin(), matches.end(), [&query](const QuickOpenMatch &a, const QuickOpenMatch &b) {
        if (query.isEmpty()) {
            // Recent files stay in the order they were opened; the folder's
            // files follow, by name. stable_sort keeps equivalent rows put.
            if (a.recent != b.recent)
                return a.recent;
            if (a.recent)
                return false;
            return a.name.localeAwareCompare(b.name) < 0;
        }
        if (a.score != b.score)
            return a.score > b.score;
        if (a.recent != b.recent)
            return a.recent;
        return a.name.localeAwareCompare(b.name) < 0;
    });
    if (limit >= 0 && matches.size() > limit)
        matches.resize(limit);
    return matches;
}

QuickOpenPopup::QuickOpenPopup(QWidget *parent)
    : QFrame(parent, Qt::Popup)
{
    setObjectName(QStringLiteral("quickOpen"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_query = new QLineEdit;
    m_query->setObjectName(QStringLiteral("quickOpenQuery"));
    m_query->setPlaceholderText(tr("Search by file name"));
    m_query->setClearButtonEnabled(false);
    m_query->setFrame(false);
    m_query->installEventFilter(this);
    m_list = new QListWidget;
    m_list->setObjectName(QStringLiteral("quickOpenList"));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setItemDelegate(new MatchDelegate(m_list));
    layout->addWidget(m_query);
    layout->addWidget(m_list, 1);
    connect(m_query, &QLineEdit::textChanged, this, [this] { rebuild(); });
    connect(m_list, &QListWidget::itemActivated, this, [this] { chooseCurrent(); });
    connect(m_list, &QListWidget::itemClicked, this, [this] { chooseCurrent(); });
    setTheme(m_theme);
}

void QuickOpenPopup::setTheme(const EditorTheme &theme)
{
    m_theme = theme;
    applyTheme();
}

void QuickOpenPopup::applyTheme()
{
    const QColor panel = m_theme.dark ? m_theme.sidebarBackground : QColor(0xfa, 0xfa, 0xfa);
    const QColor text = m_theme.text;
    const QColor muted = m_theme.dark ? m_theme.muted : QColor(0x88, 0x88, 0x88);
    const QColor line = m_theme.dark ? QColor(255, 255, 255, 36) : QColor(0xe5, 0xe5, 0xe5);
    const QColor selected = m_theme.dark ? m_theme.sidebarHover : QColor(0xee, 0xee, 0xee);
    if (auto *delegate = static_cast<MatchDelegate *>(m_list->itemDelegate()))
        delegate->setColors(panel, text, muted, selected);
    // name() drops the alpha, so the border is written on its own.
    setStyleSheet(QStringLiteral("#quickOpen { background: %1; border: 1px solid %2; }"
                                 "#quickOpenQuery { background: %1; color: %3; border: none;"
                                 " border-bottom: 1px solid %2; padding: 8px 12px; font-size: 14px; }"
                                 "#quickOpenList { background: %1; color: %3; border: none; outline: 0; }")
                      .arg(panel.name(), line.name(QColor::HexArgb), text.name()));
}

void QuickOpenPopup::setCandidates(const QList<QuickOpenCandidate> &candidates)
{
    m_candidates = candidates;
    if (isVisible())
        rebuild();
}

void QuickOpenPopup::rebuild()
{
    const QString path = m_list->currentItem() ? m_list->currentItem()->data(Qt::UserRole).toString() : QString();
    m_list->clear();
    const QList<QuickOpenMatch> matches = filterQuickOpen(m_candidates, m_query->text().trimmed());
    int restore = 0;
    for (int i = 0; i < matches.size(); ++i) {
        const QuickOpenMatch &match = matches.at(i);
        auto *item = new QListWidgetItem(match.name);
        item->setData(Qt::UserRole, match.path);
        item->setData(Qt::UserRole + 1, match.directory);
        item->setToolTip(QDir::toNativeSeparators(match.path));
        m_list->addItem(item);
        if (match.path == path)
            restore = i;
    }
    if (m_list->count() > 0)
        m_list->setCurrentRow(restore);
    const int rows = std::max(1, m_list->count());
    m_list->setFixedHeight(std::min(rows, 8) * 40 + 4);
}

void QuickOpenPopup::open(QWidget *anchor)
{
    m_query->clear();
    rebuild();
    setFixedWidth(340);
    adjustSize();
    const QPoint origin = anchor->mapToGlobal(QPoint((anchor->width() - width()) / 2, 10));
    move(origin);
    show();
    m_query->setFocus();
    m_query->selectAll();
}

void QuickOpenPopup::chooseCurrent()
{
    QListWidgetItem *item = m_list->currentItem();
    if (!item)
        return;
    const QString path = item->data(Qt::UserRole).toString();
    if (path.isEmpty())
        return;
    hide();
    emit fileChosen(path);
}

bool QuickOpenPopup::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_query && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Down || key->key() == Qt::Key_Up) {
            if (m_list->count() == 0)
                return true;
            const int delta = key->key() == Qt::Key_Down ? 1 : -1;
            const int row = std::clamp(m_list->currentRow() + delta, 0, m_list->count() - 1);
            m_list->setCurrentRow(row);
            m_list->scrollToItem(m_list->currentItem());
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            chooseCurrent();
            return true;
        }
        if (key->key() == Qt::Key_Escape) {
            hide();
            return true;
        }
    }
    return QFrame::eventFilter(watched, event);
}

void QuickOpenPopup::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        hide();
        return;
    }
    QFrame::keyPressEvent(event);
}

} // namespace markwell
