#include "MarkdownEditor.h"

#include "MarkdownEditor_p.h"

#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>

namespace markwell {

// ---- Printing -------------------------------------------------------------------------------------

std::vector<std::unique_ptr<RenderedBlock>> MarkdownEditor::renderForPrint(qreal width, const EditorTheme &theme) const
{
    QList<int> numbers;
    QList<int> depths;
    numberLists(m_blocks, numbers, depths);
    QList<TocEntry> toc;
    for (const Heading &heading : headingsOf(m_blocks))
        toc.append({heading.level, heading.title});
    std::vector<std::unique_ptr<RenderedBlock>> out;
    for (int i = 0; i < m_blocks.size(); ++i) {
        RenderContext context;
        context.theme = &theme;
        context.width = width;
        context.zoom = 1.0;
        context.listNumber = numbers[i];
        context.listDepth = depths[i];
        context.baseDir = m_baseDir;
        context.references = &m_references;
        context.images = m_images;
        context.print = true;
        context.toc = &toc;
        context.mathNumber = mathNumberForBlock(i);
        context.mathLabels = m_mathLabels.isEmpty() ? nullptr : &m_mathLabels;
        context.mathLabelsContext = m_mathLabelsContext;
        out.push_back(renderBlock(m_blocks[i], context));
    }
    return out;
}

// ---- Painting ---------------------------------------------------------------------------------------

namespace {

void paintDecorations(QPainter &painter, const RenderedBlock &block, const EditorTheme &theme, qreal zoom,
                      bool foreground)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    for (const Decoration &decoration : block.decorations) {
        const QRectF rect = decoration.rect;
        switch (decoration.type) {
        case Decoration::CodeBox:
            if (foreground)
                break;
            painter.setPen(QPen(theme.codeBorder, 1));
            painter.setBrush(theme.codeBackground);
            painter.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), 3 * zoom, 3 * zoom);
            break;
        case Decoration::MathBox:
            if (foreground)
                break;
            // A card lifted off the page: a soft shadow under its bottom edge.
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme.cardShadow);
            painter.drawRoundedRect(rect.adjusted(0, 0, 0, std::max(1.0, std::round(1.5 * zoom))), 3 * zoom, 3 * zoom);
            painter.setPen(QPen(theme.codeBorder, 1));
            painter.setBrush(theme.background);
            painter.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), 3 * zoom, 3 * zoom);
            break;
        case Decoration::MathSource:
            if (!foreground)
                painter.fillRect(rect.adjusted(1, 0, -1, 0), theme.mathSourceBackground);
            break;
        case Decoration::QuoteBar:
            if (!foreground)
                painter.fillRect(rect, theme.quoteBar);
            break;
        case Decoration::Rule:
            if (!foreground)
                painter.fillRect(rect, theme.rule);
            break;
        case Decoration::HeadingRule:
            if (!foreground)
                painter.fillRect(rect, theme.headingRule);
            break;
        case Decoration::Bullet: {
            if (!foreground)
                break;
            const int style = decoration.level;
            if (style == 0) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme.text);
                painter.drawEllipse(rect);
            } else if (style == 1) {
                painter.setPen(QPen(theme.text, 1));
                painter.setBrush(Qt::NoBrush);
                painter.drawEllipse(rect.adjusted(0.5, 0.5, -0.5, -0.5));
            } else {
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme.text);
                painter.drawRect(rect);
            }
            break;
        }
        case Decoration::Number: {
            if (!foreground)
                break;
            painter.setPen(theme.text);
            painter.setFont(theme.bodyFont(zoom));
            painter.drawText(QPointF(rect.left(), rect.bottom()), decoration.text);
            break;
        }
        case Decoration::Checkbox: {
            if (!foreground)
                break;
            const QRectF box = rect.adjusted(0.5, 0.5, -0.5, -0.5);
            if (theme.squareCheckboxes) {
                // Night's: an outlined square, ticked in the text's colour.
                painter.setPen(QPen(theme.text, 1));
                painter.setBrush(Qt::NoBrush);
                painter.drawRect(box.adjusted(1, 1, -1, -1));
                if (decoration.checked) {
                    QPainterPath tick;
                    tick.moveTo(box.left() + box.width() * 0.28, box.top() + box.height() * 0.5);
                    tick.lineTo(box.left() + box.width() * 0.45, box.top() + box.height() * 0.7);
                    tick.lineTo(box.left() + box.width() * 0.75, box.top() + box.height() * 0.28);
                    painter.setPen(QPen(theme.text, std::max(1.0, 1.3 * zoom), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    painter.drawPath(tick);
                }
            } else if (decoration.checked) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme.dark ? theme.link : QColor(0x00, 0x75, 0xff));
                painter.drawRoundedRect(box, 2.5 * zoom, 2.5 * zoom);
                QPainterPath tick;
                tick.moveTo(box.left() + box.width() * 0.22, box.top() + box.height() * 0.52);
                tick.lineTo(box.left() + box.width() * 0.42, box.top() + box.height() * 0.72);
                tick.lineTo(box.left() + box.width() * 0.78, box.top() + box.height() * 0.3);
                painter.setPen(QPen(Qt::white, std::max(1.5, 1.8 * zoom), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(tick);
            } else {
                painter.setPen(QPen(theme.dark ? theme.muted : QColor(0x76, 0x76, 0x76), 1));
                painter.setBrush(theme.background);
                painter.drawRoundedRect(box, 2.5 * zoom, 2.5 * zoom);
            }
            break;
        }
        case Decoration::Label: {
            if (!foreground)
                break;
            // "Math ✓": small and muted, the tick when the formula typesets.
            QFont font = theme.bodyFont(zoom);
            font.setPixelSize(std::max(8, qRound(theme.fontSize * zoom * 0.75)));
            painter.setFont(font);
            painter.setPen(theme.marker);
            const qreal tick = decoration.checked ? std::round(14 * zoom) : 0;
            painter.drawText(rect.adjusted(0, 0, -tick, 0), Qt::AlignRight | Qt::AlignVCenter, decoration.text);
            if (decoration.checked) {
                const QRectF box(rect.right() - std::round(10 * zoom), rect.center().y() - 4 * zoom, 9 * zoom, 7 * zoom);
                QPainterPath path;
                path.moveTo(box.left(), box.top() + box.height() * 0.5);
                path.lineTo(box.left() + box.width() * 0.35, box.bottom());
                path.lineTo(box.right(), box.top());
                painter.setPen(QPen(theme.text, std::max(1.2, 1.6 * zoom), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(path);
            }
            break;
        }
        case Decoration::CodeSpan:
            // Inline code: a box hugging the text, not the whole line.
            if (!foreground) {
                painter.setPen(QPen(theme.inlineCodeBorder, 1));
                painter.setBrush(theme.inlineCodeBackground);
                painter.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), 3 * zoom, 3 * zoom);
            }
            break;
        case Decoration::Pill:
            if (!foreground) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme.footnoteBackground);
                painter.drawRoundedRect(rect, 3 * zoom, 3 * zoom);
            }
            break;
        }
    }
    painter.restore();
}

