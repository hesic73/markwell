#include "BlockRenderer.h"

#include "BlockBuilder.h"

namespace markwell {

namespace {

QCache<QString, QList<InlineNode>> &inlineCache()
{
    static QCache<QString, QList<InlineNode>> cache(4000);
    return cache;
}

void collectReveal(const QList<InlineNode> &nodes, int caret, QString &key)
{
    for (const InlineNode &node : nodes) {
        if (node.type == InlineType::Text || !nodeHolds(node, caret))
            continue;
        key += QStringLiteral("%1-%2,").arg(node.start).arg(node.end);
        collectReveal(node.children, caret, key);
    }
}

/// The rectangle of a whole line, as tall as the line's share of the block.
QRectF lineBox(const QTextBlock &block, const QTextLine &line)
{
    const QTextBlockFormat format = block.blockFormat();
    const qreal lineHeight = format.lineHeight();
    switch (format.lineHeightType()) {
    case QTextBlockFormat::FixedHeight: {
        const qreal baseline = line.y() + line.ascent();
        return QRectF(line.x(), baseline - lineHeight * 0.8, line.width(), lineHeight);
    }
    case QTextBlockFormat::MinimumHeight: {
        const qreal height = std::max(lineHeight, line.height());
        return QRectF(line.x(), line.y() + line.height() - height, line.width(), height);
    }
    default:
        return QRectF(line.x(), line.y(), line.width(), line.height());
    }
}

} // namespace

int RenderedBlock::toDoc(int source) const
{
    for (const Run &run : runs) {
        const int end = run.sourcePos + run.sourceLength;
        if (!run.atomic) {
            if (source >= run.sourcePos && source <= end)
                return run.docPos + (source - run.sourcePos);
        } else {
            if (source == run.sourcePos)
                return run.docPos;
            if (source == end)
                return run.docPos + run.docLength;
            if (source > run.sourcePos && source < end)
                return source - run.sourcePos < end - source ? run.docPos : run.docPos + run.docLength;
        }
    }
    int best = runs.isEmpty() ? 0 : runs.first().docPos;
    int bestEnd = -1;
    for (const Run &run : runs) {
        const int end = run.sourcePos + run.sourceLength;
        if (end <= source && end >= bestEnd) {
            bestEnd = end;
            best = run.docPos + run.docLength;
        }
    }
    return best;
}

int RenderedBlock::toSource(int docPos) const
{
    // A position where one run ends and the next begins belongs to the next.
    for (const Run &run : runs) {
        if (docPos >= run.docPos && docPos < run.docPos + run.docLength) {
            if (!run.atomic)
                return run.sourcePos + (docPos - run.docPos);
            if (docPos == run.docPos)
                return run.sourcePos;
            const bool nearStart = docPos - run.docPos < run.docPos + run.docLength - docPos;
            return nearStart ? run.sourcePos : run.sourcePos + run.sourceLength;
        }
    }
    for (const Run &run : runs) {
        if (docPos == run.docPos + run.docLength)
            return run.sourcePos + run.sourceLength;
    }
    int best = 0;
    int distance = std::numeric_limits<int>::max();
    for (const Run &run : runs) {
        const int before = std::abs(docPos - run.docPos);
        const int after = std::abs(docPos - (run.docPos + run.docLength));
        if (before < distance) {
            distance = before;
            best = run.sourcePos;
        }
        if (after < distance) {
            distance = after;
            best = run.sourcePos + run.sourceLength;
        }
    }
    return best;
}

QRectF RenderedBlock::caretRect(int source, int extra) const
{
    const int position = toDoc(source) + extra;
    QTextBlock block = doc->findBlock(position);
    if (!block.isValid())
        block = doc->lastBlock();
    const QTextLayout *layout = block.layout();
    const QPointF origin = layoutOrigin(doc.get(), block);
    const int relative = position - block.position();
    QTextLine line = layout ? layout->lineForTextPosition(relative) : QTextLine();
    if (!line.isValid() && layout && layout->lineCount() > 0)
        line = layout->lineAt(layout->lineCount() - 1);
    if (!line.isValid()) {
        const QFontMetricsF metrics(doc->defaultFont());
        return QRectF(docOffset + origin, QSizeF(1, metrics.height()));
    }
    const qreal x = line.cursorToX(relative);
    // As tall as the text, not as the line with its spacing: the font of the
    // character before the caret (or after it, at a line start) decides.
    qreal ascent = line.ascent();
    qreal descent = line.descent();
    if (block.begin().atEnd()) {
        const QFontMetricsF fm(doc->defaultFont());
        ascent = fm.ascent();
        descent = fm.descent();
    }
    const int probe = relative > line.textStart() ? relative - 1 : relative;
    for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment fragment = it.fragment();
        const int start = fragment.position() - block.position();
        if (probe >= start && probe < start + fragment.length()) {
            const QTextCharFormat format = fragment.charFormat();
            if (!format.isImageFormat() && format.objectType() == QTextFormat::NoObject) {
                const QFontMetricsF fm(format.font());
                ascent = fm.ascent();
                descent = fm.descent();
            }
            break;
        }
    }
    const qreal baseline = line.y() + line.ascent();
    return QRectF(docOffset.x() + origin.x() + x, docOffset.y() + origin.y() + baseline - ascent, 1,
                  ascent + descent);
}

