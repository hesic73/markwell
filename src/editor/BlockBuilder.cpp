#include "BlockBuilder.h"

namespace markwell {

BlockBuilder::BlockBuilder(RenderedBlock &out, const Block &block, const RenderContext &context)
    : m_out(out)
    , m_block(block)
    , m_context(context)
    , m_theme(*context.theme)
    , m_zoom(context.zoom)
    , m_fontSize(context.theme->fontSize * context.zoom)
{
    m_out.doc = std::make_unique<QTextDocument>();
    QTextDocument *doc = m_out.doc.get();
    doc->setUndoRedoEnabled(false);
    doc->setDocumentMargin(0);
    doc->setDefaultFont(m_theme.bodyFont(m_zoom));
    QTextOption option = doc->defaultTextOption();
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    doc->setDefaultTextOption(option);
    m_cursor = QTextCursor(doc);
}

void BlockBuilder::build()
{
    switch (m_block.kind) {
    case BlockKind::Paragraph: paragraph(); break;
    case BlockKind::Heading: heading(); break;
    case BlockKind::ListItem: listItem(); break;
    case BlockKind::Quote: quote(); break;
    case BlockKind::CodeFence:
    case BlockKind::IndentedCode:
    case BlockKind::FrontMatter: code(); break;
    case BlockKind::MathBlock: mathBlock(); break;
    case BlockKind::Table: table(); break;
    case BlockKind::Rule: rule(); break;
    case BlockKind::Html: html(); break;
    }
    const BlockMargins margins = blockMargins(m_block, m_theme, m_zoom);
    m_out.marginTop = margins.top;
    m_out.marginBottom = margins.bottom;
    finish();
}

void BlockBuilder::setDocWidth(qreal left, qreal right)
{
    m_out.docOffset.setX(left);
    m_rightPad = right;
    m_docWidth = std::max<qreal>(40, m_context.width - left - right);
    m_out.doc->setTextWidth(m_docWidth);
}

void BlockBuilder::addRun(int docPos, int docLength, int source, int sourceLength, bool atomic)
{
    m_out.runs.append({docPos, docLength, source, sourceLength, atomic});
}

QTextCharFormat BlockBuilder::bodyFormat(const QColor &color) const
{
    QTextCharFormat format;
    format.setFont(m_theme.bodyFont(m_zoom));
    format.setForeground(color.isValid() ? color : m_theme.text);
    return format;
}

QTextCharFormat BlockBuilder::markerFormat(QTextCharFormat format) const
{
    format.setForeground(m_theme.marker);
    format.setAnchor(false);
    format.setAnchorHref(QString());
    format.setFontUnderline(false);
    format.setFontStrikeOut(false);
    if (format.fontFixedPitch() == false)
        format.clearBackground();
    return format;
}

QTextCharFormat BlockBuilder::codeFormat(QTextCharFormat format) const
{
    const QFont base = format.font();
    QFont mono = m_theme.monoFont(1.0);
    const int pixels = base.pixelSize() > 0 ? base.pixelSize() : qRound(m_fontSize);
    mono.setPixelSize(qRound(pixels * 0.9));
    mono.setBold(base.bold());
    mono.setItalic(base.italic());
    format.setFont(mono);
    format.setFontFixedPitch(true);
    // The ground is a box drawn around the text (see m_boxes), not the line's whole height.
    format.clearBackground();
    format.setForeground(m_theme.inlineCodeText);
    return format;
}

QTextCharFormat BlockBuilder::linkFormat(QTextCharFormat format, const QString &href) const
{
    format.setForeground(m_theme.link);
    format.setAnchor(true);
    format.setAnchorHref(href);
    format.setFontUnderline(true);
    format.setUnderlineColor(m_theme.link);
    return format;
}

QTextBlockFormat BlockBuilder::lineFormat(qreal lineHeight, Qt::Alignment align) const
{
    QTextBlockFormat format;
    format.setLineHeight(lineHeight, QTextBlockFormat::FixedHeight);
    format.setAlignment(align);
    return format;
}

void BlockBuilder::source(int from, int to, const QTextCharFormat &format)
{
    const int position = m_cursor.position();
    if (to <= from) {
        addRun(position, 0, from, 0, false);
        return;
    }
    QString text = m_block.text.mid(from, to - from);
    if (!m_codeMode)
        text.replace(QLatin1Char('\n'), LineSeparator);
    if (m_breaks.isEmpty()) {
        m_cursor.insertText(text, format);
    } else {
        // Some line breaks start paragraphs (of a quote); a paragraph
        // break takes one position too, so the run stays one to one.
        int done = 0;
        for (int i = 0; i < text.size(); ++i) {
            const auto found = m_breaks.constFind(from + i);
            if (found == m_breaks.constEnd())
                continue;
            if (i > done)
                m_cursor.insertText(text.mid(done, i - done), format);
            m_cursor.insertBlock(*found, format);
            done = i + 1;
        }
        if (done < text.size())
            m_cursor.insertText(text.mid(done), format);
    }
    addRun(position, int(text.size()), from, int(text.size()), false);
}

void BlockBuilder::content(const ContentMap &map, int from, int to, const QTextCharFormat &format)
{
    if (from >= to) {
        addRun(m_cursor.position(), 0, map.map(from), 0, false);
        return;
    }
    int i = from;
    while (i < to) {
        int j = i + 1;
        while (j < to && map.sourceOf[j] == map.sourceOf[j - 1] + 1)
            ++j;
        source(map.sourceOf[i], map.sourceOf[j - 1] + 1, format);
        i = j;
    }
}

void BlockBuilder::atomic(const QString &display, int sourceFrom, int sourceTo, const QTextCharFormat &format)
{
    const int position = m_cursor.position();
    m_cursor.insertText(display, format);
    addRun(position, int(display.size()), sourceFrom, sourceTo - sourceFrom, true);
}

void BlockBuilder::finish()
{
    QTextDocument *doc = m_out.doc.get();
    // Lines holding a formula or picture grow to fit it; other lines keep the fixed height.
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        if (!block.text().contains(QChar::ObjectReplacementCharacter))
            continue;
        QTextBlockFormat format = block.blockFormat();
        if (format.lineHeightType() == QTextBlockFormat::FixedHeight) {
            format.setLineHeight(format.lineHeight(), QTextBlockFormat::MinimumHeight);
            QTextCursor(block).setBlockFormat(format);
        }
    }
    if (!m_editBlock.isNull())
        m_editBlock.endEditBlock();
    const qreal docHeight = doc->documentLayout()->documentSize().height();
    m_out.bottomPad = m_bottomPad;
    if (m_fixedHeight >= 0)
        m_out.height = m_fixedHeight;
    else
        m_out.height = std::ceil(m_out.docOffset.y() + docHeight + m_bottomPad);
    if (m_decorate)
        m_decorate();
    for (const Box &box : std::as_const(m_boxes))
        addBoxes(box);
}

