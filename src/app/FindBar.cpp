#include "FindBar.h"

#include "Icons.h"
#include "MarkdownEditor.h"
#include "SourceEditor.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QTextBlock>
#include <QToolButton>

namespace markwell {

namespace {

constexpr int ModeWidth = 84;

QToolButton *option(QLineEdit *field, const QString &text, const QString &tip)
{
    auto *button = new QToolButton(field);
    button->setText(text);
    button->setToolTip(tip);
    button->setCheckable(true);
    button->setObjectName(QStringLiteral("findOption"));
    button->setFocusPolicy(Qt::NoFocus);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

} // namespace

FindBar::FindBar(MarkdownEditor *editor, QWidget *parent)
    : QWidget(parent)
    , m_editor(editor)
{
    setObjectName(QStringLiteral("findBar"));
    setAttribute(Qt::WA_StyledBackground);
    auto *grid = new QGridLayout(this);
    grid->setContentsMargins(12, 7, 14, 7);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(6);

    // "Search ▾" opens the replace row; on that row "Replace ▴" closes it.
    m_searchMode = new QToolButton;
    m_searchMode->setText(tr("Search") + QStringLiteral(" ▾"));
    m_replaceMode = new QToolButton;
    m_replaceMode->setText(tr("Replace") + QStringLiteral(" ▴"));
    for (QToolButton *mode : {m_searchMode, m_replaceMode}) {
        mode->setObjectName(QStringLiteral("findMode"));
        mode->setAutoRaise(true);
        mode->setFocusPolicy(Qt::NoFocus);
        mode->setCursor(Qt::PointingHandCursor);
    }
    connect(m_searchMode, &QToolButton::clicked, this, [this] { setReplacing(true); });
    connect(m_replaceMode, &QToolButton::clicked, this, [this] { setReplacing(false); });
    auto *searchModeBox = new QWidget;
    searchModeBox->setFixedWidth(ModeWidth);
    auto *searchModeLayout = new QHBoxLayout(searchModeBox);
    searchModeLayout->setContentsMargins(0, 0, 0, 0);
    searchModeLayout->addStretch(1);
    searchModeLayout->addWidget(m_searchMode);
    grid->addWidget(searchModeBox, 0, 0);

    // The options sit inside the search field, at its right end.
    m_find = new QLineEdit;
    m_find->setObjectName(QStringLiteral("findField"));
    m_find->setPlaceholderText(tr("search text"));
    m_case = option(m_find, QStringLiteral("Aa"), tr("Match Case"));
    m_word = option(m_find, QStringLiteral("|ab|"), tr("Whole Word"));
    m_regex = option(m_find, QStringLiteral("(.*)"), tr("Use Regular Expression"));
    auto *inside = new QHBoxLayout(m_find);
    inside->setContentsMargins(0, 3, 4, 3);
    inside->setSpacing(3);
    inside->addStretch(1);
    for (QToolButton *button : {m_case, m_word, m_regex}) {
        inside->addWidget(button);
        connect(button, &QToolButton::toggled, this, &FindBar::search);
    }
    m_find->setTextMargins(0, 0, 96, 0);
    grid->addWidget(m_find, 0, 1);

    auto *controls = new QHBoxLayout;
    controls->setSpacing(4);
    m_up = new QToolButton;
    m_up->setToolTip(tr("Previous (Shift+Enter)"));
    m_down = new QToolButton;
    m_down->setToolTip(tr("Next (Enter)"));
    m_close = new QToolButton;
    m_close->setToolTip(tr("Close (Esc)"));
    for (QToolButton *button : {m_up, m_down, m_close}) {
        button->setAutoRaise(true);
        button->setObjectName(QStringLiteral("findButton"));
        button->setFocusPolicy(Qt::NoFocus);
        button->setIconSize(QSize(16, 16));
    }
    m_count = new QLabel;
    m_count->setObjectName(QStringLiteral("findCount"));
    m_count->setMinimumWidth(64);
    m_count->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    controls->addWidget(m_up);
    controls->addWidget(m_down);
    controls->addWidget(m_count, 1);
    controls->addSpacing(8);
    controls->addWidget(m_close);
    auto *controlsBox = new QWidget;
    controlsBox->setLayout(controls);
    controls->setContentsMargins(0, 0, 0, 0);
    controlsBox->setFixedWidth(170);
    grid->addWidget(controlsBox, 0, 2);

    auto *replaceModeLayout = new QHBoxLayout;
    replaceModeLayout->setContentsMargins(0, 0, 0, 0);
    replaceModeLayout->addStretch(1);
    replaceModeLayout->addWidget(m_replaceMode);
    auto *replaceModeBox = new QWidget;
    replaceModeBox->setFixedWidth(ModeWidth);
    replaceModeBox->setLayout(replaceModeLayout);
    m_replace = new QLineEdit;
    m_replace->setObjectName(QStringLiteral("findField"));
    m_replace->setPlaceholderText(tr("replace with"));
    auto *replaceAllButton = new QToolButton;
    replaceAllButton->setText(tr("All"));
    replaceAllButton->setToolTip(tr("Replace All"));
    auto *replaceButton = new QToolButton;
    replaceButton->setText(tr("Replace"));
    for (QToolButton *button : {replaceAllButton, replaceButton}) {
        button->setAutoRaise(true);
        button->setObjectName(QStringLiteral("findText"));
        button->setFocusPolicy(Qt::NoFocus);
        button->setCursor(Qt::PointingHandCursor);
    }
    auto *replaceButtons = new QHBoxLayout;
    replaceButtons->setContentsMargins(0, 0, 0, 0);
    replaceButtons->addWidget(replaceAllButton);
    replaceButtons->addStretch(1);
    replaceButtons->addWidget(replaceButton);
    auto *replaceButtonsBox = new QWidget;
    replaceButtonsBox->setLayout(replaceButtons);
    replaceButtonsBox->setFixedWidth(170);
    grid->addWidget(replaceModeBox, 1, 0);
    grid->addWidget(m_replace, 1, 1);
    grid->addWidget(replaceButtonsBox, 1, 2);
    m_replaceRow = replaceModeBox;
    m_replaceButtons = replaceButtonsBox;

    connect(m_find, &QLineEdit::textChanged, this, &FindBar::search);
    connect(m_find, &QLineEdit::returnPressed, this, [this] { find(false); });
    connect(m_replace, &QLineEdit::returnPressed, this, &FindBar::replaceOne);
    connect(m_up, &QToolButton::clicked, this, [this] { find(true); });
    connect(m_down, &QToolButton::clicked, this, [this] { find(false); });
    connect(m_close, &QToolButton::clicked, this, &FindBar::close);
    connect(replaceButton, &QToolButton::clicked, this, &FindBar::replaceOne);
    connect(replaceAllButton, &QToolButton::clicked, this, &FindBar::replaceEvery);
    setReplacing(false);
}

void FindBar::setTheme(const EditorTheme &theme)
{
    m_theme = theme;
    const QColor muted = theme.dark ? theme.muted : QColor(0x77, 0x77, 0x77);
    const QColor field = theme.dark ? theme.background.lighter(115) : QColor(Qt::white);
    const QColor line = theme.dark ? theme.border.lighter(140) : QColor(0xcc, 0xcc, 0xcc);
    const QString sheet = QStringLiteral(
        "#findBar { background: %1; border-bottom: 1px solid %2; }"
        "#findBar QLineEdit#findField { background: %3; color: %4; border: 1px solid %5; border-radius: 2px;"
        " padding: 3px 8px; font-size: 13px; min-height: 18px; }"
        "#findBar QLineEdit#findField:focus { border: 1px solid #66afe9; }"
        "#findBar QToolButton#findMode, #findBar QToolButton#findText { color: %4; border: none; padding: 3px 4px;"
        " font-size: 12px; background: transparent; }"
        "#findBar QToolButton#findMode:hover, #findBar QToolButton#findText:hover { color: #4183c4; }"
        "#findBar QToolButton#findButton { border: none; padding: 3px; border-radius: 3px; background: transparent; }"
        "#findBar QToolButton#findButton:hover { background: %6; }"
        "#findBar QToolButton#findOption { color: %7; border: 1px solid transparent; border-radius: 2px;"
        " padding: 0 3px; font-size: 11px; font-weight: bold; background: transparent; }"
        "#findBar QToolButton#findOption:hover { border-color: %5; }"
        "#findBar QToolButton#findOption:checked { color: %4; border: 1px solid %7; background: %6; }"
        "#findBar QLabel#findCount { color: %7; font-size: 12px; }")
                              .arg(theme.background.name(), theme.border.name(), field.name(), theme.text.name(),
                                   line.name(), theme.sidebarHover.name(), muted.name());
    setStyleSheet(sheet);
    m_up->setIcon(menuIcon(QStringLiteral("up"), theme.text));
    m_down->setIcon(menuIcon(QStringLiteral("down"), theme.text));
    m_close->setIcon(menuIcon(QStringLiteral("close"), theme.text, 14));
}

void FindBar::setReplacing(bool on)
{
    m_searchMode->setVisible(!on);
    m_replaceRow->setVisible(on);
    m_replace->setVisible(on);
    m_replaceButtons->setVisible(on);
    if (on && isVisible())
        m_replace->setFocus();
}

bool FindBar::isReplacing() const
{
    return m_replace->isVisibleTo(this);
}

void FindBar::setSourceEditor(SourceEditor *source)
{
    m_source = source;
    if (isVisible())
        search();
}

void FindBar::open(bool replace)
{
    setReplacing(replace);
    show();
    QString selected = m_source ? m_source->textCursor().selectedText() : m_editor->selectedMarkdown();
    if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator) && !selected.contains(QLatin1Char('\n')))
        m_find->setText(selected);
    m_find->setFocus();
    m_find->selectAll();
    search();
}

