#include "MarkdownEditor.h"

#include "MarkdownEditor_p.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QMimeData>

namespace ot {

namespace {

/// Where a pasted or dropped file goes in the Markdown: spaces would end the link.
QString markdownPath(QString path)
{
    path.replace(QLatin1Char(' '), QStringLiteral("%20"));
    return path;
}

bool isImageFile(const QString &path)
{
    static const QStringList suffixes = {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                         QStringLiteral("gif"), QStringLiteral("bmp"), QStringLiteral("svg"),
                                         QStringLiteral("webp"), QStringLiteral("tif"), QStringLiteral("tiff"),
                                         QStringLiteral("ico")};
    return suffixes.contains(QFileInfo(path).suffix().toLower());
}

} // namespace

// ---- Editing primitives -----------------------------------------------------------

MarkdownEditor::Snapshot MarkdownEditor::snapshot() const
{
    return {m_blocks, m_caret, m_anchor, m_revision};
}

void MarkdownEditor::restore(const Snapshot &state)
{
    m_blocks = state.blocks;
    m_caret = clamp(state.caret);
    m_anchor = clamp(state.anchor);
    m_revision = state.revision;
    m_preferredX = -1;
    relayout();
    ensureCaretVisible();
    emit contentChanged();
    if (isModified() != m_wasModified) {
        m_wasModified = isModified();
        emit modificationChanged(m_wasModified);
    }
    emit caretMoved();
}

void MarkdownEditor::beginEdit(EditKind kind)
{
    const bool merge = kind != EditKind::Other && kind == m_lastEdit && m_caret == m_lastEditCaret
        && m_caret == m_anchor && m_editTimer.elapsed() < 1500;
    if (!merge) {
        Snapshot state = snapshot();
        // Callers hold references into m_blocks across this call; a snapshot
        // sharing that buffer would be changed through them.
        state.blocks.detach();
        m_undo.append(std::move(state));
        while (m_undo.size() > 500)
            m_undo.removeFirst();
    }
    m_redo.clear();
    m_lastEdit = kind;
    m_editTimer.restart();
}

void MarkdownEditor::endEdit()
{
    m_revision = Block::nextRevision();
    if (m_blocks.isEmpty()) {
        Block empty;
        empty.revision = Block::nextRevision();
        m_blocks.append(empty);
    }
    m_caret = clamp(m_caret);
    m_anchor = clamp(m_anchor);
    m_lastEditCaret = m_caret;
    m_preferredX = -1;
    relayout();
    ensureCaretVisible();
    m_caretVisible = true;
    viewport()->update();
    emit contentChanged();
    if (isModified() != m_wasModified) {
        m_wasModified = isModified();
        emit modificationChanged(m_wasModified);
    }
    emit caretMoved();
    if (QInputMethod *im = QGuiApplication::inputMethod(); im && hasFocus())
        im->update(Qt::ImCursorRectangle | Qt::ImSurroundingText);
}

void MarkdownEditor::touch(Block &block)
{
    block.revision = Block::nextRevision();
}

void MarkdownEditor::reparse(int index)
{
    Block &block = m_blocks[index];
    const QList<ParsedBlock> parsed = parseBlocks(block.text);
    if (parsed.size() <= 1) {
        const BlockKind kind = parsed.isEmpty() ? BlockKind::Paragraph : parsed.first().block.kind;
        if (kind != block.kind) {
            block.kind = kind;
            touch(block);
        }
        return;
    }
    QList<Block> pieces;
    for (const ParsedBlock &piece : parsed) {
        Block b = piece.block;
        b.revision = Block::nextRevision();
        pieces.append(b);
    }
    pieces.last().blankAfter = block.blankAfter;
    const auto map = [&](Pos &pos) {
        if (pos.block > index) {
            pos.block += int(pieces.size()) - 1;
            return;
        }
        if (pos.block < index)
            return;
        const int offset = pos.offset;
        for (int j = 0; j < parsed.size(); ++j) {
            const int start = int(parsed[j].start);
            const int end = start + int(parsed[j].block.text.size());
            if (offset <= end) {
                pos = {index + j, std::max(0, offset - start)};
                return;
            }
        }
        pos = {index + int(parsed.size()) - 1, int(parsed.last().block.text.size())};
    };
    map(m_caret);
    map(m_anchor);
    m_blocks.removeAt(index);
    for (int j = 0; j < pieces.size(); ++j)
        m_blocks.insert(index + j, pieces[j]);
}

void MarkdownEditor::removeBlock(int index)
{
    m_blocks.removeAt(index);
    for (Pos *pos : {&m_caret, &m_anchor}) {
        if (pos->block > index)
            --pos->block;
        else if (pos->block == index)
            pos->offset = 0;
    }
    if (m_blocks.isEmpty()) {
        Block empty;
        empty.revision = Block::nextRevision();
        m_blocks.append(empty);
    }
}

void MarkdownEditor::insertBlockAt(int index, const Block &block)
{
    Block b = block;
    b.revision = Block::nextRevision();
    m_blocks.insert(index, b);
    for (Pos *pos : {&m_caret, &m_anchor}) {
        if (pos->block >= index)
            ++pos->block;
    }
}

void MarkdownEditor::replaceRange(Pos from, Pos to, const QString &text)
{
    if (to < from)
        std::swap(from, to);
    std::tie(from, to) = withHiddenFences(from, to);
    if (from.block == to.block && m_blocks[from.block].kind == BlockKind::Table) {
        // Only what is selected inside each cell goes: the pipes between cells stay.
        Block &table = m_blocks[from.block];
        const TableInfo info = tableInfo(table.text);
        for (qsizetype r = info.rows.size() - 1; r >= 0; --r) {
            const QList<Segment> &cells = info.rows[r].cells;
            for (qsizetype c = cells.size() - 1; c >= 0; --c) {
                const int start = std::max(cells[c].start, from.offset);
                const int end = std::min(cells[c].end, to.offset);
                if (start < end)
                    table.text.remove(start, end - start);
            }
        }
        table.text.insert(from.offset, text);
        touch(table);
        m_caret = m_anchor = {from.block, from.offset + int(text.size())};
        reparse(from.block);
        return;
    }
    Block &first = m_blocks[from.block];
    const Block last = m_blocks[to.block];
    first.text = first.text.left(from.offset) + text + last.text.mid(to.offset);
    first.blankAfter = last.blankAfter;
    touch(first);
    for (int i = to.block; i > from.block; --i)
        m_blocks.removeAt(i);
    m_caret = m_anchor = {from.block, from.offset + int(text.size())};
    reparse(from.block);
    m_caret = clamp(m_caret);
    m_anchor = m_caret;
}

void MarkdownEditor::insertText(const QString &input)
{
    if (input.isEmpty())
        return;
    // Typing the closing bracket of a pair steps over it.
    if (!hasSelection() && input.size() == 1
        && (input == QLatin1String(")") || input == QLatin1String("]") || input == QLatin1String("}"))) {
        const QString &current = m_blocks[m_caret.block].text;
        if (m_caret.offset < current.size() && current.at(m_caret.offset) == input.at(0)
            && m_lastEdit == EditKind::Typing && m_caret == m_lastEditCaret) {
            m_caret.offset += 1;
            m_anchor = m_caret;
            m_lastEditCaret = m_caret;
            updateCaret();
            return;
        }
    }
    beginEdit(EditKind::Typing);
    if (hasSelection()) {
        const auto [from, to] = selectionRange();
        replaceRange(from, to, QString());
    }
    Block &block = m_blocks[m_caret.block];
    QString text = input;
    if (block.kind == BlockKind::Table) {
        text.replace(QLatin1Char('\n'), QLatin1Char(' '));
        text.replace(QLatin1Char('|'), QStringLiteral("\\|"));
    }
    // Brackets come in pairs, as in Typora, when nothing follows the caret.
    static const QHash<QChar, QChar> pairs = {{QLatin1Char('('), QLatin1Char(')')},
                                              {QLatin1Char('['), QLatin1Char(']')},
                                              {QLatin1Char('{'), QLatin1Char('}')}};
    const int offset = m_caret.offset;
    const QChar next = offset < block.text.size() ? block.text.at(offset) : QChar(QLatin1Char(' '));
    QString closing;
    // Not where a task box is being typed ("- [ ]").
    static const QRegularExpression listStart(QStringLiteral("^\\s*([-+*]|\\d+[.)])\\s+$"));
    const bool taskBox = text == QLatin1String("[") && listStart.match(block.text.left(offset)).hasMatch();
    if (text.size() == 1 && pairs.contains(text.at(0)) && (next.isSpace() || next == QLatin1Char(')')
                                                           || next == QLatin1Char(']')) && !isCodeLike(block.kind)
        && !taskBox)
        closing = pairs.value(text.at(0));
    block.text.insert(offset, text + closing);
    touch(block);
    m_caret.offset += int(text.size());
    m_anchor = m_caret;
    reparse(m_caret.block);
    endEdit();
}

void MarkdownEditor::typeText(const QString &text)
{
    for (const QChar c : text) {
        if (c == QLatin1Char('\n'))
            enter();
        else
            insertText(QString(c));
    }
}

void MarkdownEditor::deleteSelection()
{
    if (!hasSelection())
        return;
    beginEdit(EditKind::Other);
    const auto [from, to] = selectionRange();
    replaceRange(from, to, QString());
    endEdit();
}

int MarkdownEditor::parentIndent(int index) const
{
    const ListInfo info = listInfo(m_blocks[index].text);
    for (int j = index - 1; j >= 0 && m_blocks[j].kind == BlockKind::ListItem; --j) {
        const ListInfo other = listInfo(m_blocks[j].text);
        if (other.indent < info.indent)
            return other.indent;
    }
    return 0;
}

void MarkdownEditor::setListIndent(int index, int indent)
{
    Block &block = m_blocks[index];
    const ListInfo info = listInfo(block.text);
    const int delta = indent - info.indent;
    if (delta == 0)
        return;
    QStringList lines = block.text.split(QLatin1Char('\n'));
    const Pos before[] = {m_caret, m_anchor};
    Pos *const moved[] = {&m_caret, &m_anchor};
    int oldStart = 0;
    int newStart = 0;
    for (int i = 0; i < lines.size(); ++i) {
        QString &line = lines[i];
        const int oldSize = int(line.size());
        if (delta > 0)
            line.prepend(spaces(delta));
        else
            line.remove(0, std::min(leadingSpaceCount(line), -delta));
        const int change = int(line.size()) - oldSize;
        for (int p = 0; p < 2; ++p) {
            const int within = before[p].offset - oldStart;
            if (before[p].block == index && within >= 0 && within <= oldSize)
                moved[p]->offset = newStart + std::max(0, within + change);
        }
        oldStart += oldSize + 1;
        newStart += int(line.size()) + 1;
    }
    block.text = lines.join(QLatin1Char('\n'));
    touch(block);
}

// ---- Clipboard ---------------------------------------------------------------------------

void MarkdownEditor::copy()
{
    if (!hasSelection())
        return;
    auto *mime = new QMimeData;
    const QString markdown = selectedMarkdown();
    mime->setText(markdown);
    // Other applications get it formatted; this one reads the Markdown back.
    if (m_htmlForCopy && !isCodeLike(m_blocks[m_caret.block].kind))
        mime->setHtml(m_htmlForCopy(markdown));
    QApplication::clipboard()->setMimeData(mime);
}

void MarkdownEditor::copyAsMarkdown()
{
    if (!hasSelection())
        return;
    auto *mime = new QMimeData;
    mime->setText(selectedMarkdown());
    QApplication::clipboard()->setMimeData(mime);
}

void MarkdownEditor::cut()
{
    if (!hasSelection())
        return;
    copy();
    deleteSelection();
}

void MarkdownEditor::paste()
{
    pasteMime(QApplication::clipboard()->mimeData(), false);
}

void MarkdownEditor::pastePlain()
{
    pasteMime(QApplication::clipboard()->mimeData(), true);
}

QString MarkdownEditor::imageMarkdownFor(const QString &path) const
{
    QString target = m_imagePathMapper ? m_imagePathMapper(path) : path;
    // The mapper already applied Preferences › Image. Only when nothing else
    // rewrote the path, and only when relative paths are wanted, shorten it.
    if (m_preferRelativeImages && target == path && !m_baseDir.isEmpty()) {
        const QString relative = QDir(m_baseDir).relativeFilePath(path);
        if (!relative.startsWith(QLatin1String("../../")))
            target = relative;
    }
    return QStringLiteral("![%1](%2)").arg(QFileInfo(path).completeBaseName(), markdownPath(target));
}

void MarkdownEditor::pasteMime(const QMimeData *mime, bool plain)
{
    if (!mime)
        return;
    const BlockKind kind = m_blocks[m_caret.block].kind;
    if (!plain && mime->hasUrls()) {
        QStringList parts;
        for (const QUrl &url : mime->urls()) {
            if (!url.isLocalFile()) {
                parts.clear();
                break;
            }
            const QString path = url.toLocalFile();
            if (isImageFile(path))
                parts.append(imageMarkdownFor(path));
            else
                parts.append(QStringLiteral("[%1](%2)").arg(QFileInfo(path).fileName(), markdownPath(path)));
        }
        if (!parts.isEmpty()) {
            insertMarkdown(parts.join(QLatin1Char(' ')));
            return;
        }
    }
    if (!plain && mime->hasImage() && !mime->hasText() && m_imageSaver) {
        const QImage image = qvariant_cast<QImage>(mime->imageData());
        const QString path = image.isNull() ? QString() : m_imageSaver(image);
        if (!path.isEmpty()) {
            insertMarkdown(QStringLiteral("![image](%1)").arg(markdownPath(path)));
            return;
        }
    }
    if (!mime->hasText())
        return;
    QString text = mime->text();
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (text.isEmpty())
        return;
    if (kind == BlockKind::Table) {
        insertText(text.simplified());
        return;
    }
    insertMarkdown(text);
}

void MarkdownEditor::insertMarkdown(const QString &markdown)
{
    beginEdit(EditKind::Other);
    const auto [from, to] = selectionRange();
    replaceRange(from, to, markdown);
    endEdit();
}

void MarkdownEditor::selectAll()
{
    m_anchor = docStart();
    m_caret = docEnd();
    updateCaret();
}

void MarkdownEditor::selectWord()
{
    const QString &text = m_blocks[m_caret.block].text;
    int start = m_caret.offset;
    int end = m_caret.offset;
    if (end < text.size() && isWordChar(text.at(end))) {
        while (start > 0 && isWordChar(text.at(start - 1)))
            --start;
        while (end < text.size() && isWordChar(text.at(end)))
            ++end;
    } else if (start > 0 && isWordChar(text.at(start - 1))) {
        while (start > 0 && isWordChar(text.at(start - 1)))
            --start;
    }
    m_anchor = clamp({m_caret.block, start});
    m_caret = clamp({m_caret.block, end});
    updateCaret();
}

void MarkdownEditor::selectLine()
{
    const auto [from, to] = selectionRange();
    const QString &text = m_blocks[from.block].text;
    const int endOffset = from.block == to.block ? to.offset : int(text.size());
    const int start = lineStartOf(text, from.offset);
    const int end = lineEndOf(text, std::max(from.offset, endOffset == from.offset ? from.offset : endOffset - 1));
    m_anchor = {from.block, start};
    m_caret = {from.block, end};
    updateCaret();
}

void MarkdownEditor::selectBlock()
{
    const auto [from, to] = selectionRange();
    m_anchor = {from.block, 0};
    m_caret = {to.block, int(m_blocks[to.block].text.size())};
    updateCaret();
}

void MarkdownEditor::deleteWord()
{
    selectWord();
    deleteSelection();
}

void MarkdownEditor::deleteLine()
{
    const int index = m_caret.block;
    const QString &text = m_blocks[index].text;
    int start = lineStartOf(text, m_caret.offset);
    int end = lineEndOf(text, m_caret.offset);
    if (start == 0 && end == text.size()) {
        deleteBlock();
        return;
    }
    if (end < text.size())
        ++end;
    else if (start > 0)
        --start;
    beginEdit(EditKind::Other);
    replaceRange({index, start}, {index, end}, QString());
    endEdit();
}

void MarkdownEditor::deleteBlock()
{
    const auto [from, to] = selectionRange();
    beginEdit(EditKind::Other);
    for (int i = to.block; i >= from.block; --i)
        removeBlock(i);
    m_caret = m_anchor = clamp({std::min(from.block, int(m_blocks.size()) - 1), 0});
    endEdit();
}

void MarkdownEditor::undo()
{
    if (m_undo.isEmpty())
        return;
    m_redo.append(snapshot());
    const Snapshot state = m_undo.takeLast();
    m_lastEdit = EditKind::None;
    restore(state);
}

void MarkdownEditor::redo()
{
    if (m_redo.isEmpty())
        return;
    m_undo.append(snapshot());
    const Snapshot state = m_redo.takeLast();
    m_lastEdit = EditKind::None;
    restore(state);
}

} // namespace ot
