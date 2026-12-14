#include "MarkdownEditor.h"

#include "MarkdownEditor_p.h"
#include "Search.h"

namespace ot {

// ---- Find -------------------------------------------------------------------------------------

void MarkdownEditor::setSearch(const QString &text, const FindOptions &options)
{
    m_searchOptions = options;
    m_searchExpression = searchExpression(text, options.caseSensitive, options.wholeWord, options.regex);
    viewport()->update();
}

QList<Segment> MarkdownEditor::matchesIn(int block) const
{
    QList<Segment> out;
    for (const QRegularExpressionMatch &match : searchMatches(m_searchExpression, m_blocks[block].text))
        out.append({int(match.capturedStart()), int(match.capturedEnd())});
    return out;
}

int MarkdownEditor::matchCount() const
{
    int count = 0;
    for (const Block &block : m_blocks)
        count += int(searchMatches(m_searchExpression, block.text).size());
    return count;
}

bool MarkdownEditor::findNext(bool backwards)
{
    const auto [from, to] = selectionRange();
    const int count = int(m_blocks.size());
    // The last step comes back to the starting block, for the matches passed over at step 0.
    for (int step = 0; step <= count; ++step) {
        const int index = backwards ? ((from.block - step) % count + count) % count : (to.block + step) % count;
        QList<Segment> matches = matchesIn(index);
        if (backwards)
            std::reverse(matches.begin(), matches.end());
        for (const Segment &match : std::as_const(matches)) {
            if (step == 0 && !backwards && match.start < to.offset)
                continue;
            if (step == 0 && backwards && match.end > from.offset)
                continue;
            m_anchor = {index, match.start};
            m_caret = {index, match.end};
            m_preferredX = -1;
            updateCaret();
            return true;
        }
    }
    return false;
}

bool MarkdownEditor::replaceCurrent(const QString &replacement)
{
    const auto [from, to] = selectionRange();
    if (from.block != to.block)
        return findNext();
    for (const QRegularExpressionMatch &match : searchMatches(m_searchExpression, m_blocks[from.block].text)) {
        if (match.capturedStart() != from.offset || match.capturedEnd() != to.offset)
            continue;
        beginEdit(EditKind::Other);
        replaceRange(from, to, replacementFor(match, replacement, m_searchOptions.regex));
        endEdit();
        findNext();
        return true;
    }
    return findNext();
}

int MarkdownEditor::replaceAll(const QString &replacement)
{
    const int total = matchCount();
    if (total == 0)
        return 0;
    beginEdit(EditKind::Other);
    for (int i = int(m_blocks.size()) - 1; i >= 0; --i) {
        const QList<QRegularExpressionMatch> matches = searchMatches(m_searchExpression, m_blocks[i].text);
        if (matches.isEmpty())
            continue;
        Block &block = m_blocks[i];
        block.text = replaceMatches(block.text, matches, replacement, m_searchOptions.regex);
        touch(block);
        reparse(i);
    }
    m_anchor = m_caret = clamp(m_caret);
    endEdit();
    return total;
}

// ---- Statistics ---------------------------------------------------------------------------------

namespace {

/// The text Typora counts words in, block by block: what each block shows,
/// with inline syntax kept (Typora keeps it in hidden elements, and counts
/// it) and block syntax (markers, fences, pipes) left out.
QString countedText(const Block &block)
{
    switch (block.kind) {
    case BlockKind::Paragraph:
        if (isTableOfContents(block))
            return QStringLiteral("toc");
        if (block.text.startsWith(QLatin1String("[^"))) {
            // Footnote definitions are shown with a back-link ("↩"), which Typora counts as a word.
            const QList<FootnoteDefinition> definitions = footnoteDefinitions(block.text);
            if (!definitions.isEmpty())
                return block.text + QString(QStringLiteral(" ↩")).repeated(definitions.size());
        }
        return contentMap(block).text;
    case BlockKind::Heading:
    case BlockKind::ListItem:
    case BlockKind::Quote:
        return contentMap(block).text;
    case BlockKind::Table: {
        QString out;
        const TableInfo info = tableInfo(block.text);
        for (const TableInfo::Row &row : info.rows) {
            for (const Segment &cell : row.cells) {
                out += QStringView(block.text).mid(cell.start, cell.end - cell.start);
                out += QLatin1Char(' ');
            }
            out += QLatin1Char('\n');
        }
        return out;
    }
    case BlockKind::CodeFence: {
        // As in Typora, the language counts, written as a fence.
        const FenceInfo info = fenceInfo(block.text);
        const QString code = block.text.mid(info.code.start, info.code.end - info.code.start);
        if (info.language.isEmpty())
            return code;
        return QStringLiteral("```") + info.language + QLatin1Char('\n') + code + QStringLiteral("```");
    }
    case BlockKind::MathBlock: {
        const MathInfo info = mathInfo(block.text);
        return QStringLiteral("$$\n") + block.text.mid(info.latex.start, info.latex.end - info.latex.start).trimmed()
            + QStringLiteral("\n$$");
    }
    case BlockKind::FrontMatter: {
        const int first = int(block.text.indexOf(QLatin1Char('\n')));
        const int last = int(block.text.lastIndexOf(QLatin1Char('\n')));
        return first < last ? block.text.mid(first + 1, last - first - 1) : QString();
    }
    case BlockKind::IndentedCode:
    case BlockKind::Html:
        return block.text;
    case BlockKind::Rule:
        break;
    }
    return {};
}

/// Han, kana, hangul and the other scripts written without spaces: each
/// character is a word. (The ranges are Typora's.)
/// ASCII punctuation and CJK punctuation: a word made of these alone ("-",
/// "->", "---") is syntax or decoration, not a word.
bool isPunctuation(QChar c)
{
    const char16_t u = c.unicode();
    return (u >= 0x21 && u <= 0x2f) || (u >= 0x3a && u <= 0x40) || (u >= 0x5b && u <= 0x60) || (u >= 0x7b && u <= 0x7e)
        || (u >= 0x3000 && u <= 0x303f);
}

/// What splits words: spaces and the punctuation above, except "-", "." and
/// "/", which join ("e-mail", "3.14" and "a/b" are one word each).
bool splitsWords(QChar c)
{
    const char16_t u = c.unicode();
    return c.isSpace() || (isPunctuation(c) && u != u'-' && u != u'.' && u != u'/');
}

bool isAsciiWordChar(QChar c)
{
    const char16_t u = c.unicode();
    return (u >= u'a' && u <= u'z') || (u >= u'A' && u <= u'Z') || (u >= u'0' && u <= u'9') || u == u'_';
}

/// Words as Typora counts them: its word-count function, redone without
/// regular expressions so that long documents count fast.
int countWords(QStringView text)
{
    int words = 0;
    const qsizetype size = text.size();
    qsizetype i = 0;
    while (i < size) {
        if (text[i].isSpace()) {
            ++i;
            continue;
        }
        if (isCjk(text[i])) {
            ++words;
            ++i;
            continue;
        }
        // A run between spaces (CJK characters end it too, as they become spaces in Typora).
        const qsizetype start = i;
        while (i < size && !text[i].isSpace() && !isCjk(text[i]))
            ++i;
        const QStringView token = text.mid(start, i - start);
        // Standing alone between spaces, "-" and "**" are syntax.
        const bool alone = (start == 0 || text[start - 1].isSpace()) && (i == size || text[i].isSpace());
        if (alone && std::all_of(token.begin(), token.end(), isPunctuation))
            continue;
        bool inWord = false;
        for (qsizetype j = 0; j < token.size(); ++j) {
            const QChar c = token[j];
            // "don't": an apostrophe before a letter keeps the word together.
            const bool apostrophe = (c == u'\'' || c == QChar(0x2019)) && j + 1 < token.size() && isAsciiWordChar(token[j + 1]);
            if (apostrophe || !splitsWords(c)) {
                if (!inWord)
                    ++words;
                inWord = true;
                while (apostrophe && j + 1 < token.size() && isAsciiWordChar(token[j + 1]))
                    ++j;
            } else {
                inWord = false;
            }
        }
    }
    return words;
}

} // namespace

int MarkdownEditor::wordCount() const
{
    return wordCountOf(m_blocks);
}

int MarkdownEditor::wordCountOf(const QList<Block> &blocks)
{
    int words = 0;
    for (const Block &block : blocks)
        words += countWords(countedText(block));
    return words;
}

int MarkdownEditor::characterCount() const
{
    return characterCountOf(m_blocks);
}

int MarkdownEditor::characterCountOf(const QList<Block> &blocks)
{
    // Typora counts the characters of the Markdown file, syntax and line breaks included.
    return int(serializeBlocks(blocks).size());
}

int MarkdownEditor::lineCount() const
{
    return lineCountOf(m_blocks);
}

int MarkdownEditor::lineCountOf(const QList<Block> &blocks)
{
    // The lines of the file, the empty one after the last line break included, as in Typora.
    return int(serializeBlocks(blocks).count(QLatin1Char('\n'))) + 1;
}

} // namespace ot