void FindBar::next()
{
    if (!isVisible())
        open(false);
    find(false);
}

void FindBar::previous()
{
    if (!isVisible())
        open(false);
    find(true);
}

void FindBar::search()
{
    MarkdownEditor::FindOptions options;
    options.caseSensitive = m_case->isChecked();
    options.wholeWord = m_word->isChecked();
    options.regex = m_regex->isChecked();
    m_editor->setSearch(isVisible() ? m_find->text() : QString(), options);
    if (m_source)
        m_source->setSearch(isVisible() ? m_find->text() : QString(), options.caseSensitive, options.wholeWord,
                            options.regex);
    updateCount();
}

int FindBar::currentMatch() const
{
    // The same expression the editors search with.
    QString pattern = m_regex->isChecked() ? m_find->text() : QRegularExpression::escape(m_find->text());
    if (m_word->isChecked())
        pattern = QStringLiteral("\\b(?:%1)\\b").arg(pattern);
    const QRegularExpression expression(pattern, m_case->isChecked() ? QRegularExpression::NoPatternOption
                                                                     : QRegularExpression::CaseInsensitiveOption);
    if (!expression.isValid() || m_find->text().isEmpty())
        return 0;
    const auto countBefore = [&expression](const QString &text, int start, int end, int *index) {
        // Matches before the selection, and whether the selection is one.
        QRegularExpressionMatchIterator it = expression.globalMatch(text);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            if (match.capturedLength() == 0)
                continue;
            if (match.capturedStart() == start && match.capturedEnd() == end)
                return true;
            if (match.capturedStart() >= start)
                return false;
            ++*index;
        }
        return false;
    };
    int index = 0;
    if (m_source) {
        const QTextCursor cursor = m_source->textCursor();
        if (!cursor.hasSelection())
            return 0;
        return countBefore(m_source->toPlainText(), cursor.selectionStart(), cursor.selectionEnd(), &index) ? index + 1 : 0;
    }
    if (!m_editor->hasSelection())
        return 0;
    const Pos from = std::min(m_editor->caret(), m_editor->anchor());
    const Pos to = std::max(m_editor->caret(), m_editor->anchor());
    if (from.block != to.block)
        return 0;
    const QList<Block> &blocks = m_editor->blocks();
    for (int i = 0; i < from.block; ++i)
        countBefore(blocks[i].text, INT_MAX, INT_MAX, &index);
    return countBefore(blocks[from.block].text, from.offset, to.offset, &index) ? index + 1 : 0;
}

