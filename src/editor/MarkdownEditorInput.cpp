#include "MarkdownEditor.h"

#include "MarkdownEditor_p.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QMenu>
#include <QMimeData>
#include <QScrollBar>
#include <QTextBlock>

namespace ot {

// ---- Input --------------------------------------------------------------------------------------------

bool MarkdownEditor::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        auto *key = static_cast<QKeyEvent *>(event);
        const Qt::KeyboardModifiers mods = key->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier);
        // Plain typing and editing keys belong to the editor, not to shortcuts.
        if (mods == Qt::NoModifier
            && (!key->text().isEmpty() || key->key() == Qt::Key_Backspace || key->key() == Qt::Key_Delete
                || key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab || key->key() == Qt::Key_Return
                || key->key() == Qt::Key_Enter || key->key() == Qt::Key_Home || key->key() == Qt::Key_End)) {
            event->accept();
            return true;
        }
    }
    return QAbstractScrollArea::event(event);
}

bool MarkdownEditor::focusNextPrevChild(bool)
{
    return false;
}

void MarkdownEditor::keyPressEvent(QKeyEvent *event)
{
    const Qt::KeyboardModifiers mods = event->modifiers();
    const bool shift = mods & Qt::ShiftModifier;
    const bool ctrl = mods & Qt::ControlModifier;
    const bool alt = mods & Qt::AltModifier;

    if (event->matches(QKeySequence::Undo)) {
        undo();
        return;
    }
    if (event->matches(QKeySequence::Redo)) {
        redo();
        return;
    }
    if (event->matches(QKeySequence::Copy)) {
        copy();
        return;
    }
    if (event->matches(QKeySequence::Cut)) {
        cut();
        return;
    }
    if (event->matches(QKeySequence::Paste)) {
        paste();
        return;
    }
    if (event->matches(QKeySequence::SelectAll)) {
        selectAll();
        return;
    }

    const auto horizontal = [&](bool right) {
        if (hasSelection() && !shift) {
            const auto [from, to] = selectionRange();
            moveCaret(right ? to : from, false);
            return;
        }
        Pos target = right ? (ctrl ? nextWord(m_caret) : nextChar(m_caret))
                           : (ctrl ? previousWord(m_caret) : previousChar(m_caret));
        // Rules are passed over, unless selecting.
        if (!shift && target.block != m_caret.block && m_blocks[target.block].kind == BlockKind::Rule)
            target = right ? nextChar(lastPos(target.block)) : previousChar(firstPos(target.block));
        m_preferredX = -1;
        moveCaret(target, shift);
    };

    switch (event->key()) {
    case Qt::Key_Left:
        horizontal(false);
        return;
    case Qt::Key_Right:
        horizontal(true);
        return;
    case Qt::Key_Up:
    case Qt::Key_Down: {
        const int direction = event->key() == Qt::Key_Up ? -1 : 1;
        if (ctrl) {
            verticalScrollBar()->setValue(verticalScrollBar()->value() + direction * verticalScrollBar()->singleStep());
            return;
        }
        Pos target;
        const qreal preferred = m_preferredX;
        if (verticalTarget(m_caret, direction, target)) {
            const qreal keep = m_preferredX >= 0 ? m_preferredX : preferred;
            moveCaret(target, shift);
            m_preferredX = keep;
        } else if (direction > 0 && !shift && !isTextKind(m_blocks[m_caret.block].kind)
                   && m_caret.block == m_blocks.size() - 1) {
            // Below the last block, when it is not text: a new paragraph to type in.
            insertParagraph(true);
        }
        return;
    }
    case Qt::Key_Home:
        moveCaret(ctrl ? docStart() : lineStart(m_caret), shift);
        return;
    case Qt::Key_End:
        moveCaret(ctrl ? docEnd() : lineEnd(m_caret), shift);
        return;
    case Qt::Key_PageUp:
    case Qt::Key_PageDown: {
        const int direction = event->key() == Qt::Key_PageUp ? -1 : 1;
        const QRectF caret = caretRectInViewport();
        QScrollBar *bar = verticalScrollBar();
        bar->setValue(bar->value() + direction * viewport()->height() * 9 / 10);
        moveCaret(positionAt(QPoint(int(caret.center().x()), int(caret.center().y()))), shift);
        return;
    }
    case Qt::Key_Backspace:
        backspace(ctrl);
        return;
    case Qt::Key_Delete:
        deleteForward(ctrl);
        return;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (ctrl) {
            if (inTable())
                tableInsertRow(true);
            else
                insertParagraph(true);
        } else if (shift) {
            softBreak();
        } else {
            enter();
        }
        return;
    case Qt::Key_Tab:
        tab(false);
        return;
    case Qt::Key_Backtab:
        tab(true);
        return;
    case Qt::Key_Escape:
        if (hasSelection())
            moveCaret(m_caret, false);
        return;
    default:
        break;
    }

    const QString text = event->text();
    if (!text.isEmpty() && (!ctrl || alt) && text.at(0).isPrint()) {
        insertText(text);
        return;
    }
    QAbstractScrollArea::keyPressEvent(event);
}