void paintDocument(QPainter &painter, const RenderedBlock &block, const EditorTheme &theme, const QRectF &clip)
{
    painter.save();
    painter.translate(block.docOffset);
    QAbstractTextDocumentLayout::PaintContext context;
    context.palette.setColor(QPalette::Text, theme.text);
    context.clip = clip.translated(-block.docOffset);
    context.cursorPosition = -1;
    block.doc->documentLayout()->draw(&painter, context);
    painter.restore();
}

} // namespace

void MarkdownEditor::paintRendered(QPainter &painter, const RenderedBlock &block, const EditorTheme &theme,
                                   const QRectF &clip, qreal zoom)
{
    paintDecorations(painter, block, theme, zoom, false);
    paintDocument(painter, block, theme, clip);
    paintDecorations(painter, block, theme, zoom, true);
}

void MarkdownEditor::paintBlock(QPainter &painter, int index, const QPointF &origin, const QRect &clip)
{
    RenderedBlock *r = render(index);
    painter.save();
    painter.translate(origin);
    const QRectF localClip = QRectF(clip).translated(-origin);
    if (m_focusMode && index != m_caret.block)
        painter.setOpacity(0.32);

    paintDecorations(painter, *r, m_theme, m_zoom, false);

    // Search hits, then the selection, under the text.
    if (!m_searchExpression.pattern().isEmpty()) {
        const auto [from, to] = selectionRange();
        for (const Segment &match : matchesIn(index)) {
            const bool current = from.block == index && to.block == index && from.offset == match.start
                && to.offset == match.end;
            for (const QRectF &rect : r->rangeRects(match.start, match.end))
                painter.fillRect(rect, current ? m_theme.findCurrent : m_theme.findMatch);
        }
    }
    if (hasSelection()) {
        const auto [from, to] = selectionRange();
        if (index >= from.block && index <= to.block) {
            const int s = index == from.block ? from.offset : 0;
            const int e = index == to.block ? to.offset : int(m_blocks[index].text.size());
            QList<QRectF> rects = r->rangeRects(s, e);
            const bool whole = index > from.block && index < to.block;
            if (rects.isEmpty() && (whole || (s <= firstPos(index).offset && e >= lastPos(index).offset && s != e)))
                rects.append(QRectF(0, 0, columnWidth(), r->height));
            QColor selection = m_theme.selection;
            if (!hasFocus())
                selection.setAlpha(150);
            for (const QRectF &rect : std::as_const(rects))
                painter.fillRect(rect, selection);
        }
    }

    paintDocument(painter, *r, m_theme, localClip);
    paintDecorations(painter, *r, m_theme, m_zoom, true);

    if (index == m_caret.block && hasFocus() && m_caretVisible) {
        QRectF caret = r->caretRect(m_caret.offset, m_preedit.isEmpty() ? 0 : m_preeditCursor);
        caret.setWidth(std::max<qreal>(1.0, std::round(1.2 * m_zoom)));
        painter.fillRect(caret, m_theme.caret);
    }
    painter.restore();
}

void MarkdownEditor::paintEvent(QPaintEvent *event)
{
    QPainter painter(viewport());
    painter.fillRect(event->rect(), m_theme.background);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const int scroll = verticalScrollBar()->value();
    const qreal left = columnLeft();
    const QRect clip = event->rect();
    // What is on screen was laid out before (layoutViewport()); should a height
    // still change here, the view is put right after painting.
    ++m_batch;
    m_heightsChanged = false;
    for (int i = blockAtY(clip.top() + scroll - 50); i < m_blocks.size(); ++i) {
        const qreal y = blockY(i) - scroll;
        if (y > clip.bottom())
            break;
        const RenderedBlock *r = render(i);
        if (y + r->height < clip.top())
            continue;
        paintBlock(painter, i, QPointF(left, y), clip);
    }
    --m_batch;
    if (m_heightsChanged)
        applyAnchor();
}

void MarkdownEditor::scrollContentsBy(int, int)
{
    // Scrolled by the user (or by the editor, to show the caret): lay out what came into view.
    if (!m_settingScroll) {
        captureAnchor();
        layoutViewport();
    }
    updateOverlays();
    viewport()->update();
    if (QInputMethod *im = QGuiApplication::inputMethod(); im && hasFocus())
        im->update(Qt::ImCursorRectangle);
}

void MarkdownEditor::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    relayout();
}

} // namespace markwell
