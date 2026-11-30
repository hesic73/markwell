#include "SourceEditor.h"

#include <QKeyEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextBlock>

namespace ot {

/// Colours Markdown syntax. Block state: 1 inside a code fence, 2 inside a math block.
class MarkdownHighlighter : public QSyntaxHighlighter
{
public:
    explicit MarkdownHighlighter(QTextDocument *document)
        : QSyntaxHighlighter(document)
    {
    }

    void setTheme(const EditorTheme &theme, qreal zoom)
    {
        m_theme = theme;
        m_zoom = zoom;
        rehighlight();
    }

protected:
    void highlightBlock(const QString &text) override
    {
        static const QRegularExpression fence(QStringLiteral("^ {0,3}(`{3,}|~{3,})"));
        const int previous = previousBlockState();
        const QFont body = m_theme.bodyFont(m_zoom);
        const QFont mono = m_theme.monoFont(m_zoom, 0.92);
        QFont headingFont = body;
        headingFont.setWeight(QFont::Bold);
        headingFont.setPixelSize(qRound(m_theme.fontSize * m_zoom * 1.2));
        QFont hashFont = mono;
        hashFont.setWeight(QFont::Bold);
        hashFont.setPixelSize(headingFont.pixelSize());
        // Typora's source mode paints every heading in this pink, in every theme.
        const QColor headingColor(0xd9, 0x4f, 0x8a);
        QTextCharFormat marker;
        marker.setFont(mono);
        marker.setForeground(m_theme.marker);
        QTextCharFormat code;
        code.setFont(mono);
        code.setForeground(m_theme.text);

        if (previous == 1 || previous == 2) {
            const bool closes = previous == 1 ? fence.match(text).hasMatch() : text.trimmed().endsWith(QLatin1String("$$"));
            setFormat(0, int(text.size()), closes ? marker : code);
            setCurrentBlockState(closes ? 0 : previous);
            return;
        }
        if (fence.match(text).hasMatch()) {
            setFormat(0, int(text.size()), marker);
            setCurrentBlockState(1);
            return;
        }
        if (text.trimmed() == QLatin1String("$$") || (text.trimmed().startsWith(QLatin1String("$$")) && !text.trimmed().endsWith(QLatin1String("$$"))) ) {
            setFormat(0, int(text.size()), marker);
            setCurrentBlockState(2);
            return;
        }
        setCurrentBlockState(0);

        static const QRegularExpression heading(QStringLiteral("^ {0,3}(#{1,6})\\s.*$"));
        if (const QRegularExpressionMatch m = heading.match(text); m.hasMatch()) {
            QTextCharFormat format;
            format.setFont(headingFont);
            format.setForeground(headingColor);
            setFormat(0, int(text.size()), format);
            QTextCharFormat hashes = marker;
            hashes.setFont(hashFont);
            hashes.setForeground(headingColor);
            setFormat(int(m.capturedStart(1)), int(m.capturedLength(1)), hashes);
            return;
        }
        static const QRegularExpression structure(QStringLiteral("^(\\s*)(>\\s?)+|^(\\s*)([-+*]|\\d+[.)])\\s(\\[[ xX]\\]\\s)?"));
        if (const QRegularExpressionMatch m = structure.match(text); m.hasMatch())
            setFormat(0, int(m.capturedLength()), marker);
        static const QRegularExpression rule(QStringLiteral("^ {0,3}([-*_])(\\s*\\1){2,}\\s*$"));
        if (rule.match(text).hasMatch()) {
            setFormat(0, int(text.size()), marker);
            return;
        }

        const auto apply = [&](const QRegularExpression &pattern, const QTextCharFormat &format, int markerLength) {
            QRegularExpressionMatchIterator it = pattern.globalMatch(text);
            while (it.hasNext()) {
                const QRegularExpressionMatch m = it.next();
                setFormat(int(m.capturedStart()), int(m.capturedLength()), format);
                if (markerLength > 0) {
                    setFormat(int(m.capturedStart()), markerLength, marker);
                    setFormat(int(m.capturedEnd()) - markerLength, markerLength, marker);
                }
            }
        };
        QTextCharFormat strong;
        strong.setFont(body);
        strong.setFontWeight(QFont::Bold);
        QTextCharFormat emphasis;
        emphasis.setFont(body);
        emphasis.setFontItalic(true);
        QTextCharFormat strike;
        strike.setFont(body);
        strike.setFontStrikeOut(true);
        QTextCharFormat link;
        link.setFont(body);
        link.setForeground(m_theme.link);
        QTextCharFormat math;
        math.setFont(body);
        math.setForeground(m_theme.hlNumber);
        static const QRegularExpression strongPattern(QStringLiteral("(\\*\\*|__)(?=\\S)(.+?)(?<=\\S)\\1"));
        static const QRegularExpression emphasisPattern(QStringLiteral("(?<![*_\\w])([*_])(?=\\S)([^*_]+?)(?<=\\S)\\1(?![*_\\w])"));
        static const QRegularExpression strikePattern(QStringLiteral("~~(?=\\S)(.+?)(?<=\\S)~~"));
        static const QRegularExpression linkPattern(QStringLiteral("!?\\[[^\\]]*\\]\\([^)]*\\)|<https?://[^>]+>|https?://\\S+"));
        static const QRegularExpression codePattern(QStringLiteral("(`+)(.+?)\\1"));
        static const QRegularExpression mathPattern(QStringLiteral("\\$(?=\\S)[^$]+?(?<=\\S)\\$"));
        static const QRegularExpression htmlPattern(QStringLiteral("</?[a-zA-Z][^>]*>"));
        apply(strongPattern, strong, 2);
        apply(emphasisPattern, emphasis, 1);
        apply(strikePattern, strike, 2);
        apply(linkPattern, link, 0);
        apply(mathPattern, math, 0);
        apply(htmlPattern, marker, 0);
        apply(codePattern, code, 0);
    }

private:
    EditorTheme m_theme = EditorTheme::github();
    qreal m_zoom = 1.0;
};

/// The gutter sits in the left margin, just before the centred column.
class LineNumberArea : public QWidget
{
public:
    explicit LineNumberArea(SourceEditor *editor)
        : QWidget(editor)
        , m_editor(editor)
    {
        setObjectName(QStringLiteral("sourceGutter"));
    }

