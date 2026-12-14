#include "MarkdownEditor.h"

#include "MarkdownEditor_p.h"

#include <QApplication>
#include <QClipboard>
#include <QScrollBar>

namespace markwell {

// ---- Format commands -------------------------------------------------------------------

void MarkdownEditor::toggleWrap(const QString &marker, InlineType type)
{
    const QString open = marker;
    const QString close = marker;
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    if (isCodeLike(block.kind))
        return;

    if (!hasSelection()) {
        // Inside such a construct: take its markers away.
        if (isTextKind(block.kind) || block.kind == BlockKind::Table) {
            ContentMap map = contentMap(block);
            if (block.kind == BlockKind::Table) {
                map.text = block.text;
                map.sourceOf.clear();
                for (int i = 0; i <= block.text.size(); ++i)
                    map.sourceOf.append(i);
            }
            const int at = map.fromSource(m_caret.offset);
            const InlineNode *found = nullptr;
            std::function<void(const QList<InlineNode> &)> search = [&](const QList<InlineNode> &nodes) {
                for (const InlineNode &node : nodes) {
                    if (at < node.start || at > node.end)
                        continue;
                    if (node.type == type)
                        found = &node;
                    search(node.children);
                }
            };
            const QList<InlineNode> nodes = cachedInline(map.text, &m_references);
            search(nodes);
            if (found) {
                beginEdit(EditKind::Other);
                const int start = map.map(found->start);
                const int innerStart = map.map(found->innerStart);
                const int innerEnd = map.map(found->innerEnd);
                const int end = map.map(found->end);
                block.text.remove(innerEnd, end - innerEnd);
                block.text.remove(start, innerStart - start);
                touch(block);
                int offset = m_caret.offset;
                if (offset > innerEnd)
                    offset -= end - innerEnd;
                if (offset > start)
                    offset = std::max(start, offset - (innerStart - start));
                m_caret = m_anchor = {index, offset};
                reparse(index);
                endEdit();
                return;
            }
        }
        // On a word: wrap the word. Elsewhere: an empty pair with the caret inside.
        const QString &text = block.text;
        int start = m_caret.offset;
        int end = m_caret.offset;
        while (start > 0 && isWordChar(text.at(start - 1)))
            --start;
        while (end < text.size() && isWordChar(text.at(end)))
            ++end;
        beginEdit(EditKind::Other);
        if (start < end && type != InlineType::Code && type != InlineType::Math) {
            block.text.insert(end, close);
            block.text.insert(start, open);
            m_caret = m_anchor = {index, m_caret.offset + int(open.size())};
        } else {
            block.text.insert(m_caret.offset, open + close);
            m_caret = m_anchor = {index, m_caret.offset + int(open.size())};
        }
        touch(block);
        reparse(index);
        endEdit();
        return;
    }

    const auto [from, to] = selectionRange();
    beginEdit(EditKind::Other);
    if (from.block == to.block) {
        QString &text = block.text;
        const int s = from.offset;
        const int e = to.offset;
        const bool wrapped = s >= open.size() && QStringView(text).mid(s - open.size(), open.size()) == open
            && QStringView(text).mid(e, close.size()) == close;
        const bool inside = QStringView(text).mid(s, open.size()) == open && e - s >= open.size() + close.size()
            && QStringView(text).mid(e - close.size(), close.size()) == close;
        if (wrapped) {
            text.remove(e, close.size());
            text.remove(s - open.size(), open.size());
            m_anchor = {index, s - int(open.size())};
            m_caret = {index, e - int(open.size())};
        } else if (inside) {
            text.remove(e - close.size(), close.size());
            text.remove(s, open.size());
            m_anchor = {index, s};
            m_caret = {index, e - int(open.size()) - int(close.size())};
        } else {
            text.insert(e, close);
            text.insert(s, open);
            m_anchor = {index, s + int(open.size())};
            m_caret = {index, e + int(open.size())};
        }
        touch(block);
        reparse(index);
    } else {
        for (int i = to.block; i >= from.block; --i) {
            Block &b = m_blocks[i];
            if (!isTextKind(b.kind))
                continue;
            const int s = i == from.block ? from.offset : firstPos(i).offset;
            const int e = i == to.block ? to.offset : lastPos(i).offset;
            if (e <= s)
                continue;
            b.text.insert(e, close);
            b.text.insert(s, open);
            touch(b);
        }
        m_anchor = {from.block, from.offset + int(open.size())};
        m_caret = {to.block, to.offset + int(open.size())};
    }
    endEdit();
}

void MarkdownEditor::toggleUnderline()
{
    Block &block = m_blocks[m_caret.block];
    if (isCodeLike(block.kind))
        return;
    const auto [from, to] = selectionRange();
    if (from.block != to.block)
        return;
    beginEdit(EditKind::Other);
    QString &text = block.text;
    const int s = from.offset;
    const int e = to.offset;
    const QString open = QStringLiteral("<u>");
    const QString close = QStringLiteral("</u>");
    if (s >= 3 && QStringView(text).mid(s - 3, 3) == open && QStringView(text).mid(e, 4) == close) {
        text.remove(e, 4);
        text.remove(s - 3, 3);
        m_anchor = {from.block, s - 3};
        m_caret = {from.block, e - 3};
    } else {
        text.insert(e, close);
        text.insert(s, open);
        m_anchor = {from.block, s + 3};
        m_caret = {from.block, e + 3};
    }
    touch(block);
    reparse(from.block);
    endEdit();
}

void MarkdownEditor::insertLink()
{
    const auto [from, to] = selectionRange();
    if (from.block != to.block || isCodeLike(m_blocks[from.block].kind))
        return;
    QString url;
    const QString clip = QApplication::clipboard()->text().trimmed();
    if (clip.startsWith(QLatin1String("http://")) || clip.startsWith(QLatin1String("https://")))
        url = clip;
    beginEdit(EditKind::Other);
    Block &block = m_blocks[from.block];
    const QString label = block.text.mid(from.offset, to.offset - from.offset);
    const QString link = QStringLiteral("[%1](%2)").arg(label, url);
    block.text.replace(from.offset, to.offset - from.offset, link);
    touch(block);
    // The caret goes where something is missing: the address, or the label.
    const int caret = label.isEmpty() ? from.offset + 1 : from.offset + int(label.size()) + 3 + int(url.size());
    m_caret = m_anchor = {from.block, caret};
    reparse(from.block);
    endEdit();
}

void MarkdownEditor::insertImage(const QString &path)
{
    if (!path.isEmpty()) {
        insertMarkdown(imageMarkdownFor(path));
        return;
    }
    const Pos at = selectionRange().first;
    insertMarkdown(QStringLiteral("![]()"));
    setCaret({at.block, at.offset + 4});
}

void MarkdownEditor::toggleComment()
{
    const auto [from, to] = selectionRange();
    if (!hasSelection()) {
        beginEdit(EditKind::Other);
        replaceRange(m_caret, m_caret, QStringLiteral("<!--  -->"));
        if (m_caret.offset >= 4)
            m_caret.offset -= 4;
        m_anchor = m_caret;
        endEdit();
        return;
    }
    if (from.block != to.block) {
        insertMarkdown(QStringLiteral("<!--\n") + selectedMarkdown() + QStringLiteral("\n-->"));
        return;
    }
    const QString selected = m_blocks[from.block].text.mid(from.offset, to.offset - from.offset);
    const QString trimmed = selected.trimmed();
    if (trimmed.startsWith(QLatin1String("<!--")) && trimmed.endsWith(QLatin1String("-->")) && trimmed.size() >= 7) {
        QString inner = trimmed.mid(4, trimmed.size() - 7);
        if (inner.startsWith(QLatin1Char(' ')))
            inner.remove(0, 1);
        if (inner.endsWith(QLatin1Char(' ')))
            inner.chop(1);
        beginEdit(EditKind::Other);
        replaceRange(from, to, inner);
        endEdit();
        return;
    }
    insertMarkdown(QStringLiteral("<!-- ") + selected + QStringLiteral(" -->"));
}

namespace {

struct LinkSpan {
    int start = -1;
    int end = -1;
    int labelStart = -1;
    int labelEnd = -1;
    QString href;
};

void findLink(const QList<InlineNode> &nodes, int source, const ContentMap &map, LinkSpan *found)
{
    for (const InlineNode &node : nodes) {
        const int start = map.map(node.start);
        const int end = map.map(node.end);
        if (source < start || source > end)
            continue;
        if (node.type == InlineType::Link || node.type == InlineType::AutoLink) {
            found->start = start;
            found->end = end;
            found->labelStart = map.map(node.innerStart);
            found->labelEnd = map.map(node.innerEnd);
            found->href = node.target;
            return;
        }
        if (node.type == InlineType::HtmlSpan && node.target.compare(QLatin1String("a"), Qt::CaseInsensitive) == 0) {
            found->start = start;
            found->end = end;
            found->labelStart = map.map(node.innerStart);
            found->labelEnd = map.map(node.innerEnd);
            found->href = htmlAttribute(node.title, QStringLiteral("href"));
            return;
        }
        findLink(node.children, source, map, found);
        if (found->start >= 0)
            return;
    }
}

} // namespace

QString MarkdownEditor::linkAddressAtCaret() const
{
    // References are resolved by the editor; look them up on the parsed nodes.
    const Block &block = m_blocks[m_caret.block];
    if (block.kind != BlockKind::Paragraph && block.kind != BlockKind::Heading && block.kind != BlockKind::ListItem
        && block.kind != BlockKind::Quote && block.kind != BlockKind::Table)
        return {};
    const ContentMap map = contentMap(block);
    LinkSpan found;
    const QList<InlineNode> nodes = cachedInline(map.text, &m_references);
    findLink(nodes, m_caret.offset, map, &found);
    if (found.start < 0 && m_caret.offset > 0)
        findLink(nodes, m_caret.offset - 1, map, &found);
    return found.href;
}

void MarkdownEditor::removeLink()
{
    const Block &block = m_blocks[m_caret.block];
    if (block.kind != BlockKind::Paragraph && block.kind != BlockKind::Heading && block.kind != BlockKind::ListItem
        && block.kind != BlockKind::Quote && block.kind != BlockKind::Table)
        return;
    const ContentMap map = contentMap(block);
    LinkSpan found;
    findLink(cachedInline(map.text, &m_references), m_caret.offset, map, &found);
    if (found.start < 0 && m_caret.offset > 0)
        findLink(cachedInline(map.text, &m_references), m_caret.offset - 1, map, &found);
    if (found.start < 0 || found.labelStart < 0)
        return;
    const QString label = block.text.mid(found.labelStart, std::max(0, found.labelEnd - found.labelStart));
    beginEdit(EditKind::Other);
    replaceRange({m_caret.block, found.start}, {m_caret.block, found.end}, label);
    endEdit();
}

void MarkdownEditor::clearFormat()
{
    const auto [from, to] = selectionRange();
    if (from.block != to.block || from == to || isCodeLike(m_blocks[from.block].kind))
        return;
    const QString selected = m_blocks[from.block].text.mid(from.offset, to.offset - from.offset);
    const QString plain = plainText(selected, parseInline(selected, &m_references));
    beginEdit(EditKind::Other);
    replaceRange(from, to, plain);
    m_anchor = from;
    endEdit();
}

void MarkdownEditor::setHeading(int level)
{
    const auto [from, to] = selectionRange();
    const BlockKind kind = m_blocks[m_caret.block].kind;
    if (level == 0 && from.block == to.block
        && (kind == BlockKind::CodeFence || kind == BlockKind::IndentedCode || kind == BlockKind::MathBlock)) {
        blockToParagraph();
        return;
    }
    beginEdit(EditKind::Other);
    for (int i = to.block; i >= from.block; --i) {
        Block &block = m_blocks[i];
        if (block.kind != BlockKind::Paragraph && block.kind != BlockKind::Heading)
            continue;
        int prefix = 0;
        QString content = block.text;
        int target = level;
        if (block.kind == BlockKind::Heading) {
            const ContentMap map = contentMap(block);
            prefix = map.sourceOf.first();
            content = block.text.mid(prefix, map.sourceOf.last() - prefix);
            if (headingLevel(block) == level && from.block == to.block)
                target = 0;
        }
        content.replace(QLatin1Char('\n'), QLatin1Char(' '));
        const QString marker = target > 0 ? QString(target, QLatin1Char('#')) + QLatin1Char(' ') : QString();
        block.text = marker + content;
        touch(block);
        for (Pos *pos : {&m_caret, &m_anchor}) {
            if (pos->block == i)
                pos->offset = std::clamp(pos->offset - prefix, 0, int(content.size())) + int(marker.size());
        }
        reparse(i);
    }
    endEdit();
}

void MarkdownEditor::promoteHeading(int delta)
{
    const Block &block = m_blocks[m_caret.block];
    const int level = headingLevel(block);
    if (block.kind != BlockKind::Paragraph && block.kind != BlockKind::Heading)
        return;
    int next = level;
    if (delta > 0)
        next = level == 0 ? 6 : std::max(1, level - 1);
    else
        next = level == 0 ? 0 : (level >= 6 ? 0 : level + 1);
    if (next == level)
        return;
    // setHeading toggles a level that is already set, so go through a paragraph when needed.
    setHeading(next);
}

void MarkdownEditor::toggleQuote()
{
    const auto [from, to] = selectionRange();
    bool allQuotes = true;
    for (int i = from.block; i <= to.block; ++i)
        allQuotes = allQuotes && m_blocks[i].kind == BlockKind::Quote;
    beginEdit(EditKind::Other);
    if (allQuotes) {
        for (int i = to.block; i >= from.block; --i) {
            Block &block = m_blocks[i];
            QStringList lines = block.text.split(QLatin1Char('\n'));
            int removedBefore = 0;
            int lineStart = 0;
            for (QString &line : lines) {
                const int prefix = quotePrefixLength(line, 0);
                const qsizetype at = line.indexOf(QLatin1Char('>'));
                int removed = 0;
                if (at >= 0 && at < prefix) {
                    removed = int(at) + 1 + (at + 1 < line.size() && line.at(at + 1) == QLatin1Char(' ') ? 1 : 0);
                    line.remove(0, removed);
                }
                for (Pos *pos : {&m_caret, &m_anchor}) {
                    if (pos->block == i && pos->offset >= lineStart && pos->offset <= lineStart + line.size() + removed)
                        pos->offset = std::max(lineStart - removedBefore, pos->offset - removedBefore - removed);
                }
                lineStart += int(line.size()) + removed + 1;
                removedBefore += removed;
            }
            block.text = lines.join(QLatin1Char('\n'));
            touch(block);
            reparse(i);
        }
    } else {
        QStringList parts;
        for (int i = from.block; i <= to.block; ++i) {
            QStringList lines = m_blocks[i].text.split(QLatin1Char('\n'));
            for (QString &line : lines)
                line = line.isEmpty() ? QStringLiteral(">") : QStringLiteral("> ") + line;
            parts.append(lines.join(QLatin1Char('\n')));
        }
        const bool single = from.block == to.block;
        const int caretLine = m_blocks[m_caret.block].text.left(m_caret.offset).count(QLatin1Char('\n'));
        Block quote;
        quote.kind = BlockKind::Quote;
        quote.text = parts.join(QStringLiteral("\n>\n"));
        quote.blankAfter = m_blocks[to.block].blankAfter;
        quote.revision = Block::nextRevision();
        const int caretOffset = m_caret.offset + 2 * (caretLine + 1);
        for (int i = to.block; i > from.block; --i)
            m_blocks.removeAt(i);
        m_blocks[from.block] = quote;
        m_caret = m_anchor = single ? Pos{from.block, caretOffset} : Pos{from.block, int(quote.text.size())};
        reparse(from.block);
    }
    endEdit();
}

void MarkdownEditor::toggleList(bool ordered, bool task)
{
    const auto [from, to] = selectionRange();
    bool allSame = true;
    for (int i = from.block; i <= to.block; ++i) {
        const Block &block = m_blocks[i];
        const ListInfo info = listInfo(block.text);
        allSame = allSame && block.kind == BlockKind::ListItem && info.ordered == ordered && info.task == task;
    }
    beginEdit(EditKind::Other);
    int number = 1;
    for (int i = from.block; i <= to.block; ++i) {
        Block &block = m_blocks[i];
        if (block.kind != BlockKind::Paragraph && block.kind != BlockKind::ListItem)
            continue;
        int oldPrefix = 0;
        int indent = 0;
        QString content = block.text;
        if (block.kind == BlockKind::ListItem) {
            const ContentMap map = contentMap(block);
            oldPrefix = map.sourceOf.first();
            content = map.text;
            indent = listInfo(block.text).indent;
        }
        QString prefix;
        if (!allSame) {
            prefix = spaces(indent) + (ordered ? QString::number(number++) + QStringLiteral(". ") : QStringLiteral("- "));
            if (task)
                prefix += QStringLiteral("[ ] ");
        }
        // Continuation lines line up under the content.
        QStringList lines = content.split(QLatin1Char('\n'));
        for (int l = 1; l < lines.size(); ++l)
            lines[l] = spaces(int(prefix.size())) + lines[l];
        block.text = prefix + lines.join(QLatin1Char('\n'));
        touch(block);
        for (Pos *pos : {&m_caret, &m_anchor}) {
            if (pos->block == i && pos->offset <= oldPrefix + lines.first().size())
                pos->offset = std::max(0, pos->offset - oldPrefix) + int(prefix.size());
        }
        if (allSame)
            block.blankAfter = std::max(1, block.blankAfter);
        else if (i < to.block)
            block.blankAfter = 0;
        reparse(i);
    }
    endEdit();
}

void MarkdownEditor::insertTable(int rows, int columns)
{
    rows = std::max(1, rows);
    columns = std::max(1, columns);
    QList<QStringList> cells(rows + 1, QStringList(columns, QString()));
    QList<QList<Segment>> segments;
    Block table;
    table.kind = BlockKind::Table;
    table.text = tableText(cells, QList<Align>(columns, Align::None), &segments);
    beginEdit(EditKind::Other);
    placeNewBlock(table, segments[0][0].start);
    endEdit();
}

void MarkdownEditor::insertCodeBlock(const QString &language)
{
    Block &current = m_blocks[m_caret.block];
    beginEdit(EditKind::Other);
    if (current.kind == BlockKind::Paragraph && !current.text.trimmed().isEmpty()) {
        const QString fence = QStringLiteral("```") + language + QLatin1Char('\n');
        current.text = fence + current.text + QStringLiteral("\n```");
        current.kind = BlockKind::CodeFence;
        touch(current);
        m_caret = m_anchor = {m_caret.block, m_caret.offset + int(fence.size())};
    } else {
        Block code;
        code.kind = BlockKind::CodeFence;
        code.text = QStringLiteral("```") + language + QStringLiteral("\n\n```");
        placeNewBlock(code, 4 + int(language.size()));
    }
    endEdit();
}

void MarkdownEditor::insertMathBlock()
{
    Block &current = m_blocks[m_caret.block];
    beginEdit(EditKind::Other);
    if (current.kind == BlockKind::Paragraph && !current.text.trimmed().isEmpty()) {
        current.text = QStringLiteral("$$\n") + current.text + QStringLiteral("\n$$");
        current.kind = BlockKind::MathBlock;
        touch(current);
        m_caret = m_anchor = {m_caret.block, m_caret.offset + 3};
    } else {
        Block math;
        math.kind = BlockKind::MathBlock;
        math.text = QStringLiteral("$$\n\n$$");
        placeNewBlock(math, 3);
    }
    endEdit();
}

void MarkdownEditor::insertRule()
{
    beginEdit(EditKind::Other);
    Block rule;
    rule.kind = BlockKind::Rule;
    rule.text = QStringLiteral("---");
    placeNewBlock(rule, 0);
    const int index = m_caret.block;
    if (index + 1 >= m_blocks.size() || !isTextKind(m_blocks[index + 1].kind)) {
        Block paragraph;
        paragraph.blankAfter = m_blocks[index].blankAfter;
        m_blocks[index].blankAfter = 1;
        insertBlockAt(index + 1, paragraph);
    }
    m_caret = m_anchor = firstPos(index + 1);
    endEdit();
}

void MarkdownEditor::insertParagraph(bool after)
{
    beginEdit(EditKind::Other);
    const int index = m_caret.block;
    Block paragraph;
    paragraph.blankAfter = 1;
    if (after) {
        paragraph.blankAfter = std::max(1, m_blocks[index].blankAfter);
        m_blocks[index].blankAfter = 1;
        insertBlockAt(index + 1, paragraph);
        m_caret = m_anchor = {index + 1, 0};
    } else {
        insertBlockAt(index, paragraph);
        m_caret = m_anchor = {index, 0};
    }
    endEdit();
}

void MarkdownEditor::indentList(bool deeper)
{
    if (m_blocks[m_caret.block].kind == BlockKind::ListItem)
        tab(!deeper);
}

void MarkdownEditor::insertAlert(const QString &kind)
{
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    if (block.kind != BlockKind::Paragraph && block.kind != BlockKind::Heading && block.kind != BlockKind::Quote
        && block.kind != BlockKind::ListItem)
        return;
    const QString marker = QStringLiteral("[!") + kind + QLatin1Char(']');
    beginEdit(EditKind::Other);
    if (block.kind == BlockKind::Quote) {
        static const QRegularExpression alert(
            QStringLiteral("^(\\s*>\\s*)\\[!(NOTE|TIP|IMPORTANT|WARNING|CAUTION)\\]"));
        QStringList lines = block.text.split(QLatin1Char('\n'));
        bool replaced = false;
        for (QString &line : lines) {
            const QRegularExpressionMatch match = alert.match(line);
            if (!match.hasMatch())
                continue;
            line.replace(int(match.capturedStart()), int(match.capturedLength()), match.captured(1) + marker);
            replaced = true;
            break;
        }
        if (!replaced)
            lines.prepend(QStringLiteral("> ") + marker);
        block.text = lines.join(QLatin1Char('\n'));
    } else {
        QStringList out;
        out.append(QStringLiteral("> ") + marker);
        if (block.text.trimmed().isEmpty()) {
            out.append(QStringLiteral("> "));
        } else {
            const QStringList lines = block.text.split(QLatin1Char('\n'));
            for (const QString &line : lines)
                out.append(line.isEmpty() ? QStringLiteral(">") : QStringLiteral("> ") + line);
        }
        block.text = out.join(QLatin1Char('\n'));
        block.kind = BlockKind::Quote;
    }
    touch(block);
    const int split = block.text.indexOf(QLatin1Char('\n'));
    m_caret = m_anchor = {index, split < 0 ? int(block.text.size()) : split + 3};
    reparse(index);
    endEdit();
}

void MarkdownEditor::setTaskStatus(int status)
{
    const auto [from, to] = selectionRange();
    bool change = false;
    for (int i = from.block; i <= to.block && !change; ++i) {
        const Block &block = m_blocks[i];
        if (block.kind != BlockKind::Paragraph && block.kind != BlockKind::ListItem)
            continue;
        const ListInfo info = listInfo(block.text);
        if (!info.task)
            change = true;
        else {
            const bool want = status < 0 ? !info.checked : status > 0;
            change = want != info.checked;
        }
    }
    if (!change)
        return;
    beginEdit(EditKind::Other);
    for (int i = from.block; i <= to.block; ++i) {
        const BlockKind kind = m_blocks[i].kind;
        if (kind != BlockKind::Paragraph && kind != BlockKind::ListItem)
            continue;
        if (!listInfo(m_blocks[i].text).task) {
            Block &block = m_blocks[i];
            QString content = block.text;
            int oldPrefix = 0;
            if (kind == BlockKind::ListItem) {
                const ContentMap map = contentMap(block);
                oldPrefix = map.sourceOf.first();
                content = map.text;
            }
            const QString prefix = QStringLiteral("- [ ] ");
            block.text = prefix + content;
            touch(block);
            for (Pos *pos : {&m_caret, &m_anchor}) {
                if (pos->block == i)
                    pos->offset = std::max(0, pos->offset - oldPrefix) + int(prefix.size());
            }
            reparse(i);
        }
        // reparse() may have replaced the block.
        Block &block = m_blocks[i];
        const ListInfo info = listInfo(block.text);
        if (!info.task)
            continue;
        const bool want = status < 0 ? !info.checked : status > 0;
        if (info.checked == want)
            continue;
        block.text[info.taskStart + 1] = want ? QLatin1Char('x') : QLatin1Char(' ');
        touch(block);
        reparse(i);
    }
    endEdit();
}

void MarkdownEditor::toggleTask(int index)
{
    Block &block = m_blocks[index];
    const ListInfo info = listInfo(block.text);
    if (!info.task)
        return;
    beginEdit(EditKind::Other);
    block.text[info.taskStart + 1] = info.checked ? QLatin1Char(' ') : QLatin1Char('x');
    touch(block);
    endEdit();
}

void MarkdownEditor::insertFootnote()
{
    // The next free number, a reference at the caret and its note at the end.
    int number = 1;
    static const QRegularExpression used(QStringLiteral("\\[\\^(\\d+)\\]"));
    for (const Block &block : std::as_const(m_blocks)) {
        QRegularExpressionMatchIterator it = used.globalMatch(block.text);
        while (it.hasNext())
            number = std::max(number, it.next().captured(1).toInt() + 1);
    }
    const QString label = QStringLiteral("[^%1]").arg(number);
    beginEdit(EditKind::Other);
    const Pos at = selectionRange().second;
    Block &block = m_blocks[at.block];
    if (!isCodeLike(block.kind)) {
        block.text.insert(at.offset, label);
        touch(block);
        reparse(at.block);
    }
    Block note;
    note.text = label + QStringLiteral(": ");
    m_blocks.last().blankAfter = std::max(1, m_blocks.last().blankAfter);
    insertBlockAt(int(m_blocks.size()), note);
    m_caret = m_anchor = {int(m_blocks.size()) - 1, int(note.text.size())};
    endEdit();
}

void MarkdownEditor::insertLinkReference()
{
    beginEdit(EditKind::Other);
    Block reference;
    reference.text = QStringLiteral("[]: ");
    placeNewBlock(reference, 1);
    endEdit();
}

void MarkdownEditor::insertTableOfContents()
{
    beginEdit(EditKind::Other);
    Block toc;
    toc.text = QStringLiteral("[TOC]");
    placeNewBlock(toc, 5);
    endEdit();
}

void MarkdownEditor::insertFrontMatter()
{
    if (m_blocks.first().kind == BlockKind::FrontMatter) {
        setCaret({0, 4});
        return;
    }
    beginEdit(EditKind::Other);
    Block front;
    front.kind = BlockKind::FrontMatter;
    front.text = QStringLiteral("---\n\n---");
    insertBlockAt(0, front);
    m_caret = m_anchor = {0, 4};
    endEdit();
}

void MarkdownEditor::blockToParagraph()
{
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    Segment inner{0, int(block.text.size())};
    if (block.kind == BlockKind::CodeFence)
        inner = fenceInfo(block.text).code;
    else if (block.kind == BlockKind::MathBlock)
        inner = mathInfo(block.text).latex;
    else if (block.kind != BlockKind::IndentedCode && block.kind != BlockKind::Html)
        return;
    beginEdit(EditKind::Other);
    const int caret = std::clamp(m_caret.offset - inner.start, 0, inner.end - inner.start);
    block.text = block.text.mid(inner.start, inner.end - inner.start).trimmed();
    block.kind = BlockKind::Paragraph;
    touch(block);
    m_caret = m_anchor = {index, std::min(caret, int(block.text.size()))};
    reparse(index);
    endEdit();
}

int MarkdownEditor::caretHeadingLevel() const
{
    const Block &block = m_blocks[m_caret.block];
    if (block.kind == BlockKind::Heading)
        return headingLevel(block);
    return block.kind == BlockKind::Paragraph ? 0 : -1;
}

QString MarkdownEditor::linkAt(const QPoint &viewportPoint)
{
    const qreal contentY = viewportPoint.y() + verticalScrollBar()->value();
    const int index = blockAtY(contentY);
    return render(index)->anchorAt(QPointF(viewportPoint.x() - columnLeft(), contentY - blockY(index)));
}

int MarkdownEditor::selectionWordCount() const
{
    if (!hasSelection())
        return 0;
    return wordCountOf(blocksFromMarkdown(selectedMarkdown()));
}

} // namespace markwell
