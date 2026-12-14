#pragma once

#include "Document.h"

#include <QString>

#include <algorithm>

namespace markwell {

inline bool isTextKind(BlockKind kind)
{
    return kind == BlockKind::Paragraph || kind == BlockKind::Heading || kind == BlockKind::ListItem
        || kind == BlockKind::Quote;
}

inline bool isCodeLike(BlockKind kind)
{
    return kind == BlockKind::CodeFence || kind == BlockKind::IndentedCode || kind == BlockKind::FrontMatter
        || kind == BlockKind::MathBlock || kind == BlockKind::Html;
}

inline QString spaces(int count)
{
    return QString(std::max(0, count), QLatin1Char(' '));
}

inline int lineStartOf(const QString &text, int offset)
{
    if (offset <= 0)
        return 0;
    return int(text.lastIndexOf(QLatin1Char('\n'), offset - 1)) + 1;
}

inline int lineEndOf(const QString &text, int offset)
{
    const qsizetype end = text.indexOf(QLatin1Char('\n'), offset);
    return end < 0 ? int(text.size()) : int(end);
}

inline int leadingSpaceCount(QStringView line)
{
    int count = 0;
    while (count < line.size() && line.at(count) == QLatin1Char(' '))
        ++count;
    return count;
}

inline bool isWordChar(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('_');
}

/// Length of the quote markers ("> > ") at the start of a line.
inline int quotePrefixLength(const QString &text, int lineStart)
{
    int at = lineStart;
    const int end = lineEndOf(text, lineStart);
    for (;;) {
        int probe = at;
        while (probe < end && text.at(probe) == QLatin1Char(' ') && probe - at < 3)
            ++probe;
        if (probe < end && text.at(probe) == QLatin1Char('>')) {
            at = probe + 1;
            if (at < end && text.at(at) == QLatin1Char(' '))
                ++at;
        } else {
            break;
        }
    }
    return at - lineStart;
}

inline void numberLists(const QList<Block> &blocks, QList<int> &numbers, QList<int> &depths)
{
    numbers = QList<int>(blocks.size(), 1);
    depths = QList<int>(blocks.size(), 0);
    struct Level {
        int indent;
        int number;
        bool ordered;
    };
    QList<Level> stack;
    for (int i = 0; i < blocks.size(); ++i) {
        if (blocks[i].kind != BlockKind::ListItem) {
            stack.clear();
            continue;
        }
        const ListInfo info = listInfo(blocks[i].text);
        while (!stack.isEmpty() && stack.last().indent > info.indent)
            stack.removeLast();
        if (!stack.isEmpty() && stack.last().indent == info.indent && stack.last().ordered == info.ordered)
            ++stack.last().number;
        else if (!stack.isEmpty() && stack.last().indent == info.indent)
            stack.last() = {info.indent, info.number, info.ordered}; // another kind of list starts
        else
            stack.append({info.indent, info.number, info.ordered});
        numbers[i] = stack.last().number;
        depths[i] = int(stack.size()) - 1;
    }
}

inline QString tableText(const QList<QStringList> &rows, const QList<Align> &aligns, QList<QList<Segment>> *cells = nullptr)
{
    const int columns = aligns.size();
    QList<int> widths(columns, 3);
    for (const QStringList &row : rows) {
        for (int c = 0; c < columns && c < row.size(); ++c)
            widths[c] = std::max(widths[c], int(row[c].size()));
    }
    QString out;
    if (cells)
        cells->clear();
    const auto writeRow = [&](const QStringList &row) {
        QList<Segment> segments;
        out += QLatin1Char('|');
        for (int c = 0; c < columns; ++c) {
            const QString cell = c < row.size() ? row[c] : QString();
            out += QLatin1Char(' ');
            const int start = int(out.size());
            out += cell;
            segments.append({start, int(out.size())});
            out += spaces(widths[c] - int(cell.size()));
            out += QStringLiteral(" |");
        }
        if (cells)
            cells->append(segments);
    };
    for (int r = 0; r < rows.size(); ++r) {
        if (r > 0)
            out += QLatin1Char('\n');
        writeRow(rows[r]);
        if (r == 0) {
            out += QStringLiteral("\n|");
            for (int c = 0; c < columns; ++c) {
                const Align align = aligns[c];
                QString dashes(widths[c], QLatin1Char('-'));
                if (align == Align::Left || align == Align::Center)
                    dashes[0] = QLatin1Char(':');
                if (align == Align::Right || align == Align::Center)
                    dashes[dashes.size() - 1] = QLatin1Char(':');
                out += QLatin1Char(' ') + dashes + QStringLiteral(" |");
            }
        }
    }
    return out;
}

inline bool isCjk(QChar c)
{
    const char16_t u = c.unicode();
    return (u >= 0x3040 && u <= 0xabff) || (u >= 0xd7a4 && u <= 0xfaff && !c.isSurrogate());
}

} // namespace markwell