QRectF RenderedBlock::lineRect(int source) const
{
    const int position = toDoc(source);
    QTextBlock block = doc->findBlock(position);
    if (!block.isValid())
        block = doc->lastBlock();
    const QTextLayout *layout = block.layout();
    const QPointF origin = layoutOrigin(doc.get(), block);
    QTextLine line = layout ? layout->lineForTextPosition(position - block.position()) : QTextLine();
    if (!line.isValid() && layout && layout->lineCount() > 0)
        line = layout->lineAt(layout->lineCount() - 1);
    if (!line.isValid())
        return QRectF(docOffset + doc->documentLayout()->blockBoundingRect(block).topLeft(), QSizeF(1, 1));
    const QRectF box = lineBox(block, line);
    return box.translated(docOffset + origin);
}

qreal RenderedBlock::docHeight() const
{
    return doc->documentLayout()->documentSize().height();
}

int RenderedBlock::hitTest(const QPointF &point) const
{
    int position = doc->documentLayout()->hitTest(point - docOffset, Qt::FuzzyHit);
    if (position < 0)
        position = 0;
    return toSource(position);
}

QList<QRectF> RenderedBlock::rangeRects(int from, int to) const
{
    QList<QRectF> rects;
    if (from > to)
        std::swap(from, to);
    const int a = toDoc(from);
    const int b = toDoc(to);
    if (a >= b)
        return rects;
    const QFontMetricsF metrics(doc->defaultFont());
    const qreal newlineWidth = metrics.horizontalAdvance(QLatin1Char(' '));
    for (QTextBlock block = doc->findBlock(a); block.isValid() && block.position() <= b; block = block.next()) {
        const QTextLayout *layout = block.layout();
        if (!layout)
            continue;
        const QPointF origin = layoutOrigin(doc.get(), block);
        for (int i = 0; i < layout->lineCount(); ++i) {
            const QTextLine line = layout->lineAt(i);
            const int lineStart = block.position() + line.textStart();
            const int lineEnd = lineStart + line.textLength();
            const int s = std::max(a, lineStart);
            const int e = std::min(b, lineEnd);
            if (s > e || (s == e && b <= lineEnd))
                continue;
            qreal x1 = line.cursorToX(s - block.position());
            qreal x2 = line.cursorToX(e - block.position());
            if (x2 < x1)
                std::swap(x1, x2);
            const bool lastLine = i == layout->lineCount() - 1;
            if (b > lineEnd || (lastLine && b > block.position() + block.length() - 1))
                x2 += newlineWidth;
            const QRectF box = lineBox(block, line);
            rects.append(QRectF(docOffset.x() + origin.x() + x1, docOffset.y() + origin.y() + box.top(),
                                x2 - x1, box.height()));
        }
    }
    return rects;
}

QString RenderedBlock::anchorAt(const QPointF &point) const
{
    return doc->documentLayout()->anchorAt(point - docOffset);
}

Segment RenderedBlock::lineAt(int source) const
{
    const int position = toDoc(source);
    const QTextBlock block = doc->findBlock(position);
    if (!block.isValid() || !block.layout())
        return {source, source};
    const QTextLayout *layout = block.layout();
    const QTextLine line = layout->lineForTextPosition(position - block.position());
    if (!line.isValid())
        return {source, source};
    const int start = block.position() + line.textStart();
    int end = start + line.textLength();
    const QString text = block.text();
    const int last = end - block.position() - 1;
    if (end > start && last >= 0 && last < text.size()) {
        const QChar c = text.at(last);
        const bool wrapped = line.lineNumber() < layout->lineCount() - 1;
        if (c == LineSeparator || (wrapped && c.isSpace()))
            --end;
    }
    return {toSource(start), toSource(end)};
}

bool isTableOfContents(const Block &block)
{
    return block.kind == BlockKind::Paragraph && block.text.size() <= 12
        && block.text.trimmed().compare(QLatin1String("[TOC]"), Qt::CaseInsensitive) == 0;
}