void MarkdownEditor::inputMethodEvent(QInputMethodEvent *event)
{
    const bool hadPreedit = !m_preedit.isEmpty();
    m_preedit = event->preeditString();
    m_preeditCursor = int(m_preedit.size());
    for (const QInputMethodEvent::Attribute &attribute : event->attributes()) {
        if (attribute.type == QInputMethodEvent::Cursor)
            m_preeditCursor = attribute.start;
    }
    if (!event->commitString().isEmpty()) {
        if (event->replacementLength() > 0 && !hasSelection()) {
            const int from = std::max(0, m_caret.offset + event->replacementStart());
            m_anchor = {m_caret.block, from};
            m_caret = {m_caret.block, std::min(int(m_blocks[m_caret.block].text.size()), from + event->replacementLength())};
        }
        insertText(event->commitString());
    } else if (hadPreedit || !m_preedit.isEmpty()) {
        if (hasSelection() && !m_preedit.isEmpty())
            deleteSelection();
        relayout();
        ensureCaretVisible();
    }
    event->accept();
}

QVariant MarkdownEditor::inputMethodQuery(Qt::InputMethodQuery query) const
{
    switch (query) {
    case Qt::ImEnabled:
        return true;
    case Qt::ImCursorRectangle:
        return caretRectInViewport().toAlignedRect().translated(viewport()->pos());
    case Qt::ImFont: {
        const Block &cur = m_blocks.at(m_caret.block);
        if (cur.kind == BlockKind::Heading)
            return m_theme.headingFont(headingLevel(cur), m_zoom);
        if (cur.kind == BlockKind::CodeFence || cur.kind == BlockKind::IndentedCode || cur.kind == BlockKind::FrontMatter)
            return m_theme.monoFont(m_zoom);
        return m_theme.bodyFont(m_zoom);
    }
    case Qt::ImCursorPosition:
        return m_caret.offset;
    case Qt::ImAnchorPosition:
        return m_anchor.block == m_caret.block ? m_anchor.offset : m_caret.offset;
    case Qt::ImSurroundingText:
        return m_blocks.at(m_caret.block).text;
    case Qt::ImCurrentSelection:
        return selectedMarkdown();
    case Qt::ImHints:
        return int(Qt::ImhMultiLine);
    default:
        return QAbstractScrollArea::inputMethodQuery(query);
    }
}

void MarkdownEditor::mousePressEvent(QMouseEvent *event)
{
    setFocus(Qt::MouseFocusReason);
    const QPoint point = event->position().toPoint();
    const qreal contentY = point.y() + verticalScrollBar()->value();
    const int index = blockAtY(contentY);
    RenderedBlock *r = render(index);
    const QPointF local(point.x() - columnLeft(), contentY - blockY(index));

    if (event->button() == Qt::LeftButton) {
        for (const Decoration &decoration : r->decorations) {
            if (decoration.type == Decoration::Checkbox && decoration.rect.adjusted(-4, -4, 4, 4).contains(local)) {
                toggleTask(index);
                return;
            }
        }
        if ((event->modifiers() & Qt::ControlModifier) || isTableOfContents(m_blocks[index])) {
            const QString href = r->anchorAt(local);
            if (!href.isEmpty()) {
                emit linkActivated(href);
                return;
            }
        }
        // Clicking a picture shows its source with the description selected, as in Typora.
        Segment alt;
        if (!(event->modifiers() & Qt::ShiftModifier) && imageDescriptionAt(index, local, alt)) {
            m_anchor = {index, alt.start};
            m_caret = {index, alt.end};
            m_dragging = false;
            m_clickCount = 1;
            m_lastClick.restart();
            m_lastClickPos = point;
            updateCaret();
            return;
        }
        const bool near = (point - m_lastClickPos).manhattanLength() < QApplication::startDragDistance() * 2;
        if (m_clickCount == 2 && near && m_lastClick.elapsed() < QApplication::doubleClickInterval()) {
            // Third click: the whole block.
            m_clickCount = 3;
            m_anchor = firstPos(index);
            m_caret = lastPos(index);
            m_dragging = false;
            updateCaret();
            return;
        }
        m_clickCount = 1;
        m_lastClick.restart();
        m_lastClickPos = point;
        const Pos pos = positionAt(point);
        m_caret = pos;
        if (!(event->modifiers() & Qt::ShiftModifier))
            m_anchor = pos;
        m_preferredX = -1;
        m_dragging = true;
        m_lastMousePos = point;
        updateCaret();
        return;
    }
    if (event->button() == Qt::RightButton) {
        const Pos pos = positionAt(point);
        const auto [from, to] = selectionRange();
        if (!hasSelection() || pos < from || to < pos)
            moveCaret(pos, false);
    }
}

