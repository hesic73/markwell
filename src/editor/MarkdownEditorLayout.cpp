#include "MarkdownEditor.h"

#include "EditorOverlays.h"
#include "MarkdownEditor_p.h"

#include <QApplication>
#include <QMenu>
#include <QScrollBar>
#include <QTextBlock>

namespace ot {

// ---- Layout --------------------------------------------------------------------

qreal MarkdownEditor::columnWidth() const
{
    const qreal pad = m_theme.padding * m_zoom;
    // Typora's themes widen the column on wide windows.
    const int window = this->window() ? this->window()->width() : viewport()->width();
    qreal maxWidth = m_theme.maxWidth;
    if (window >= 1800)
        maxWidth = std::max<qreal>(maxWidth, 1200);
    else if (window >= 1400)
        maxWidth = std::max<qreal>(maxWidth, 1024);
    const qreal widest = maxWidth * m_zoom - 2 * pad;
    return std::max<qreal>(160, std::min(widest, viewport()->width() - 2 * pad));
}

qreal MarkdownEditor::columnLeft() const
{
    return std::floor((viewport()->width() - columnWidth()) / 2.0);
}

MarkdownEditor::SlotKey MarkdownEditor::slotKey(int index) const
{
    SlotKey key;
    key.width = columnWidth();
    key.zoom = m_zoom;
    key.theme = m_themeGeneration;
    const Geometry &geometry = m_geometry.value(index);
    key.listNumber = geometry.listNumber;
    key.listDepth = geometry.listDepth;
    key.mathNumber = (m_autoNumberMath && geometry.mathEquationsUsed > 0) ? geometry.mathNumber : 0;
    key.mathLabels = geometry.hasMathRef ? m_mathLabelsContext : 0;
    if (isTableOfContents(m_blocks[index])) {
        QString headings;
        for (const TocEntry &entry : m_toc)
            headings += QString::number(entry.level) + entry.title + QLatin1Char('\n');
        key.reveal = QStringLiteral("toc:%1|").arg(qHash(headings));
    }
    if (index == m_caret.block && m_reveal) {
        key.reveal += revealKey(m_blocks[index], m_caret.offset, &m_references);
        if (!m_preedit.isEmpty())
            key.reveal += QStringLiteral("|ime:%1:%2:%3").arg(m_caret.offset).arg(m_preeditCursor).arg(m_preedit);
    }
    return key;
}

void MarkdownEditor::ensureRendered(int index)
{
    const Block &block = m_blocks[index];
    Slot &slot = m_renders[block.revision];
    slot.lastUse = ++m_useClock;
    const SlotKey key = slotKey(index);
    if (slot.render && slot.key == key && !(slot.render->hasImages && slot.imageGeneration != m_imageGeneration))
        return;
    RenderContext context;
    context.theme = &m_theme;
    context.width = columnWidth();
    context.zoom = m_zoom;
    context.caret = index == m_caret.block && m_reveal ? m_caret.offset : -1;
    context.listNumber = key.listNumber;
    context.listDepth = key.listDepth;
    context.baseDir = m_baseDir;
    context.references = &m_references;
    context.images = m_images;
    context.toc = &m_toc;
    context.mathNumber = key.mathNumber;
    context.mathLabels = m_mathLabels.isEmpty() ? nullptr : &m_mathLabels;
    context.mathLabelsContext = m_mathLabelsContext;
    slot.render = renderBlock(block, context);
    slot.key = key;
    slot.imageGeneration = m_imageGeneration;
    if (index == m_caret.block && !m_preedit.isEmpty())
        applyPreedit(slot.render.get());
}

void MarkdownEditor::applyPreedit(RenderedBlock *render)
{
    const int position = render->toDoc(m_caret.offset);
    QTextBlock block = render->doc->findBlock(position);
    if (!block.isValid() || !block.layout())
        return;
    QTextLayout *layout = block.layout();
    layout->setPreeditArea(position - block.position(), m_preedit);
    QTextLayout::FormatRange underline;
    underline.start = position - block.position();
    underline.length = int(m_preedit.size());
    underline.format.setFontUnderline(true);
    underline.format.setUnderlineStyle(QTextCharFormat::SingleUnderline);
    layout->setFormats({underline});
    render->doc->markContentsDirty(block.position(), block.length());
    render->height = std::ceil(render->docOffset.y() + render->docHeight() + render->bottomPad);
}

RenderedBlock *MarkdownEditor::render(int index)
{
    ensureRendered(index);
    RenderedBlock *r = m_renders[m_blocks[index].revision].render.get();
    Geometry &geometry = m_geometry[index];
    geometry.hasImages = r->hasImages;
    if (!geometry.measured || geometry.height != r->height) {
        const bool moved = geometry.height != r->height;
        geometry.height = r->height;
        geometry.measured = true;
        if (moved) {
            m_ysValid = std::min(m_ysValid, index + 1);
            m_heightsChanged = true;
            if (m_batch == 0)
                applyAnchor();
        }
    }
    return r;
}

qreal MarkdownEditor::gapBetween(const Block &a, const RenderedBlock &ra, const Block &b, const RenderedBlock &rb,
                                 qreal zoom)
{
    if (a.kind == BlockKind::ListItem && b.kind == BlockKind::ListItem && a.blankAfter == 0)
        return std::round(8 * zoom);
    return std::max(ra.marginBottom, rb.marginTop);
}

qreal MarkdownEditor::gapBefore(int index) const
{
    // As gapBetween(), from the margins kept for blocks that are not laid out.
    if (index <= 0)
        return 0;
    const Geometry &a = m_geometry[index - 1];
    const Geometry &b = m_geometry[index];
    if (a.kind == BlockKind::ListItem && b.kind == BlockKind::ListItem && a.blankAfter == 0)
        return std::round(8 * m_zoom);
    return std::max(a.marginBottom, b.marginTop);
}

void MarkdownEditor::renumberLists(int from, int to)
{
    // As numberLists(), over the lists that the blocks in [from, to) belong to
    // or join: numbering starts again after any block that is not a list item.
    int start = from;
    while (start > 0 && m_blocks[start - 1].kind == BlockKind::ListItem)
        --start;
    struct Level {
        int indent;
        int number;
        bool ordered;
    };
    QList<Level> stack;
    for (int i = start; i < m_blocks.size(); ++i) {
        Geometry &geometry = m_geometry[i];
        if (m_blocks[i].kind != BlockKind::ListItem) {
            if (i >= to)
                break;
            stack.clear();
            geometry.listNumber = 1;
            geometry.listDepth = 0;
            continue;
        }
        const ListInfo info = listInfo(m_blocks[i].text);
        while (!stack.isEmpty() && stack.last().indent > info.indent)
            stack.removeLast();
        if (!stack.isEmpty() && stack.last().indent == info.indent && stack.last().ordered == info.ordered)
            ++stack.last().number;
        else if (!stack.isEmpty() && stack.last().indent == info.indent)
            stack.last() = {info.indent, info.number, info.ordered}; // another kind of list starts
        else
            stack.append({info.indent, info.number, info.ordered});
        geometry.listNumber = stack.last().number;
        const int depth = int(stack.size()) - 1;
        // Deeper items are narrower, so their height is no longer known.
        if (geometry.listDepth != depth)
            geometry.measured = false;
        geometry.listDepth = depth;
    }
}

void MarkdownEditor::renumberMath(int from, int changedEnd, bool labelsDirty)
{
    // Recomputes the running equation number incrementally from `from`,
    // stopping as soon as the running count matches the unchanged suffix.
    const int count = int(m_geometry.size());
    int next = from > 0 ? (m_geometry[from - 1].mathNumber + m_geometry[from - 1].mathEquationsUsed) : 1;
    for (int i = from; i < count; ++i) {
        Geometry &geometry = m_geometry[i];
        if (i >= changedEnd && geometry.mathNumber == next)
            break;
        const bool numberChanged = geometry.mathNumber != next;
        geometry.mathNumber = next;
        if (numberChanged && m_autoNumberMath && geometry.mathEquationsUsed > 0)
            geometry.measured = false;
        if (numberChanged && !geometry.mathLabels.isEmpty())
            labelsDirty = true;
        next += geometry.mathEquationsUsed;
    }
    if (labelsDirty)
        rebuildMathLabels();
}

void MarkdownEditor::rebuildMathLabels()
{
    MathLabels labels;
    if (m_mathLabelBlockCount > 0) {
        for (const Geometry &geometry : std::as_const(m_geometry)) {
            for (const MathBlockLabel &entry : geometry.mathLabels) {
                if (entry.autoOffset >= 0) {
                    if (m_autoNumberMath)
                        labels.insert(entry.name, QString::number(geometry.mathNumber + entry.autoOffset));
                } else if (!entry.explicitTag.isEmpty()) {
                    labels.insert(entry.name, entry.explicitTag);
                }
            }
        }
    }
    if (labels != m_mathLabels) {
        m_mathLabels = std::move(labels);
        m_mathLabelsContext = m_mathLabels.isEmpty() ? 0 : math::nextLabelContext();
        for (Geometry &geometry : m_geometry) {
            if (geometry.hasMathRef)
                geometry.measured = false;
        }
    }
}

void MarkdownEditor::syncGeometry()
{
    const int count = int(m_blocks.size());
    const int oldCount = int(m_geometry.size());
    const LayoutKey key{columnWidth(), m_zoom, m_fontGeneration};
    const bool metricsChanged = key != m_layoutKey;
    if (metricsChanged) {
        m_layoutKey = key;
        m_estimator = HeightEstimator(m_theme, key.width, m_zoom);
    }

    // Edits change a stretch of blocks and leave the rest with their revisions:
    // the stretch is found by comparing from both ends, and only it is looked at.
    const auto same = [&](int g, int b) {
        const Geometry &geometry = m_geometry[g];
        const Block &block = m_blocks[b];
        return geometry.revision == block.revision && geometry.kind == block.kind
            && geometry.blankAfter == block.blankAfter;
    };
    int prefix = 0;
    while (prefix < count && prefix < oldCount && same(prefix, prefix))
        ++prefix;
    int suffix = 0;
    while (suffix < count - prefix && suffix < oldCount - prefix && same(oldCount - 1 - suffix, count - 1 - suffix))
        ++suffix;
    const int changedEnd = count - suffix;
    const bool structureChanged = prefix < count || prefix < oldCount;

    if (structureChanged) {
        bool references = false;
        bool headings = false;
        int tocDelta = 0;
        int mathLabelBlockDelta = 0;
        bool mathLabelsDirty = false;
        // Blocks that only moved (by an undo, say) keep what was known of them.
        QHash<quint64, int> moved;
        for (int g = prefix; g < oldCount - suffix; ++g) {
            const Geometry &geometry = m_geometry[g];
            references = references || geometry.definesReference;
            headings = headings || geometry.kind == BlockKind::Heading;
            tocDelta -= geometry.toc ? 1 : 0;
            if (!geometry.mathLabels.isEmpty()) {
                --mathLabelBlockDelta;
                mathLabelsDirty = true;
            }
            if (changedEnd > prefix)
                moved.insert(geometry.revision, g);
        }
        QList<Geometry> middle;
        middle.reserve(changedEnd - prefix);
        for (int i = prefix; i < changedEnd; ++i) {
            const Block &block = m_blocks[i];
            Geometry geometry;
            const auto found = moved.constFind(block.revision);
            if (found != moved.constEnd() && m_geometry[*found].kind == block.kind) {
                geometry = m_geometry[*found];
            } else {
                geometry.revision = block.revision;
                geometry.kind = block.kind;
                geometry.toc = isTableOfContents(block);
                geometry.definesReference =
                    block.kind == BlockKind::Paragraph && block.text.contains(QLatin1String("]:"));
                geometry.hasMathRef = block.text.contains(QLatin1Char('\\'))
                    && (block.text.contains(QLatin1String("\\ref")) || block.text.contains(QLatin1String("\\eqref")));
                if (block.kind == BlockKind::MathBlock) {
                    const MathInfo info = mathInfo(block.text);
                    const QString latex = block.text.mid(info.latex.start, info.latex.end - info.latex.start).trimmed();
                    const MathBlockScan scanned = math::scanDisplayBlock(latex);
                    geometry.mathEquationsUsed = scanned.equationsUsed;
                    geometry.mathLabels = scanned.labels;
                }
            }
            geometry.blankAfter = block.blankAfter;
            references = references || geometry.definesReference;
            headings = headings || geometry.kind == BlockKind::Heading;
            tocDelta += geometry.toc ? 1 : 0;
            if (!geometry.mathLabels.isEmpty()) {
                ++mathLabelBlockDelta;
                mathLabelsDirty = true;
            }
            middle.append(geometry);
        }
        if (count == oldCount) {
            std::copy(middle.cbegin(), middle.cend(), m_geometry.begin() + prefix);
        } else {
            QList<Geometry> next;
            next.reserve(count);
            next.append(m_geometry.constBegin(), m_geometry.constBegin() + prefix);
            next.append(middle);
            next.append(m_geometry.constEnd() - suffix, m_geometry.constEnd());
            m_geometry = std::move(next);
        }
        m_ysValid = std::min(m_ysValid, prefix);

        if (references)
            collectReferences();
        renumberLists(prefix, changedEnd);
        m_mathLabelBlockCount = std::max(0, m_mathLabelBlockCount + mathLabelBlockDelta);
        renumberMath(prefix, changedEnd, mathLabelsDirty);
        // "[TOC]" paragraphs show the headings, so they follow them.
        m_tocCount += tocDelta;
        if (m_tocCount <= 0) {
            m_tocCount = 0;
            m_toc.clear();
        } else if (headings || tocDelta != 0) {
            QList<TocEntry> toc;
            for (const Heading &heading : headingsOf(m_blocks))
                toc.append({heading.level, heading.title});
            if (toc != m_toc) {
                m_toc = toc;
                for (Geometry &geometry : m_geometry) {
                    if (geometry.toc)
                        geometry.measured = false;
                }
            }
        }
    }

    // A new theme, base folder or set of link references changes every layout,
    // though hardly its height: the heights stay, as guesses.
    if (m_themeGeneration != m_geometryTheme || m_imageGeneration != m_geometryImages) {
        const bool all = m_themeGeneration != m_geometryTheme;
        for (Geometry &geometry : m_geometry) {
            if (all || geometry.hasImages)
                geometry.measured = false;
        }
        m_geometryTheme = m_themeGeneration;
        m_geometryImages = m_imageGeneration;
    }
    const int from = metricsChanged ? 0 : prefix;
    const int to = metricsChanged ? count : changedEnd;
    for (int i = from; i < to; ++i) {
        Geometry &geometry = m_geometry[i];
        if (!metricsChanged && geometry.height >= 0)
            continue;
        const BlockMargins margins = blockMargins(m_blocks[i], m_theme, m_zoom);
        geometry.marginTop = margins.top;
        geometry.marginBottom = margins.bottom;
        geometry.height = m_estimator.estimate(m_blocks[i], geometry.listDepth, int(m_toc.size()));
        geometry.measured = false;
    }
    if (metricsChanged)
        m_ysValid = 0;

    if (structureChanged) {
        // An edit keeps the scroll position, as before.
        captureAnchor();
    } else {
        m_viewAnchor.block = std::clamp(m_viewAnchor.block, 0, std::max(0, count - 1));
    }
}

void MarkdownEditor::ensureYs() const
{
    const int count = int(m_blocks.size());
    if (m_ys.size() != count) {
        m_ys.resize(count);
        m_ysValid = std::min(m_ysValid, count);
    }
    if (m_ysValid >= count && count > 0)
        return;
    int i = std::max(0, m_ysValid);
    qreal y = i == 0 ? std::round((m_theme.padding + 20) * m_zoom) : m_ys[i - 1] + m_geometry[i - 1].height;
    for (; i < count; ++i) {
        y += gapBefore(i);
        m_ys[i] = y;
        y += m_geometry[i].height;
    }
    m_contentHeight = y + std::round(100 * m_zoom);
    m_ysValid = count;
}

qreal MarkdownEditor::blockY(int index) const
{
    ensureYs();
    return m_ys.value(index);
}

int MarkdownEditor::anchorIndexAt(qreal contentY) const
{
    ensureYs();
    if (m_ys.isEmpty())
        return 0;
    const auto it = std::upper_bound(m_ys.cbegin(), m_ys.cend(), contentY);
    int index = std::max(0, int(it - m_ys.cbegin()) - 1);
    // Below the block, in the gap above the next: that is the next one's.
    if (index + 1 < m_ys.size() && contentY >= m_ys[index] + m_geometry[index].height)
        ++index;
    return index;
}

void MarkdownEditor::captureAnchor()
{
    if (m_blocks.isEmpty())
        return;
    const qreal value = verticalScrollBar()->value();
    const int index = anchorIndexAt(value);
    m_viewAnchor = {index, value - blockY(index)};
}

void MarkdownEditor::applyAnchor()
{
    if (m_blocks.isEmpty())
        return;
    ensureYs();
    m_heightsChanged = false;
    QScrollBar *bar = verticalScrollBar();
    const int extra = m_typewriter ? viewport()->height() / 2 : 0;
    const int anchor = std::clamp(m_viewAnchor.block, 0, int(m_blocks.size()) - 1);
    const int value = qRound(m_ys[anchor] + m_viewAnchor.offset);
    m_settingScroll = true;
    bar->setRange(0, std::max(0, int(std::ceil(m_contentHeight)) - viewport()->height() + extra));
    bar->setPageStep(viewport()->height());
    bar->setValue(value);
    m_settingScroll = false;
    // At either end of the range the view cannot follow the anchor: the anchor follows the view.
    if (bar->value() != value)
        captureAnchor();
    viewport()->update();
}

void MarkdownEditor::layoutViewport()
{
    if (m_blocks.isEmpty())
        return;
    const qreal height = viewport()->height();
    // Measuring can bring blocks on screen (when guesses were too tall), so
    // it goes on until what is on screen and a screen around it is measured.
    for (int round = 0; round < 6; ++round) {
        ++m_batch;
        bool changed = false;
        // The anchor first: the other blocks are kept still relative to it.
        m_viewAnchor.block = std::clamp(m_viewAnchor.block, 0, int(m_blocks.size()) - 1);
        m_heightsChanged = false;
        render(m_viewAnchor.block);
        changed = m_heightsChanged;
        ensureYs();
        const qreal top = m_ys[m_viewAnchor.block] + m_viewAnchor.offset;
        for (int i = anchorIndexAt(top - height); i < m_blocks.size(); ++i) {
            // Positions from before this round; close enough to tell what is near.
            if (m_ys[i] - gapBefore(i) > top + 2 * height)
                break;
            render(i);
        }
        changed = changed || m_heightsChanged;
        --m_batch;
        applyAnchor();
        if (!changed)
            break;
    }
    if (m_renders.size() > 300 && !m_trimTimer.isActive())
        m_trimTimer.start(0, this);
}

void MarkdownEditor::measureAround(int block)
{
    if (block < 0 || block >= m_blocks.size())
        return;
    const qreal height = viewport()->height();
    ++m_batch;
    qreal room = 0;
    for (int i = block; i >= 0 && room < height; --i) {
        if (!m_geometry[i].measured)
            render(i);
        room += m_geometry[i].height + gapBefore(i);
    }
    room = 0;
    for (int i = block + 1; i < m_blocks.size() && room < height; ++i) {
        if (!m_geometry[i].measured)
            render(i);
        room += m_geometry[i].height + gapBefore(i);
    }
    --m_batch;
    applyAnchor();
}

void MarkdownEditor::trimRenders()
{
    // Each laid-out block holds a QTextDocument: keep those used last, which
    // are the ones on screen and near it, and the caret's.
    constexpr qsizetype Keep = 200;
    if (m_renders.size() <= Keep)
        return;
    QList<quint64> uses;
    uses.reserve(m_renders.size());
    for (const Slot &slot : std::as_const(m_renders))
        uses.append(slot.lastUse);
    std::nth_element(uses.begin(), uses.end() - Keep, uses.end());
    const quint64 oldest = *(uses.end() - Keep);
    const quint64 caret = m_blocks.at(m_caret.block).revision;
    for (auto it = m_renders.begin(); it != m_renders.end();) {
        if (it->lastUse < oldest && it.key() != caret)
            it = m_renders.erase(it);
        else
            ++it;
    }
}

void MarkdownEditor::relayout()
{
    syncGeometry();
    if (m_blocks.isEmpty())
        return;
    // The block the caret left showed its syntax; off screen, its height is no longer known.
    const quint64 caretRevision = m_blocks.at(m_caret.block).revision;
    if (caretRevision != m_caretRevision) {
        if (m_caretIndex < m_geometry.size() && m_geometry[m_caretIndex].revision == m_caretRevision)
            m_geometry[m_caretIndex].measured = false;
        m_caretRevision = caretRevision;
    }
    m_caretIndex = m_caret.block;
    ++m_batch;
    render(m_caret.block);
    --m_batch;
    layoutViewport();
    updateOverlays();
}

void MarkdownEditor::updateOverlays()
{
    if (m_blocks.isEmpty() || m_caret.block >= m_geometry.size())
        return;
    const Block &block = m_blocks[m_caret.block];
    const qreal top = blockY(m_caret.block) - verticalScrollBar()->value();
    const qreal left = columnLeft();
    const qreal width = columnWidth();

    // The code block's language, under its bottom right corner.
    FenceInfo fence;
    if (block.kind == BlockKind::CodeFence)
        fence = fenceInfo(block.text);
    if (m_reveal && fence.codeLines) {
        if (!m_languageField) {
            m_languageField = new CodeLanguageField(viewport());
            m_languageField->setObjectName(QStringLiteral("codeLanguage"));
            m_languageField->setTheme(m_theme, m_zoom);
            connect(m_languageField, &CodeLanguageField::committed, this, [this](const QString &language) {
                setCodeLanguage(language);
                setFocus(Qt::OtherFocusReason);
            });
            connect(m_languageField, &CodeLanguageField::cancelled, this, [this] { setFocus(Qt::OtherFocusReason); });
        }
        const QSize size(qRound(180 * m_zoom), qRound(24 * m_zoom));
        m_languageField->setLanguage(fence.language);
        m_languageField->setGeometry(QRect(QPoint(qRound(left + width) - size.width(),
                                                  qRound(top + m_geometry[m_caret.block].height + 3 * m_zoom)),
                                           size));
        m_languageField->show();
    } else if (m_languageField && m_languageField->isVisible()) {
        const bool hadFocus = m_languageField->hasFocus();
        m_languageField->hide();
        if (hadFocus)
            setFocus(Qt::OtherFocusReason);
    }

    // The table's tools, in the room above it.
    if (m_reveal && block.kind == BlockKind::Table) {
        if (!m_tableBar) {
            m_tableBar = new TableToolBar(viewport());
            m_tableBar->setObjectName(QStringLiteral("tableTools"));
            m_tableBar->setTheme(m_theme, m_zoom);
            connect(m_tableBar, &TableToolBar::resizeRequested, this, [this](int rows, int columns) {
                tableResize(rows, columns);
                setFocus(Qt::OtherFocusReason);
            });
            connect(m_tableBar, &TableToolBar::alignRequested, this, [this](Align align) { tableAlign(align); });
            connect(m_tableBar, &TableToolBar::deleteRequested, this, [this] { tableDelete(); });
            connect(m_tableBar, &TableToolBar::moreRequested, this, [this](const QPoint &at) {
                QMenu menu(this);
                fillTableMenu(&menu);
                if (!menu.isEmpty())
                    menu.exec(at - QPoint(menu.sizeHint().width(), 0));
            });
        }
        const int height = qRound(20 * m_zoom);
        const QSize size = tableSize();
        m_tableBar->setState(tableColumnAlign(), size.height(), size.width());
        m_tableBar->setGeometry(qRound(left), qRound(top - height - 1 * m_zoom), qRound(width), height);
        m_tableBar->show();
    } else if (m_tableBar) {
        m_tableBar->hide();
    }
}

void MarkdownEditor::setCodeLanguage(const QString &language)
{
    Block &block = m_blocks[m_caret.block];
    if (block.kind != BlockKind::CodeFence)
        return;
    const FenceInfo info = fenceInfo(block.text);
    QString name = language.simplified().section(QLatin1Char(' '), 0, 0);
    // A backtick would end a backtick fence's info string.
    if (info.fenceChar == QLatin1Char('`'))
        name.remove(QLatin1Char('`'));
    qsizetype lineEnd = block.text.indexOf(QLatin1Char('\n'));
    if (lineEnd < 0)
        lineEnd = block.text.size();
    qsizetype infoStart = 0;
    while (infoStart < lineEnd && block.text.at(infoStart).isSpace())
        ++infoStart;
    infoStart += info.fenceLength;
    const QString attributes = block.text.mid(infoStart, lineEnd - infoStart).simplified().section(QLatin1Char(' '), 1);
    QString line = QString(info.indent, QLatin1Char(' ')) + QString(info.fenceLength, info.fenceChar) + name;
    if (!attributes.isEmpty())
        line += QLatin1Char(' ') + attributes;
    if (QStringView(block.text).left(lineEnd) == line)
        return;
    beginEdit(EditKind::Other);
    const int delta = int(line.size() - lineEnd);
    block.text.replace(0, lineEnd, line);
    touch(block);
    m_caret.offset += delta;
    if (m_anchor.block == m_caret.block)
        m_anchor.offset += delta;
    endEdit();
}

int MarkdownEditor::blockAtY(qreal contentY) const
{
    ensureYs();
    if (m_ys.isEmpty())
        return 0;
    const auto it = std::upper_bound(m_ys.cbegin(), m_ys.cend(), contentY);
    int index = std::max(0, int(it - m_ys.cbegin()) - 1);
    // In the gap after a block, the nearer block wins.
    if (index + 1 < m_ys.size()) {
        const qreal bottom = m_ys[index] + m_geometry[index].height;
        if (contentY > bottom && contentY - bottom > m_ys[index + 1] - contentY)
            ++index;
    }
    return index;
}

Pos MarkdownEditor::positionAt(const QPoint &viewportPoint)
{
    const qreal contentY = viewportPoint.y() + verticalScrollBar()->value();
    const int index = blockAtY(contentY);
    RenderedBlock *r = render(index);
    const QPointF local(viewportPoint.x() - columnLeft(), contentY - blockY(index));
    return clamp({index, r->hitTest(local)});
}

QRectF MarkdownEditor::caretRectInViewport() const
{
    const auto found = m_renders.constFind(m_blocks.at(m_caret.block).revision);
    if (found == m_renders.constEnd() || !found->render || m_caret.block >= m_geometry.size())
        return {};
    const QRectF rect = found->render->caretRect(m_caret.offset, m_preedit.isEmpty() ? 0 : m_preeditCursor);
    return rect.translated(columnLeft(), blockY(m_caret.block) - verticalScrollBar()->value());
}

void MarkdownEditor::ensureCaretVisible()
{
    // What will be on screen around the caret is measured first, so that
    // nothing moves once the view is there.
    measureAround(m_caret.block);
    const QRectF rect = caretRectInViewport();
    if (rect.isNull())
        return;
    QScrollBar *bar = verticalScrollBar();
    if (m_typewriter) {
        bar->setValue(int(bar->value() + rect.center().y() - viewport()->height() / 2.0));
        return;
    }
    const int margin = int(24 * m_zoom);
    if (rect.top() < margin)
        bar->setValue(int(bar->value() + rect.top() - margin));
    else if (rect.bottom() > viewport()->height() - margin)
        bar->setValue(int(bar->value() + rect.bottom() - viewport()->height() + margin));
}

void MarkdownEditor::updateCaret()
{
    relayout();
    ensureCaretVisible();
    m_caretVisible = true;
    if (hasFocus())
        m_blink.start(QApplication::cursorFlashTime() > 0 ? QApplication::cursorFlashTime() / 2 : 530, this);
    viewport()->update();
    emit caretMoved();
    if (QInputMethod *im = QGuiApplication::inputMethod(); im && hasFocus())
        im->update(Qt::ImCursorRectangle);
}

} // namespace ot
