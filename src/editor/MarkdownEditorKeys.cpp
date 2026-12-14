#include "MarkdownEditor.h"

#include "MarkdownEditor_p.h"

namespace markwell {

void MarkdownEditor::backspace(bool word)
{
    if (hasSelection()) {
        deleteSelection();
        return;
    }
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    const QList<Segment> segments = caretSegments(block);
    int segmentIndex = 0;
    for (int i = 0; i < segments.size(); ++i) {
        if (m_caret.offset >= segments[i].start && m_caret.offset <= segments[i].end) {
            segmentIndex = i;
            break;
        }
    }
    const Segment segment = segments[segmentIndex];
    const int offset = m_caret.offset;

    if (offset > segment.start) {
        int from = offset - 1;
        if (word)
            from = std::max(segment.start, previousWord(m_caret).offset);
        else if (from > segment.start && block.text.at(from).isLowSurrogate())
            --from;
        beginEdit(EditKind::Deleting);
        // An empty pair of brackets goes together.
        if (!word && from + 2 <= block.text.size() && offset < block.text.size()) {
            const QStringView pair = QStringView(block.text).mid(from, 2);
            if (pair == QLatin1String("()") || pair == QLatin1String("[]") || pair == QLatin1String("{}"))
                block.text.remove(from + 1, 1);
        }
        block.text.remove(from, offset - from);
        touch(block);
        m_caret = m_anchor = {index, from};
        reparse(index);
        endEdit();
        return;
    }
    if (segmentIndex > 0) {
        if (block.kind == BlockKind::Table) {
            moveCaret({index, segments[segmentIndex - 1].end}, false);
            return;
        }
        beginEdit(EditKind::Deleting);
        const int joinAt = segments[segmentIndex - 1].end;
        block.text.remove(joinAt, segment.start - joinAt);
        touch(block);
        m_caret = m_anchor = {index, joinAt};
        reparse(index);
        endEdit();
        return;
    }

    // At the very start of the block.
    switch (block.kind) {
    case BlockKind::ListItem: {
        beginEdit(EditKind::Other);
        const ListInfo info = listInfo(block.text);
        if (info.task) {
            block.text.remove(info.taskStart, info.contentStart - info.taskStart);
            m_caret = m_anchor = {index, info.taskStart};
        } else if (info.indent > 0) {
            setListIndent(index, parentIndent(index));
        } else {
            block.text = contentMap(block).text;
            block.kind = BlockKind::Paragraph;
            if (index > 0 && m_blocks[index - 1].kind == BlockKind::ListItem)
                m_blocks[index - 1].blankAfter = std::max(1, m_blocks[index - 1].blankAfter);
            m_caret = m_anchor = {index, 0};
        }
        touch(block);
        reparse(index);
        endEdit();
        return;
    }
    case BlockKind::Quote: {
        beginEdit(EditKind::Other);
        QStringList lines = block.text.split(QLatin1Char('\n'));
        for (QString &line : lines) {
            const qsizetype at = line.indexOf(QLatin1Char('>'));
            if (at >= 0 && line.left(at).trimmed().isEmpty()) {
                line.remove(0, at + 1);
                if (line.startsWith(QLatin1Char(' ')))
                    line.remove(0, 1);
            }
        }
        block.text = lines.join(QLatin1Char('\n'));
        touch(block);
        m_caret = m_anchor = {index, 0};
        reparse(index);
        endEdit();
        return;
    }
    case BlockKind::CodeFence:
    case BlockKind::IndentedCode:
    case BlockKind::MathBlock:
    case BlockKind::FrontMatter:
    case BlockKind::Html:
    case BlockKind::Table: {
        bool empty = block.text.trimmed().isEmpty();
        if (block.kind == BlockKind::CodeFence) {
            const FenceInfo info = fenceInfo(block.text);
            empty = block.text.mid(info.code.start, info.code.end - info.code.start).trimmed().isEmpty()
                && (info.language.isEmpty() || info.codeLines); // with the fences hidden, the language goes too
        } else if (block.kind == BlockKind::MathBlock) {
            const MathInfo info = mathInfo(block.text);
            empty = block.text.mid(info.latex.start, info.latex.end - info.latex.start).trimmed().isEmpty();
        }
        if (empty) {
            beginEdit(EditKind::Other);
            block.text.clear();
            block.kind = BlockKind::Paragraph;
            touch(block);
            m_caret = m_anchor = {index, 0};
            endEdit();
        } else if (index > 0) {
            moveCaret(lastPos(index - 1), false);
        }
        return;
    }
    case BlockKind::Rule: {
        beginEdit(EditKind::Other);
        removeBlock(index);
        m_caret = m_anchor = index > 0 ? lastPos(index - 1) : firstPos(0);
        endEdit();
        return;
    }
    case BlockKind::Heading:
        // At the start of a heading: it becomes a paragraph.
        setHeading(0);
        return;
    case BlockKind::Paragraph:
        break;
    }

    if (index == 0)
        return;
    const Block &previous = m_blocks[index - 1];
    const bool emptyPrevious = previous.kind == BlockKind::Paragraph && previous.text.trimmed().isEmpty();
    if (previous.kind != BlockKind::Rule && !block.text.isEmpty() && !emptyPrevious && !isTextKind(previous.kind)) {
        moveCaret(lastPos(index - 1), false);
        return;
    }
    beginEdit(EditKind::Other);
    if (previous.kind == BlockKind::Rule) {
        removeBlock(index - 1);
    } else if (block.text.isEmpty()) {
        removeBlock(index);
        m_caret = m_anchor = lastPos(index - 1);
    } else if (emptyPrevious) {
        removeBlock(index - 1);
    } else {
        Block &target = m_blocks[index - 1];
        const int joinAt = int(target.text.size());
        QString tail = block.text;
        if (block.kind == BlockKind::Heading)
            tail = block.text.mid(contentMap(block).sourceOf.first());
        target.text += tail;
        target.blankAfter = block.blankAfter;
        touch(target);
        removeBlock(index);
        m_caret = m_anchor = {index - 1, joinAt};
        reparse(index - 1);
    }
    endEdit();
}

void MarkdownEditor::deleteForward(bool word)
{
    if (hasSelection()) {
        deleteSelection();
        return;
    }
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    const QList<Segment> segments = caretSegments(block);
    int segmentIndex = int(segments.size()) - 1;
    for (int i = 0; i < segments.size(); ++i) {
        if (m_caret.offset >= segments[i].start && m_caret.offset <= segments[i].end) {
            segmentIndex = i;
            break;
        }
    }
    const Segment segment = segments[segmentIndex];
    const int offset = m_caret.offset;
    if (offset < segment.end) {
        int to = offset + 1;
        if (word)
            to = std::min(segment.end, nextWord(m_caret).offset);
        else if (to < segment.end && block.text.at(offset).isHighSurrogate())
            ++to;
        beginEdit(EditKind::Deleting);
        block.text.remove(offset, to - offset);
        touch(block);
        reparse(index);
        endEdit();
        return;
    }
    if (segmentIndex + 1 < segments.size()) {
        if (block.kind == BlockKind::Table)
            return;
        beginEdit(EditKind::Deleting);
        block.text.remove(offset, segments[segmentIndex + 1].start - offset);
        touch(block);
        reparse(index);
        endEdit();
        return;
    }
    if (index + 1 >= m_blocks.size())
        return;
    const Block &next = m_blocks[index + 1];
    if (next.kind == BlockKind::Rule) {
        beginEdit(EditKind::Other);
        removeBlock(index + 1);
        endEdit();
    } else if (block.kind == BlockKind::Paragraph && block.text.isEmpty()) {
        beginEdit(EditKind::Other);
        removeBlock(index);
        m_caret = m_anchor = firstPos(index);
        endEdit();
    } else if (isTextKind(block.kind) && isTextKind(next.kind)) {
        beginEdit(EditKind::Other);
        const int from = firstPos(index + 1).offset;
        block.text += next.text.mid(from);
        block.blankAfter = next.blankAfter;
        touch(block);
        removeBlock(index + 1);
        m_caret = m_anchor = {index, offset};
        reparse(index);
        endEdit();
    }
}

void MarkdownEditor::placeNewBlock(const Block &block, int caretOffset)
{
    const int index = m_caret.block;
    Block &current = m_blocks[index];
    int target = index + 1;
    if (current.kind == BlockKind::Paragraph && current.text.trimmed().isEmpty()) {
        const int blank = current.blankAfter;
        current = block;
        current.blankAfter = blank;
        touch(current);
        target = index;
    } else {
        Block b = block;
        b.blankAfter = current.blankAfter > 0 ? current.blankAfter : 1;
        current.blankAfter = 1;
        insertBlockAt(target, b);
    }
    m_caret = m_anchor = {target, caretOffset};
}

void MarkdownEditor::tableEnter()
{
    const int index = m_caret.block;
    const TableInfo info = tableInfo(m_blocks[index].text);
    int row = 0;
    for (int r = 0; r < info.rows.size(); ++r) {
        for (const Segment &cell : info.rows[r].cells) {
            if (m_caret.offset >= cell.start && m_caret.offset <= cell.end)
                row = r;
        }
    }
    if (row + 1 < info.rows.size() && !info.rows[row + 1].cells.isEmpty()) {
        moveCaret({index, info.rows[row + 1].cells.first().end}, false);
        return;
    }
    tableInsertRow(true);
    const TableInfo grown = tableInfo(m_blocks[index].text);
    if (row + 1 < grown.rows.size() && !grown.rows[row + 1].cells.isEmpty())
        moveCaret({index, grown.rows[row + 1].cells.first().start}, false);
}

void MarkdownEditor::enter()
{
    // Enter in a table goes on to the next row, as a new record: its first cell.
    if (m_blocks[m_caret.block].kind == BlockKind::Table && m_anchor.block == m_caret.block) {
        tableEnter();
        return;
    }
    if (hasSelection()) {
        beginEdit(EditKind::Other);
        const auto [from, to] = selectionRange();
        replaceRange(from, to, QString());
    } else {
        beginEdit(EditKind::Other);
    }
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    const QString text = block.text;
    const int offset = m_caret.offset;

    switch (block.kind) {
    case BlockKind::Paragraph: {
        static const QRegularExpression fence(QStringLiteral("^ {0,3}(`{3,}|~{3,})([^`\\n]*)$"));
        const QRegularExpressionMatch fenced = fence.match(text);
        if (offset == text.size() && fenced.hasMatch()) {
            block.text = text + QStringLiteral("\n\n") + fenced.captured(1);
            block.kind = BlockKind::CodeFence;
            touch(block);
            m_caret = m_anchor = {index, int(text.size()) + 1};
            break;
        }
        if (offset == text.size() && text.trimmed() == QLatin1String("$$")) {
            block.text = QStringLiteral("$$\n\n$$");
            block.kind = BlockKind::MathBlock;
            touch(block);
            m_caret = m_anchor = {index, 3};
            break;
        }
        const QString trimmed = text.trimmed();
        if (offset == text.size() && !text.contains(QLatin1Char('\n')) && trimmed.startsWith(QLatin1Char('|'))
            && trimmed.endsWith(QLatin1Char('|')) && trimmed.size() > 2) {
            const QStringList header = splitTableRow(trimmed);
            QList<Align> aligns(header.size(), Align::None);
            QList<QList<Segment>> cells;
            block.text = tableText({header, QStringList(header.size(), QString())}, aligns, &cells);
            block.kind = BlockKind::Table;
            touch(block);
            m_caret = m_anchor = {index, cells[1][0].start};
            break;
        }
        Block tail;
        tail.kind = BlockKind::Paragraph;
        tail.text = text.mid(offset);
        tail.blankAfter = block.blankAfter;
        block.text = text.left(offset);
        block.blankAfter = 1;
        touch(block);
        insertBlockAt(index + 1, tail);
        m_caret = m_anchor = {index + 1, 0};
        reparse(index + 1);
        reparse(index);
        break;
    }
    case BlockKind::Heading: {
        const ContentMap map = contentMap(block);
        const int contentStart = map.sourceOf.first();
        const int contentEnd = map.sourceOf.last();
        Block paragraph;
        if (offset <= contentStart && contentEnd > contentStart) {
            paragraph.blankAfter = 1;
            insertBlockAt(index, paragraph);
        } else if (offset >= contentEnd) {
            paragraph.blankAfter = block.blankAfter;
            block.blankAfter = 1;
            insertBlockAt(index + 1, paragraph);
            m_caret = m_anchor = {index + 1, 0};
        } else {
            paragraph.text = text.mid(offset);
            paragraph.blankAfter = block.blankAfter;
            block.text = text.left(offset);
            block.blankAfter = 1;
            touch(block);
            insertBlockAt(index + 1, paragraph);
            m_caret = m_anchor = {index + 1, 0};
            reparse(index + 1);
        }
        break;
    }
    case BlockKind::ListItem: {
        const ListInfo info = listInfo(text);
        if (contentMap(block).text.trimmed().isEmpty()) {
            if (info.indent > 0) {
                setListIndent(index, parentIndent(index));
            } else {
                block.text.clear();
                block.kind = BlockKind::Paragraph;
                touch(block);
                if (index > 0 && m_blocks[index - 1].kind == BlockKind::ListItem)
                    m_blocks[index - 1].blankAfter = std::max(1, m_blocks[index - 1].blankAfter);
                block.blankAfter = std::max(1, block.blankAfter);
                m_caret = m_anchor = {index, 0};
            }
            break;
        }
        const int split = std::max(offset, info.contentStart);
        QString marker = info.ordered ? QString::number(info.number + 1) + info.delimiter : QString(info.delimiter);
        QString prefix = spaces(info.indent) + marker + QLatin1Char(' ');
        if (info.task)
            prefix += QStringLiteral("[ ] ");
        Block item;
        item.kind = BlockKind::ListItem;
        item.text = prefix + text.mid(split);
        item.blankAfter = block.blankAfter;
        const bool nextIsItem = index + 1 < m_blocks.size() && m_blocks[index + 1].kind == BlockKind::ListItem;
        block.blankAfter = nextIsItem && block.blankAfter > 0 ? block.blankAfter : 0;
        block.text = text.left(split);
        touch(block);
        insertBlockAt(index + 1, item);
        m_caret = m_anchor = {index + 1, int(prefix.size())};
        reparse(index + 1);
        break;
    }
    case BlockKind::Quote: {
        const int lineStart = lineStartOf(text, offset);
        const int lineEnd = lineEndOf(text, offset);
        const int prefix = quotePrefixLength(text, lineStart);
        const QString lineContent = text.mid(lineStart + prefix, lineEnd - lineStart - prefix);
        if (lineContent.trimmed().isEmpty() && lineEnd == text.size()) {
            Block paragraph;
            if (lineStart == 0) {
                block.text.clear();
                block.kind = BlockKind::Paragraph;
                touch(block);
                m_caret = m_anchor = {index, 0};
            } else {
                block.text = text.left(lineStart - 1);
                touch(block);
                paragraph.blankAfter = block.blankAfter;
                block.blankAfter = 1;
                insertBlockAt(index + 1, paragraph);
                m_caret = m_anchor = {index + 1, 0};
            }
        } else {
            const QString insert = QLatin1Char('\n') + text.mid(lineStart, prefix);
            block.text.insert(offset, insert);
            touch(block);
            m_caret = m_anchor = {index, offset + int(insert.size())};
        }
        break;
    }
    case BlockKind::CodeFence:
        if (!text.contains(QLatin1Char('\n')) && offset == text.size()) {
            // "```lang" just typed: open the block with its closing fence.
            const FenceInfo info = fenceInfo(text);
            block.text = text + QStringLiteral("\n\n") + QString(info.fenceLength, info.fenceChar);
            touch(block);
            m_caret = m_anchor = {index, int(text.size()) + 1};
            break;
        }
        [[fallthrough]];
    case BlockKind::IndentedCode:
    case BlockKind::FrontMatter: {
        const int lineStart = lineStartOf(text, offset);
        const int indent = std::min(offset - lineStart, leadingSpaceCount(QStringView(text).mid(lineStart)));
        const QString insert = QLatin1Char('\n') + text.mid(lineStart, indent);
        block.text.insert(offset, insert);
        touch(block);
        m_caret = m_anchor = {index, offset + int(insert.size())};
        reparse(m_caret.block);
        break;
    }
    case BlockKind::MathBlock:
    case BlockKind::Html:
        block.text.insert(offset, QLatin1Char('\n'));
        touch(block);
        m_caret = m_anchor = {index, offset + 1};
        reparse(index);
        break;
    case BlockKind::Table:
        // Reached when a selection that started in another block was deleted.
        break;
    case BlockKind::Rule: {
        Block paragraph;
        paragraph.blankAfter = block.blankAfter;
        block.blankAfter = 1;
        insertBlockAt(index + 1, paragraph);
        m_caret = m_anchor = {index + 1, 0};
        break;
    }
    }
    endEdit();
}

void MarkdownEditor::softBreak()
{
    Block &block = m_blocks[m_caret.block];
    switch (block.kind) {
    case BlockKind::Paragraph:
        insertText(QStringLiteral("\n"));
        return;
    case BlockKind::ListItem: {
        const ListInfo info = listInfo(block.text);
        insertText(QLatin1Char('\n') + spaces(info.contentIndent));
        return;
    }
    case BlockKind::Quote: {
        const int lineStart = lineStartOf(block.text, m_caret.offset);
        insertText(QLatin1Char('\n') + block.text.mid(lineStart, quotePrefixLength(block.text, lineStart)));
        return;
    }
    case BlockKind::Table:
        insertText(QStringLiteral("<br>"));
        return;
    default:
        enter();
        return;
    }
}

void MarkdownEditor::tab(bool backwards)
{
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    switch (block.kind) {
    case BlockKind::ListItem: {
        const ListInfo info = listInfo(block.text);
        int indent = info.indent;
        if (backwards) {
            if (info.indent == 0)
                return;
            indent = parentIndent(index);
        } else {
            int j = index - 1;
            while (j >= 0 && m_blocks[j].kind == BlockKind::ListItem && listInfo(m_blocks[j].text).indent > info.indent)
                --j;
            if (j < 0 || m_blocks[j].kind != BlockKind::ListItem)
                return;
            const ListInfo sibling = listInfo(m_blocks[j].text);
            if (sibling.indent != info.indent)
                return;
            indent = sibling.contentIndent;
        }
        beginEdit(EditKind::Other);
        setListIndent(index, indent);
        if (index > 0 && m_blocks[index - 1].kind == BlockKind::ListItem)
            m_blocks[index - 1].blankAfter = std::min(m_blocks[index - 1].blankAfter, 0);
        reparse(index);
        endEdit();
        return;
    }
    case BlockKind::Table: {
        const QList<Segment> cells = caretSegments(block);
        int current = 0;
        for (int i = 0; i < cells.size(); ++i) {
            if (m_caret.offset >= cells[i].start && m_caret.offset <= cells[i].end)
                current = i;
        }
        const int next = current + (backwards ? -1 : 1);
        if (next < 0)
            return;
        if (next >= cells.size()) {
            tableInsertRow(true);
            return;
        }
        // Tab selects the next cell's text, as in a spreadsheet.
        setCaret({index, cells[next].end}, {index, cells[next].start});
        return;
    }
    case BlockKind::CodeFence:
    case BlockKind::IndentedCode:
    case BlockKind::FrontMatter:
        if (backwards) {
            const int lineStart = lineStartOf(block.text, m_caret.offset);
            const int remove = std::min(4, leadingSpaceCount(QStringView(block.text).mid(lineStart)));
            if (remove == 0)
                return;
            beginEdit(EditKind::Other);
            block.text.remove(lineStart, remove);
            touch(block);
            m_caret.offset = std::max(lineStart, m_caret.offset - remove);
            m_anchor = m_caret;
            endEdit();
        } else {
            insertText(QStringLiteral("    "));
        }
        return;
    default:
        if (!backwards)
            insertText(QStringLiteral("    "));
        return;
    }
}

} // namespace markwell