    QSize sizeHint() const override { return QSize(m_editor->gutterWidth(), 0); }

protected:
    void paintEvent(QPaintEvent *event) override { m_editor->paintGutter(event); }

private:
    SourceEditor *m_editor;
};

SourceEditor::SourceEditor(QWidget *parent)
    : QPlainTextEdit(parent)
    , m_theme(EditorTheme::github())
{
    setObjectName(QStringLiteral("sourceEditor"));
    setFrameShape(QFrame::NoFrame);
    setLineWrapMode(QPlainTextEdit::WidgetWidth);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_gutter = new LineNumberArea(this);
    m_highlighter = new MarkdownHighlighter(document());
    connect(this, &SourceEditor::cursorPositionChanged, this, &SourceEditor::updateExtraSelections);
    connect(this, &SourceEditor::updateRequest, this, [this](const QRect &rect, int dy) {
        if (dy)
            m_gutter->scroll(0, dy);
        else
            m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
    });
    setTheme(m_theme);
}

void SourceEditor::setMarkdown(const QString &markdown)
{
    setPlainText(markdown);
    document()->setModified(false);
}

QString SourceEditor::markdown() const
{
    QString text = toPlainText();
    if (!text.isEmpty() && !text.endsWith(QLatin1Char('\n')))
        text += QLatin1Char('\n');
    return text;
}

void SourceEditor::setTheme(const EditorTheme &theme)
{
    m_theme = theme;
    QPalette palette = this->palette();
    palette.setColor(QPalette::Base, theme.background);
    palette.setColor(QPalette::Text, theme.text);
    palette.setColor(QPalette::Highlight, theme.selection);
    palette.setColor(QPalette::HighlightedText, theme.dark ? QColor(Qt::white) : theme.text);
    setPalette(palette);
    setZoom(m_zoom);
}

void SourceEditor::setZoom(qreal zoom)
{
    m_zoom = zoom;
    // The page is the body font. The highlighter puts the monospace face on
    // markers and code only, the way Typora's source mode does.
    const QFont font = m_theme.bodyFont(zoom);
    setFont(font);
    document()->setDefaultFont(font);
    setTabStopDistance(QFontMetricsF(font).horizontalAdvance(QLatin1Char(' ')) * 4);
    m_highlighter->setTheme(m_theme, zoom);
    updateMargins();
    updateExtraSelections();
}

int SourceEditor::gutterWidth() const
{
    return qRound(36 * m_zoom);
}

QColor SourceEditor::activeLineColor() const
{
    if (!m_theme.dark)
        return QColor(0xf5, 0xf5, 0xf5);
    // A step lighter than the page, so Night and the other dark themes keep the band visible.
    const QColor background = m_theme.background;
    return QColor(std::min(255, background.red() + 14), std::min(255, background.green() + 14),
                  std::min(255, background.blue() + 16));
}

void SourceEditor::updateMargins()
{
    const int gutter = gutterWidth();
    const int column = qRound(m_theme.maxWidth * m_zoom);
    const int full = std::max(1, contentsRect().width());
    // The text column is centred. The gutter occupies the right-hand side of the left margin.
    const int side = std::max(gutter + qRound(8 * m_zoom), (full - column) / 2);
    const int top = qRound(28 * m_zoom);
    setViewportMargins(side, top, side, 0);
    if (m_gutter) {
        const QRect area = contentsRect();
        m_gutter->setGeometry(area.left() + side - gutter, area.top() + top, gutter, std::max(0, area.height() - top));
    }
}

void SourceEditor::paintGutter(QPaintEvent *event)
{
    QPainter painter(m_gutter);
    painter.fillRect(event->rect(), m_theme.background);
    QFont font = m_theme.bodyFont(m_zoom);
    font.setPixelSize(qRound(11 * m_zoom));
    painter.setFont(font);
    painter.setPen(QColor(0xaa, 0xaa, 0xaa));
    QTextBlock block = firstVisibleBlock();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    while (block.isValid() && top <= event->rect().bottom()) {
        const int height = qRound(blockBoundingRect(block).height());
        const int number = block.blockNumber() + 1;
        if (number % 10 == 0 && top + height >= event->rect().top()) {
            painter.drawText(QRect(0, top, m_gutter->width() - qRound(8 * m_zoom), height),
                             Qt::AlignRight | Qt::AlignVCenter, QString::number(number));
        }
        top += height;
        block = block.next();
    }
}

void SourceEditor::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    updateMargins();
}