void FindBar::updateCount()
{
    if (m_find->text().isEmpty()) {
        m_count->clear();
        return;
    }
    const int count = m_source ? m_source->matchCount() : m_editor->matchCount();
    if (count == 0) {
        m_count->setText(tr("No Results"));
        return;
    }
    const int current = currentMatch();
    m_count->setText(current > 0 ? QStringLiteral("%1 / %2").arg(current).arg(count) : QString::number(count));
}

QString FindBar::counterText() const
{
    return m_count->text();
}

void FindBar::find(bool backwards)
{
    if (m_find->text().isEmpty())
        return;
    if (m_source)
        m_source->findNext(backwards);
    else
        m_editor->findNext(backwards);
    updateCount();
}

void FindBar::replaceOne()
{
    if (m_source)
        m_source->replaceCurrent(m_replace->text());
    else
        m_editor->replaceCurrent(m_replace->text());
    updateCount();
}

void FindBar::replaceEvery()
{
    if (m_source)
        m_source->replaceAll(m_replace->text());
    else
        m_editor->replaceAll(m_replace->text());
    updateCount();
}

void FindBar::close()
{
    hide();
    search();
    if (m_source)
        m_source->setFocus();
    else
        m_editor->setFocus();
}

void FindBar::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        close();
        return;
    }
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && (event->modifiers() & Qt::ShiftModifier)) {
        find(true);
        return;
    }
    QWidget::keyPressEvent(event);
}

} // namespace markwell