bool MarkdownEditor::imageDescriptionAt(int index, const QPointF &local, Segment &description)
{
    const Block &block = m_blocks[index];
    if (!block.text.contains(QLatin1String("![")))
        return false;
    RenderedBlock *r = render(index);
    const int hit = r->doc->documentLayout()->hitTest(local - r->docOffset, Qt::ExactHit);
    if (hit < 0)
        return false;
    // The hit is the picture's position or the one after it, by which half was clicked.
    int picture = -1;
    for (const int position : {hit, hit - 1}) {
        if (position < 0)
            continue;
        const QTextBlock textBlock = r->doc->findBlock(position);
        for (QTextBlock::iterator it = textBlock.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (position >= fragment.position() && position < fragment.position() + fragment.length()
                && fragment.charFormat().isImageFormat())
                picture = position;
        }
        if (picture >= 0)
            break;
    }
    if (picture < 0)
        return false;
    const int source = r->toSource(picture);
    const ContentMap map = contentMap(block);
    std::function<bool(const QList<InlineNode> &)> find = [&](const QList<InlineNode> &nodes) {
        for (const InlineNode &node : nodes) {
            // Shown, the picture stands after its source; otherwise for all of it.
            if (node.type == InlineType::Image && (map.map(node.start) == source || map.map(node.end) == source)) {
                description = {map.map(node.innerStart), map.map(node.innerEnd)};
                return true;
            }
            if (find(node.children))
                return true;
        }
        return false;
    };
    return find(cachedInline(map.text, &m_references));
}

void MarkdownEditor::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    const QPoint point = event->position().toPoint();
    const Pos pos = positionAt(point);
    const QString &text = m_blocks[pos.block].text;
    int start = pos.offset;
    int end = pos.offset;
    if (end < text.size() && isWordChar(text.at(end))) {
        while (start > 0 && isWordChar(text.at(start - 1)) && !isCjk(text.at(start - 1)) == !isCjk(text.at(end)))
            --start;
        while (end < text.size() && isWordChar(text.at(end)))
            ++end;
    } else if (start > 0 && isWordChar(text.at(start - 1))) {
        while (start > 0 && isWordChar(text.at(start - 1)))
            --start;
    }
    m_anchor = clamp({pos.block, start});
    m_caret = clamp({pos.block, end});
    m_clickCount = 2;
    m_lastClick.restart();
    m_lastClickPos = point;
    m_dragging = false;
    updateCaret();
}

void MarkdownEditor::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint point = event->position().toPoint();
    m_lastMousePos = point;
    if (m_dragging && (event->buttons() & Qt::LeftButton)) {
        const Pos pos = positionAt(point);
        if (pos != m_caret) {
            m_caret = pos;
            updateCaret();
        }
        if (point.y() < 0 || point.y() > viewport()->height())
            m_autoScroll.start(40, this);
        else
            m_autoScroll.stop();
        return;
    }
    // A pointing hand over things that act on a click.
    const qreal contentY = point.y() + verticalScrollBar()->value();
    const int index = blockAtY(contentY);
    RenderedBlock *r = render(index);
    const QPointF local(point.x() - columnLeft(), contentY - blockY(index));
    bool hand = false;
    for (const Decoration &decoration : r->decorations) {
        if (decoration.type == Decoration::Checkbox && decoration.rect.adjusted(-4, -4, 4, 4).contains(local))
            hand = true;
    }
    if (!hand && (event->modifiers() & Qt::ControlModifier) && !r->anchorAt(local).isEmpty())
        hand = true;
    const QString href = r->anchorAt(local);
    viewport()->setToolTip(href.isEmpty() ? QString() : href + tr("\nCtrl+Click to open"));
    viewport()->setCursor(hand ? Qt::PointingHandCursor : Qt::IBeamCursor);
}