void BlockBuilder::addBoxes(const Box &box)
{
    if (box.to <= box.from)
        return;
    QTextDocument *doc = m_out.doc.get();
    const QFontMetricsF metrics(box.font);
    const qreal padX = std::round(2 * m_zoom);
    for (QTextBlock block = doc->findBlock(box.from); block.isValid() && block.position() < box.to;
         block = block.next()) {
        const QTextLayout *layout = block.layout();
        if (!layout)
            continue;
        const QPointF origin = layoutOrigin(doc, block) + m_out.docOffset;
        for (int i = 0; i < layout->lineCount(); ++i) {
            const QTextLine line = layout->lineAt(i);
            const int lineStart = block.position() + line.textStart();
            const int from = std::max(box.from, lineStart);
            const int to = std::min(box.to, lineStart + line.textLength());
            if (from >= to)
                continue;
            const qreal x1 = line.cursorToX(from - block.position());
            const qreal x2 = line.cursorToX(to - block.position());
            const qreal baseline = origin.y() + line.y() + line.ascent();
            Decoration decoration;
            decoration.type = box.type;
            if (box.type == Decoration::Pill) {
                // Around the raised number: from the top of the text to about its x-height.
                decoration.rect = QRectF(origin.x() + std::min(x1, x2), baseline - metrics.ascent(), std::abs(x2 - x1),
                                         metrics.ascent() - metrics.xHeight() * 0.35);
            } else {
                const qreal padY = std::round(2 * m_zoom);
                decoration.rect = QRectF(origin.x() + std::min(x1, x2) - padX, baseline - metrics.ascent() - padY,
                                         std::abs(x2 - x1) + 2 * padX, metrics.ascent() + metrics.descent() + 2 * padY);
            }
            m_out.decorations.prepend(decoration);
        }
    }
}

bool BlockBuilder::insertFormula(const QString &latex, bool display, const QTextCharFormat &format, qreal sizeFactor,
                                 bool fullWidth, bool *hasErrors, int equationNumber)
{
    if (m_editBlock.isNull()) {
        m_editBlock = QTextCursor(m_out.doc.get());
        m_editBlock.beginEditBlock();
    }
    MathTypesetOptions mathOptions;
    mathOptions.equationNumber = equationNumber;
    mathOptions.labels = m_context.mathLabels;
    mathOptions.labelContext = m_context.mathLabelsContext;
    return insertMath(m_cursor, latex, display, format, m_docWidth, sizeFactor, fullWidth, hasErrors,
                      m_theme.error, mathOptions);
}

bool BlockBuilder::math(const QString &latex, bool display, const QTextCharFormat &format, int sourceFrom, int sourceTo,
                        qreal sizeFactor, bool fullWidth, int equationNumber)
{
    const int position = m_cursor.position();
    QTextCharFormat plain = format;
    plain.setAnchor(false);
    plain.clearBackground();
    if (!insertFormula(latex, display, plain, sizeFactor, fullWidth, nullptr, equationNumber))
        return false;
    addRun(position, m_cursor.position() - position, sourceFrom, sourceTo - sourceFrom, true);
    return true;
}

} // namespace markwell