void SourceEditor::keyPressEvent(QKeyEvent *event)
{
    // Keep the indentation of the line above.
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && event->modifiers() == Qt::NoModifier) {
        const QString line = textCursor().block().text();
        int indent = 0;
        while (indent < line.size() && (line.at(indent) == QLatin1Char(' ') || line.at(indent) == QLatin1Char('\t')))
            ++indent;
        QPlainTextEdit::keyPressEvent(event);
        textCursor().insertText(line.left(indent));
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
}

int SourceEditor::caretOffset() const
{
    return textCursor().position();
}

void SourceEditor::setCaretOffset(int offset)
{
    QTextCursor cursor = textCursor();
    cursor.setPosition(std::clamp(offset, 0, document()->characterCount() - 1));
    setTextCursor(cursor);
    centerCursor();
}

QRegularExpression SourceEditor::searchExpression() const
{
    QString pattern = m_regex ? m_search : QRegularExpression::escape(m_search);
    if (m_wholeWord)
        pattern = QStringLiteral("\\b(?:%1)\\b").arg(pattern);
    return QRegularExpression(pattern, m_caseSensitive ? QRegularExpression::NoPatternOption
                                                       : QRegularExpression::CaseInsensitiveOption);
}

void SourceEditor::setSearch(const QString &text, bool caseSensitive, bool wholeWord, bool regex)
{
    m_search = text;
    m_caseSensitive = caseSensitive;
    m_wholeWord = wholeWord;
    m_regex = regex;
    updateExtraSelections();
}

