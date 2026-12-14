#include "MarkdownEditor.h"

#include "EditorOverlays.h"
#include "ImageStore.h"
#include "MarkdownEditor_p.h"

#include <QScrollBar>

namespace markwell {

MarkdownEditor::MarkdownEditor(QWidget *parent)
    : QAbstractScrollArea(parent)
    , m_theme(EditorTheme::github())
{
    m_images = new ImageStore(this);
    connect(m_images, &ImageStore::imageReady, this, [this] {
        ++m_imageGeneration;
        relayout();
    });
    setAttribute(Qt::WA_InputMethodEnabled);
    setFocusPolicy(Qt::StrongFocus);
    setFrameShape(QFrame::NoFrame);
    viewport()->setCursor(Qt::IBeamCursor);
    viewport()->setMouseTracking(true);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    verticalScrollBar()->setSingleStep(24);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_editTimer.start();
    m_lastClick.start();
    setMarkdown(QString());
}

MarkdownEditor::~MarkdownEditor() = default;

// ---- Content -----------------------------------------------------------------

void MarkdownEditor::setMarkdown(const QString &markdown)
{
    QString text = markdown;
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    if (text.startsWith(QChar(0xfeff)))
        text.remove(0, 1);
    m_blocks = blocksFromMarkdown(text);
    m_renders.clear();
    m_geometry.clear();
    m_mathLabels.clear();
    m_mathLabelsContext = 0;
    m_mathLabelBlockCount = 0;
    m_toc.clear();
    m_tocCount = 0;
    m_undo.clear();
    m_redo.clear();
    m_lastEdit = EditKind::None;
    m_preedit.clear();
    collectReferences();
    m_caret = m_anchor = firstPos(0);
    m_revision = m_savedRevision = Block::nextRevision();
    m_wasModified = false;
    m_viewAnchor = {};
    m_settingScroll = true;
    verticalScrollBar()->setValue(0);
    m_settingScroll = false;
    relayout();
    emit contentChanged();
    emit modificationChanged(false);
    emit caretMoved();
}

QString MarkdownEditor::markdown() const
{
    return serializeBlocks(m_blocks);
}

void MarkdownEditor::markSaved()
{
    m_savedRevision = m_revision;
    m_lastEdit = EditKind::None;
    if (m_wasModified) {
        m_wasModified = false;
        emit modificationChanged(false);
    }
}

void MarkdownEditor::markModified()
{
    if (m_revision == m_savedRevision)
        m_revision = Block::nextRevision();
    if (!m_wasModified) {
        m_wasModified = true;
        emit modificationChanged(true);
    }
}

void MarkdownEditor::setBaseDir(const QString &dir)
{
    if (m_baseDir == dir)
        return;
    m_baseDir = dir;
    ++m_themeGeneration;
    relayout();
}

void MarkdownEditor::setTheme(const EditorTheme &theme)
{
    m_theme = theme;
    ++m_themeGeneration;
    ++m_fontGeneration;
    QPalette palette = viewport()->palette();
    palette.setColor(QPalette::Base, theme.background);
    palette.setColor(QPalette::Window, theme.background);
    viewport()->setPalette(palette);
    if (m_languageField)
        m_languageField->setTheme(m_theme, m_zoom);
    if (m_tableBar)
        m_tableBar->setTheme(m_theme, m_zoom);
    relayout();
}

void MarkdownEditor::setZoom(qreal zoom)
{
    zoom = std::clamp(zoom, 0.5, 3.0);
    if (qFuzzyCompare(zoom, m_zoom))
        return;
    m_zoom = zoom;
    ++m_themeGeneration;
    if (m_languageField)
        m_languageField->setTheme(m_theme, m_zoom);
    if (m_tableBar)
        m_tableBar->setTheme(m_theme, m_zoom);
    relayout();
    ensureCaretVisible();
}

void MarkdownEditor::setFocusMode(bool on)
{
    m_focusMode = on;
    viewport()->update();
}

void MarkdownEditor::setTypewriterMode(bool on)
{
    m_typewriter = on;
    ensureCaretVisible();
}

void MarkdownEditor::setAutoNumberMath(bool on)
{
    if (m_autoNumberMath == on)
        return;
    m_autoNumberMath = on;
    for (Geometry &geometry : m_geometry) {
        if (geometry.mathEquationsUsed > 0)
            geometry.measured = false;
    }
    rebuildMathLabels();
    relayout();
}

int MarkdownEditor::mathNumberForBlock(int block) const
{
    if (!m_autoNumberMath || block < 0 || block >= m_geometry.size())
        return 0;
    const Geometry &geometry = m_geometry[block];
    return geometry.mathEquationsUsed > 0 ? geometry.mathNumber : 0;
}

void MarkdownEditor::collectReferences()
{
    static const QRegularExpression definition(QStringLiteral("^ {0,3}\\[([^\\]^][^\\]]*)\\]:\\s*<?([^\\s>]+)>?"));
    LinkReferences references;
    for (const Block &block : std::as_const(m_blocks)) {
        if (block.kind != BlockKind::Paragraph || !block.text.contains(QLatin1String("]:")))
            continue;
        for (const QString &line : block.text.split(QLatin1Char('\n'))) {
            const QRegularExpressionMatch match = definition.match(line);
            if (match.hasMatch())
                references.insert(referenceKey(match.captured(1)), match.captured(2));
        }
    }
    if (references != m_references) {
        m_references = references;
        clearInlineCache();
        ++m_themeGeneration;
    }
}

QList<MarkdownEditor::Heading> MarkdownEditor::headingsOf(const QList<Block> &blocks)
{
    QList<Heading> out;
    for (int i = 0; i < blocks.size(); ++i) {
        const Block &block = blocks[i];
        if (block.kind != BlockKind::Heading)
            continue;
        const ContentMap map = contentMap(block);
        Heading heading;
        heading.block = i;
        heading.level = headingLevel(block);
        heading.title = plainText(map.text, parseInline(map.text)).simplified();
        out.append(heading);
    }
    return out;
}

void MarkdownEditor::goToBlock(int block)
{
    if (block < 0 || block >= m_blocks.size())
        return;
    setCaret(lastPos(block));
    measureAround(block);
    verticalScrollBar()->setValue(int(blockY(block) - 16 * m_zoom));
    setFocus();
}

int MarkdownEditor::caretOffset() const
{
    QList<qsizetype> offsets;
    serializeBlocks(m_blocks, &offsets);
    return int(offsets[m_caret.block]) + m_caret.offset;
}

void MarkdownEditor::setCaretOffset(int offset)
{
    QList<qsizetype> offsets;
    serializeBlocks(m_blocks, &offsets);
    int block = 0;
    for (int i = 0; i < offsets.size(); ++i) {
        if (offsets[i] <= offset)
            block = i;
    }
    const int within = std::clamp(offset - int(offsets[block]), 0, int(m_blocks[block].text.size()));
    setCaret(clamp({block, within}));
    measureAround(block);
    verticalScrollBar()->setValue(int(blockY(block) - viewport()->height() / 3));
}

void MarkdownEditor::setCaret(Pos caret, Pos anchor)
{
    m_caret = clamp(caret);
    m_anchor = clamp(anchor);
    m_preferredX = -1;
    updateCaret();
}

std::pair<Pos, Pos> MarkdownEditor::selectionRange() const
{
    return m_caret < m_anchor ? std::pair{m_caret, m_anchor} : std::pair{m_anchor, m_caret};
}

std::pair<Pos, Pos> MarkdownEditor::withHiddenFences(Pos from, Pos to) const
{
    // The caret never stands in a code block's fences. A selection from the
    // start of its code into other blocks, or from other blocks to the end of
    // its code, takes in the whole block, fences and all; otherwise cutting
    // it would leave a fence behind that swallows what follows.
    if (from.block == to.block)
        return {from, to};
    const Block &first = m_blocks[from.block];
    if (first.kind == BlockKind::CodeFence) {
        const FenceInfo info = fenceInfo(first.text);
        if (info.codeLines && from.offset <= info.code.start)
            from.offset = 0;
    }
    const Block &last = m_blocks[to.block];
    if (last.kind == BlockKind::CodeFence) {
        const FenceInfo info = fenceInfo(last.text);
        if (info.codeLines && to.offset >= info.code.end)
            to.offset = int(last.text.size());
    }
    return {from, to};
}

QString MarkdownEditor::selectedMarkdown() const
{
    if (!hasSelection())
        return {};
    const auto [from, to] = withHiddenFences(selectionRange().first, selectionRange().second);
    if (from.block == to.block)
        return m_blocks[from.block].text.mid(from.offset, to.offset - from.offset);
    QList<Block> parts;
    for (int i = from.block; i <= to.block; ++i) {
        Block part = m_blocks[i];
        if (i == to.block)
            part.text = part.text.left(to.offset);
        if (i == from.block)
            part.text = part.text.mid(from.offset);
        parts.append(part);
    }
    QString out = serializeBlocks(parts);
    if (out.endsWith(QLatin1Char('\n')))
        out.chop(1);
    return out;
}

// ---- Positions ---------------------------------------------------------------------

Pos MarkdownEditor::clamp(Pos pos, bool forward) const
{
    pos.block = std::clamp(pos.block, 0, int(m_blocks.size()) - 1);
    const QList<Segment> segments = caretSegments(m_blocks[pos.block]);
    for (const Segment &segment : segments) {
        if (pos.offset >= segment.start && pos.offset <= segment.end)
            return pos;
    }
    int best = segments.first().start;
    int distance = std::numeric_limits<int>::max();
    for (const Segment &segment : segments) {
        for (const int edge : {segment.start, segment.end}) {
            const int d = std::abs(edge - pos.offset);
            if (d < distance || (d == distance && forward == (edge > pos.offset))) {
                distance = d;
                best = edge;
            }
        }
    }
    pos.offset = best;
    return pos;
}

Pos MarkdownEditor::firstPos(int block) const
{
    block = std::clamp(block, 0, int(m_blocks.size()) - 1);
    return {block, caretSegments(m_blocks[block]).first().start};
}

Pos MarkdownEditor::lastPos(int block) const
{
    block = std::clamp(block, 0, int(m_blocks.size()) - 1);
    return {block, caretSegments(m_blocks[block]).last().end};
}

Pos MarkdownEditor::nextChar(Pos pos) const
{
    const Block &block = m_blocks[pos.block];
    const QList<Segment> segments = caretSegments(block);
    for (int i = 0; i < segments.size(); ++i) {
        const Segment &segment = segments[i];
        if (pos.offset < segment.start || pos.offset > segment.end)
            continue;
        if (pos.offset < segment.end) {
            int step = 1;
            if (block.text.at(pos.offset).isHighSurrogate() && pos.offset + 1 < segment.end)
                step = 2;
            return {pos.block, pos.offset + step};
        }
        if (i + 1 < segments.size())
            return {pos.block, segments[i + 1].start};
        break;
    }
    if (pos.block + 1 < m_blocks.size())
        return firstPos(pos.block + 1);
    return pos;
}

Pos MarkdownEditor::previousChar(Pos pos) const
{
    const Block &block = m_blocks[pos.block];
    const QList<Segment> segments = caretSegments(block);
    for (int i = int(segments.size()) - 1; i >= 0; --i) {
        const Segment &segment = segments[i];
        if (pos.offset < segment.start || pos.offset > segment.end)
            continue;
        if (pos.offset > segment.start) {
            int step = 1;
            if (block.text.at(pos.offset - 1).isLowSurrogate() && pos.offset - 2 >= segment.start)
                step = 2;
            return {pos.block, pos.offset - step};
        }
        if (i > 0)
            return {pos.block, segments[i - 1].end};
        break;
    }
    if (pos.block > 0)
        return lastPos(pos.block - 1);
    return pos;
}

Pos MarkdownEditor::nextWord(Pos pos) const
{
    const QString &text = m_blocks[pos.block].text;
    const Pos end = lastPos(pos.block);
    if (pos.offset >= end.offset)
        return nextChar(pos);
    int at = pos.offset;
    while (at < end.offset && !isWordChar(text.at(at)))
        ++at;
    while (at < end.offset && isWordChar(text.at(at)))
        ++at;
    return clamp({pos.block, at}, true);
}

Pos MarkdownEditor::previousWord(Pos pos) const
{
    const QString &text = m_blocks[pos.block].text;
    const Pos start = firstPos(pos.block);
    if (pos.offset <= start.offset)
        return previousChar(pos);
    int at = pos.offset;
    while (at > start.offset && !isWordChar(text.at(at - 1)))
        --at;
    while (at > start.offset && isWordChar(text.at(at - 1)))
        --at;
    return clamp({pos.block, at}, false);
}

Pos MarkdownEditor::lineStart(Pos pos)
{
    const Segment line = render(pos.block)->lineAt(pos.offset);
    return clamp({pos.block, line.start}, true);
}

Pos MarkdownEditor::lineEnd(Pos pos)
{
    const Segment line = render(pos.block)->lineAt(pos.offset);
    return clamp({pos.block, line.end}, false);
}

bool MarkdownEditor::verticalTarget(Pos from, int direction, Pos &to)
{
    RenderedBlock *r = render(from.block);
    const QRectF line = r->lineRect(from.offset);
    if (m_preferredX < 0)
        m_preferredX = r->caretRect(from.offset).left();
    const qreal x = m_preferredX;
    const qreal top = r->docOffset.y();
    const qreal bottom = r->docOffset.y() + r->docHeight();
    for (const qreal step : {1.0, line.height() / 2.0, line.height()}) {
        const qreal y = direction < 0 ? line.top() - step : line.bottom() + step;
        if (y < top || y > bottom)
            break;
        const Pos candidate = clamp({from.block, r->hitTest(QPointF(x, y))}, direction > 0);
        if (candidate != from && std::abs(r->lineRect(candidate.offset).top() - line.top()) > 0.5) {
            to = candidate;
            return true;
        }
    }
    int next = from.block + direction;
    while (next >= 0 && next < m_blocks.size() && m_blocks[next].kind == BlockKind::Rule)
        next += direction;
    if (next < 0 || next >= m_blocks.size()) {
        to = direction < 0 ? docStart() : docEnd();
        return to != from;
    }
    RenderedBlock *target = render(next);
    const qreal y = direction < 0 ? target->docOffset.y() + target->docHeight() - 2 : target->docOffset.y() + 2;
    to = clamp({next, target->hitTest(QPointF(x, y))}, direction > 0);
    return true;
}

void MarkdownEditor::moveCaret(Pos to, bool extend)
{
    m_caret = to;
    if (!extend)
        m_anchor = to;
    updateCaret();
}

} // namespace markwell