BlockMargins blockMargins(const Block &block, const EditorTheme &theme, qreal zoom)
{
    const qreal fontSize = theme.fontSize * zoom;
    switch (block.kind) {
    case BlockKind::Heading: {
        const int level = headingLevel(block);
        return {std::round(1.0 * fontSize + (level <= 2 ? 0.25 * fontSize : 0)), std::round(1.0 * fontSize)};
    }
    case BlockKind::CodeFence:
    case BlockKind::IndentedCode:
    case BlockKind::FrontMatter: {
        const qreal margin = std::round(15 * zoom);
        return {margin, margin};
    }
    case BlockKind::Rule: {
        const qreal margin = std::round(16 * zoom);
        return {margin, margin};
    }
    default: {
        const qreal margin = std::round(0.8 * fontSize);
        return {margin, margin};
    }
    }
}

HeightEstimator::HeightEstimator(const EditorTheme &theme, qreal width, qreal zoom)
    : m_width(width)
    , m_zoom(zoom)
    , m_fontSize(theme.fontSize * zoom)
{
    // Ordinary prose, for the average width of a character.
    static const QString sample = QStringLiteral("The quick brown fox jumps over the lazy dog, 0123456789. ");
    m_bodyLine = std::round(m_fontSize * theme.lineHeight);
    m_tocLine = std::round(0.9 * m_fontSize * theme.lineHeight);
    m_bodyChar = QFontMetricsF(theme.bodyFont(zoom)).horizontalAdvance(sample) / sample.size();
    const QFont mono = theme.monoFont(zoom);
    m_monoLine = codeLineHeight(theme, zoom);
    m_codePadX = std::round(theme.codePaddingX * zoom);
    m_codePadY = std::round(theme.codePaddingY * zoom);
    m_monoChar = QFontMetricsF(mono).horizontalAdvance(QLatin1Char('x'));
    m_quoteIndent = theme.quoteIndent;
    for (int level = 1; level <= 6; ++level) {
        const QFont font = theme.headingFont(level, zoom);
        m_headingLine[level] = headingLineHeight(font, level);
        m_headingChar[level] = QFontMetricsF(font).horizontalAdvance(sample) / sample.size();
        m_headingPad[level] = level <= theme.headingRuleLevels ? std::round(0.3 * font.pixelSize()) + 1 : 0;
    }
}

qreal HeightEstimator::wrappedLines(qsizetype length, qreal charWidth, qreal width) const
{
    return std::max<qreal>(1, std::ceil(length * charWidth / std::max<qreal>(40, width)));
}

qreal HeightEstimator::textHeight(QStringView text, qreal width) const
{
    qreal height = 0;
    for (const QStringView line : text.tokenize(u'\n')) {
        // What is shown: emphasis marks and link targets are not, and a formula
        // takes about half the room of its source.
        qreal length = 0;
        bool inMath = false;
        bool tall = false;
        for (qsizetype i = 0; i < line.size(); ++i) {
            const QChar c = line.at(i);
            if (c == u'$') {
                inMath = !inMath;
            } else if (inMath) {
                length += 0.5;
                if (c == u'\\' && (line.mid(i + 1).startsWith(u"frac") || line.mid(i + 1).startsWith(u"sum")
                                     || line.mid(i + 1).startsWith(u"int") || line.mid(i + 1).startsWith(u"left")))
                    tall = true;
            } else if (c == u']' && i + 1 < line.size() && line.at(i + 1) == u'(') {
                const qsizetype close = line.indexOf(u')', i);
                if (close > i)
                    i = close;
            } else if (c != u'*' && c != u'`' && c != u'~') {
                // CJK characters are square, about twice as wide as the average Latin letter.
                length += c.unicode() >= 0x2e80 && !c.isSurrogate() ? 2 : 1;
            }
        }
        // Tall formulas make their lines taller.
        const qreal lineHeight = m_bodyLine + (tall ? std::round(0.5 * m_fontSize) : 0);
        height += wrappedLines(qsizetype(std::ceil(length)), m_bodyChar, width) * lineHeight;
    }
    return std::max(height, m_bodyLine);
}