void SourceEditor::updateExtraSelections()
{
    QList<QTextEdit::ExtraSelection> selections;
    if (document()->blockCount() > 0) {
        QTextEdit::ExtraSelection line;
        line.cursor = textCursor();
        line.cursor.clearSelection();
        line.format.setBackground(activeLineColor());
        line.format.setProperty(QTextFormat::FullWidthSelection, true);
        selections.append(line);
    }
    const QRegularExpression expression = searchExpression();
    if (!m_search.isEmpty() && expression.isValid()) {
        const QString text = toPlainText();
        QRegularExpressionMatchIterator it = expression.globalMatch(text);
        while (it.hasNext() && selections.size() < 5000) {
            const QRegularExpressionMatch match = it.next();
            if (match.capturedLength() == 0)
                continue;
            QTextEdit::ExtraSelection selection;
            selection.cursor = QTextCursor(document());
            selection.cursor.setPosition(int(match.capturedStart()));
            selection.cursor.setPosition(int(match.capturedEnd()), QTextCursor::KeepAnchor);
            selection.format.setBackground(m_theme.findMatch);
            selections.append(selection);
        }
    }
    setExtraSelections(selections);
    if (m_gutter)
        m_gutter->update();
}

int SourceEditor::matchCount() const
{
    const QRegularExpression expression = searchExpression();
    if (m_search.isEmpty() || !expression.isValid())
        return 0;
    int count = 0;
    QRegularExpressionMatchIterator it = expression.globalMatch(toPlainText());
    while (it.hasNext())
        count += it.next().capturedLength() > 0 ? 1 : 0;
    return count;
}

bool SourceEditor::findNext(bool backwards)
{
    const QRegularExpression expression = searchExpression();
    if (m_search.isEmpty() || !expression.isValid())
        return false;
    QTextCursor found = document()->find(expression, textCursor(), backwards ? QTextDocument::FindBackward : QTextDocument::FindFlags());
    if (found.isNull())
        found = document()->find(expression, backwards ? document()->characterCount() - 1 : 0,
                                 backwards ? QTextDocument::FindBackward : QTextDocument::FindFlags());
    if (found.isNull())
        return false;
    setTextCursor(found);
    return true;
}

void SourceEditor::replaceCurrent(const QString &replacement)
{
    QTextCursor cursor = textCursor();
    if (cursor.hasSelection() && searchExpression().match(cursor.selectedText()).capturedLength() == cursor.selectedText().size())
        cursor.insertText(m_regex ? cursor.selectedText().replace(searchExpression(), replacement) : replacement);
    findNext(false);
    updateExtraSelections();
}

int SourceEditor::replaceAll(const QString &replacement)
{
    const QRegularExpression expression = searchExpression();
    if (m_search.isEmpty() || !expression.isValid())
        return 0;
    const int count = matchCount();
    QString text = toPlainText();
    QString escaped = replacement;
    if (!m_regex)
        escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    text.replace(expression, escaped);
    QTextCursor cursor(document());
    cursor.select(QTextCursor::Document);
    cursor.insertText(text);
    updateExtraSelections();
    return count;
}

void SourceEditor::selectWord()
{
    QTextCursor cursor = textCursor();
    cursor.select(QTextCursor::WordUnderCursor);
    setTextCursor(cursor);
}

void SourceEditor::selectLine()
{
    QTextCursor cursor = textCursor();
    cursor.select(QTextCursor::BlockUnderCursor);
    setTextCursor(cursor);
}