void MarkdownEditor::mouseReleaseEvent(QMouseEvent *event)
{
    Q_UNUSED(event);
    m_dragging = false;
    m_autoScroll.stop();
    if (hasSelection() && QApplication::clipboard()->supportsSelection()) {
        auto *mime = new QMimeData;
        mime->setText(selectedMarkdown());
        QApplication::clipboard()->setMimeData(mime, QClipboard::Selection);
    }
}

void MarkdownEditor::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        const int steps = event->angleDelta().y() > 0 ? 1 : event->angleDelta().y() < 0 ? -1 : 0;
        if (steps != 0)
            emit zoomRequested(steps);
        event->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(event);
}

void MarkdownEditor::focusInEvent(QFocusEvent *event)
{
    QAbstractScrollArea::focusInEvent(event);
    m_caretVisible = true;
    m_blink.start(QApplication::cursorFlashTime() > 0 ? QApplication::cursorFlashTime() / 2 : 530, this);
    viewport()->update();
}

void MarkdownEditor::focusOutEvent(QFocusEvent *event)
{
    QAbstractScrollArea::focusOutEvent(event);
    m_blink.stop();
    viewport()->update();
}

void MarkdownEditor::changeEvent(QEvent *event)
{
    QAbstractScrollArea::changeEvent(event);
    // As Typora: while the window is in the background, the block with the
    // caret shows as it reads, its syntax hidden.
    if (event->type() == QEvent::ActivationChange && isActiveWindow() != m_reveal) {
        m_reveal = isActiveWindow();
        relayout();
        viewport()->update();
    }
}

void MarkdownEditor::timerEvent(QTimerEvent *event)
{
    if (event->timerId() == m_trimTimer.timerId()) {
        m_trimTimer.stop();
        trimRenders();
        return;
    }
    if (event->timerId() == m_blink.timerId()) {
        m_caretVisible = !m_caretVisible;
        const QRectF caret = caretRectInViewport();
        viewport()->update(caret.toAlignedRect().adjusted(-2, -2, 2, 2));
        return;
    }
    if (event->timerId() == m_autoScroll.timerId()) {
        QScrollBar *bar = verticalScrollBar();
        const int y = m_lastMousePos.y();
        const int delta = y < 0 ? y : y - viewport()->height();
        bar->setValue(bar->value() + delta / 2);
        const Pos pos = positionAt(QPoint(m_lastMousePos.x(), std::clamp(y, 0, viewport()->height())));
        if (pos != m_caret) {
            m_caret = pos;
            relayout();
            viewport()->update();
        }
        return;
    }
    QAbstractScrollArea::timerEvent(event);
}

void MarkdownEditor::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu(this);
    if (m_contextMenu)
        m_contextMenu(&menu, viewport()->mapFrom(this, event->pos()));
    if (!menu.isEmpty())
        menu.exec(event->globalPos());
}

void MarkdownEditor::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls() || event->mimeData()->hasText() || event->mimeData()->hasImage())
        event->acceptProposedAction();
}

void MarkdownEditor::dragMoveEvent(QDragMoveEvent *event)
{
    event->acceptProposedAction();
    const Pos pos = positionAt(event->position().toPoint());
    if (pos != m_caret) {
        m_caret = m_anchor = pos;
        relayout();
        viewport()->update();
    }
}

void MarkdownEditor::dropEvent(QDropEvent *event)
{
    const QMimeData *mime = event->mimeData();
    if (mime->hasUrls()) {
        QStringList documents;
        QList<QUrl> others;
        for (const QUrl &url : mime->urls()) {
            const QString suffix = QFileInfo(url.toLocalFile()).suffix().toLower();
            if (url.isLocalFile()
                && (suffix == QLatin1String("md") || suffix == QLatin1String("markdown")
                    || suffix == QLatin1String("mdown") || suffix == QLatin1String("mkd")
                    || suffix == QLatin1String("mkdn") || suffix == QLatin1String("txt")))
                documents.append(url.toLocalFile());
            else
                others.append(url);
        }
        for (const QString &path : std::as_const(documents))
            emit openFileRequested(path);
        if (!others.isEmpty()) {
            QMimeData rest;
            rest.setUrls(others);
            m_caret = m_anchor = positionAt(event->position().toPoint());
            pasteMime(&rest, false);
        }
        event->acceptProposedAction();
        return;
    }
    m_caret = m_anchor = positionAt(event->position().toPoint());
    pasteMime(mime, false);
    event->acceptProposedAction();
    setFocus();
}

} // namespace ot