qreal HeightEstimator::estimate(const Block &block, int listDepth, int tocEntries) const
{
    const QString &text = block.text;
    switch (block.kind) {
    case BlockKind::Paragraph:
        if (isTableOfContents(block))
            return std::ceil(std::max(1, tocEntries) * m_tocLine);
        return std::ceil(textHeight(text, m_width));
    case BlockKind::Html:
        return std::ceil(textHeight(text, m_width));
    case BlockKind::Heading: {
        const int level = std::clamp(headingLevel(block), 1, 6);
        // Setext headings are underlined on their second line, which is not shown.
        const qsizetype end = text.indexOf(QLatin1Char('\n'));
        const qsizetype length = (end < 0 ? text.size() : end) - (level + 1);
        return std::ceil(wrappedLines(std::max<qsizetype>(1, length), m_headingChar[level], m_width) * m_headingLine[level]
                         + m_headingPad[level]);
    }
    case BlockKind::ListItem: {
        const ListInfo info = listInfo(text);
        const qreal indent = std::round(30 * m_zoom) * (listDepth + 1);
        return std::ceil(textHeight(QStringView(text).mid(info.valid ? info.contentStart : 0), m_width - indent));
    }
    case BlockKind::Quote: {
        // Lines of only ">" are gaps between paragraphs; the rest wrap at their depth's indent.
        const qreal step = std::round(m_quoteIndent * m_zoom);
        const qreal gap = std::round(0.875 * m_fontSize);
        qreal height = 0;
        int previousDepth = 0;
        for (const QStringView line : QStringView(text).tokenize(u'\n')) {
            int depth = 0;
            qsizetype at = 0;
            while (at < line.size() && (line.at(at) == u'>' || line.at(at) == u' ')) {
                depth += line.at(at) == u'>' ? 1 : 0;
                ++at;
            }
            if (depth == 0)
                depth = std::max(1, previousDepth); // a lazy line continues the one before
            if (at == line.size()) {
                height += gap;
                previousDepth = 0;
                continue;
            }
            if (previousDepth > 0 && depth != previousDepth)
                height += gap;
            height += textHeight(line.mid(at), m_width - step * depth - std::round(15 * m_zoom));
            previousDepth = depth;
        }
        return std::ceil(std::max(height, m_bodyLine));
    }
    case BlockKind::CodeFence:
    case BlockKind::IndentedCode:
    case BlockKind::FrontMatter: {
        // The fences are not shown.
        qsizetype lines = 0;
        qreal height = 0;
        const qreal width = m_width - 2 * m_codePadX;
        for (const QStringView line : QStringView(text).tokenize(u'\n')) {
            ++lines;
            height += wrappedLines(line.size(), m_monoChar, width) * m_monoLine;
        }
        if (block.kind != BlockKind::IndentedCode && lines >= 2)
            height -= 2 * m_monoLine;
        return std::ceil(std::max(height, m_monoLine) + 2 * m_codePadY);
    }
    case BlockKind::MathBlock: {
        // Display math is larger than the text; rows of a matrix less so, fractions and integrals more.
        const qreal rows = 1 + text.count(QLatin1String("\\\\"));
        qreal height = 1.6 * m_fontSize * (1 + 0.6 * (rows - 1));
        if (text.contains(QLatin1String("\\frac")) || text.contains(QLatin1String("\\int"))
            || text.contains(QLatin1String("\\sum")))
            height += m_fontSize;
        return std::ceil(height);
    }
    case BlockKind::Table: {
        const qsizetype rows = std::max<qsizetype>(1, text.count(QLatin1Char('\n')));
        return std::ceil(rows * (m_bodyLine + 2 * std::round(6 * m_zoom)) + rows + 1);
    }
    case BlockKind::Rule:
        return std::max<qreal>(2, std::round(2 * m_zoom));
    }
    return m_bodyLine;
}

std::unique_ptr<RenderedBlock> renderBlock(const Block &block, const RenderContext &context)
{
    auto out = std::make_unique<RenderedBlock>();
    BlockBuilder builder(*out, block, context);
    builder.build();
    return out;
}

QString revealKey(const Block &block, int caret, const LinkReferences *references)
{
    if (caret < 0)
        return {};
    QString key = QStringLiteral("A");
    switch (block.kind) {
    case BlockKind::Paragraph:
    case BlockKind::Heading:
    case BlockKind::ListItem:
    case BlockKind::Quote: {
        const ContentMap map = contentMap(block);
        const int at = map.fromSource(caret);
        collectReveal(cachedInline(map.text, references), at, key);
        break;
    }
    case BlockKind::Table: {
        const TableInfo info = tableInfo(block.text);
        for (const TableInfo::Row &row : info.rows) {
            for (const Segment &cell : row.cells) {
                if (caret >= cell.start && caret <= cell.end) {
                    key += QStringLiteral("c%1:").arg(cell.start);
                    collectReveal(cachedInline(block.text.mid(cell.start, cell.end - cell.start), references),
                                  caret - cell.start, key);
                }
            }
        }
        break;
    }
    default:
        break;
    }
    return key;
}

QList<InlineNode> cachedInline(const QString &text, const LinkReferences *references)
{
    QCache<QString, QList<InlineNode>> &cache = inlineCache();
    if (const QList<InlineNode> *found = cache.object(text))
        return *found;
    auto *parsed = new QList<InlineNode>(parseInline(text, references));
    const QList<InlineNode> result = *parsed;
    cache.insert(text, parsed, 1);
    return result;
}

void clearInlineCache()
{
    inlineCache().clear();
}

} // namespace markwell