void SourceEditor::selectBlock()
{
    QTextCursor cursor = textCursor();
    cursor.movePosition(QTextCursor::StartOfBlock);
    while (cursor.block().previous().isValid() && !cursor.block().previous().text().trimmed().isEmpty())
        cursor.movePosition(QTextCursor::PreviousBlock);
    const int start = cursor.position();
    while (cursor.block().next().isValid() && !cursor.block().next().text().trimmed().isEmpty())
        cursor.movePosition(QTextCursor::NextBlock);
    cursor.movePosition(QTextCursor::EndOfBlock);
    cursor.setPosition(start, QTextCursor::KeepAnchor);
    setTextCursor(cursor);
}

void SourceEditor::deleteWord()
{
    QTextCursor cursor = textCursor();
    if (!cursor.hasSelection())
        cursor.select(QTextCursor::WordUnderCursor);
    cursor.removeSelectedText();
    setTextCursor(cursor);
}

void SourceEditor::deleteLine()
{
    QTextCursor cursor = textCursor();
    const bool last = !cursor.block().next().isValid();
    cursor.select(QTextCursor::BlockUnderCursor);
    cursor.removeSelectedText();
    if (document()->blockCount() > 1) {
        if (!last)
            cursor.deleteChar();
        else
            cursor.deletePreviousChar();
    }
    setTextCursor(cursor);
}

void SourceEditor::deleteBlock()
{
    selectBlock();
    QTextCursor cursor = textCursor();
    const bool last = !cursor.block().next().isValid();
    cursor.removeSelectedText();
    if (document()->blockCount() > 1) {
        if (!last)
            cursor.deleteChar();
        else
            cursor.deletePreviousChar();
    }
    setTextCursor(cursor);
}

void SourceEditor::toggleComment()
{
    QTextCursor cursor = textCursor();
    if (!cursor.hasSelection()) {
        cursor.insertText(QStringLiteral("<!--  -->"));
        cursor.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, 4);
        setTextCursor(cursor);
        return;
    }
    QString text = cursor.selectedText();
    text.replace(QChar(0x2029), QLatin1Char('\n'));
    const QString trimmed = text.trimmed();
    if (trimmed.startsWith(QLatin1String("<!--")) && trimmed.endsWith(QLatin1String("-->")) && trimmed.size() >= 7) {
        QString inner = trimmed.mid(4, trimmed.size() - 7);
        if (inner.startsWith(QLatin1Char(' ')))
            inner.remove(0, 1);
        if (inner.endsWith(QLatin1Char(' ')))
            inner.chop(1);
        cursor.insertText(inner);
        return;
    }
    cursor.insertText(QStringLiteral("<!-- ") + text + QStringLiteral(" -->"));
}

QString SourceEditor::linkAddressAtCursor() const
{
    const QTextCursor cursor = textCursor();
    const QString line = cursor.block().text();
    const int column = cursor.positionInBlock();
    static const QRegularExpression link(
        QStringLiteral("\\[[^\\]]*\\]\\(([^)]+)\\)|<(https?://[^>]+)>|(https?://\\S+)"));
    QRegularExpressionMatchIterator it = link.globalMatch(line);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        if (column < match.capturedStart() || column > match.capturedEnd())
            continue;
        for (int group : {1, 2, 3}) {
            if (!match.captured(group).isEmpty())
                return match.captured(group);
        }
    }
    return {};
}

void SourceEditor::removeLink()
{
    QTextCursor cursor = textCursor();
    const QString line = cursor.block().text();
    const int column = cursor.positionInBlock();
    static const QRegularExpression link(QStringLiteral("\\[([^\\]]*)\\]\\(([^)]+)\\)|<(https?://[^>]+)>"));
    QRegularExpressionMatchIterator it = link.globalMatch(line);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        if (column < match.capturedStart() || column > match.capturedEnd())
            continue;
        const QString label = match.captured(0).startsWith(QLatin1Char('[')) ? match.captured(1) : match.captured(3);
        cursor.setPosition(cursor.block().position() + int(match.capturedStart()));
        cursor.setPosition(cursor.block().position() + int(match.capturedEnd()), QTextCursor::KeepAnchor);
        cursor.insertText(label);
        setTextCursor(cursor);
        return;
    }
}

} // namespace ot
