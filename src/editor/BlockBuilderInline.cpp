#include "BlockBuilder.h"

namespace ot {

qreal BlockBuilder::imageLength(const QString &given, qreal base) const
{
    const QString text = given.trimmed();
    if (text.isEmpty())
        return -1;
    bool ok = false;
    qreal value = 0;
    if (text.endsWith(QLatin1Char('%')))
        value = text.chopped(1).toDouble(&ok) / 100.0 * base;
    else {
        QString number = text;
        if (number.endsWith(QLatin1String("px")))
            number.chop(2);
        value = number.toDouble(&ok) * m_zoom;
    }
    return ok && value > 0 ? value : -1;
}

void BlockBuilder::inlineNodes(const ContentMap &map, const QList<InlineNode> &nodes, const QTextCharFormat &format, int caret)
{
    for (const InlineNode &node : nodes) {
        const bool shown = nodeHolds(node, caret);
        switch (node.type) {
        case InlineType::Text:
        case InlineType::SoftBreak:
            content(map, node.start, node.end, format);
            break;
        case InlineType::HardBreak:
        case InlineType::Escape:
            if (shown)
                content(map, node.start, node.innerStart, markerFormat(format));
            content(map, node.innerStart, node.innerEnd, format);
            break;
        case InlineType::Entity:
            if (shown)
                content(map, node.start, node.end, format);
            else
                atomic(node.target, map.map(node.start), map.map(node.end), format);
            break;
        case InlineType::Emph:
        case InlineType::Strong:
        case InlineType::Strike:
        case InlineType::Highlight:
        case InlineType::HtmlSpan: {
            const QTextCharFormat styled = styledFormat(node, format);
            if (shown)
                content(map, node.start, node.innerStart, markerFormat(styled));
            inlineNodes(map, node.children, styled, caret);
            if (shown)
                content(map, node.innerEnd, node.end, markerFormat(styled));
            break;
        }
        case InlineType::Code: {
            QTextCharFormat code = codeFormat(format);
            // Table cells paint their own ground, over any box: there the code keeps a plain background.
            if (m_inTable)
                code.setBackground(m_theme.inlineCodeBackground);
            int from = node.innerStart;
            int to = node.innerEnd;
            // "`` `x` ``": one space inside each end is padding, not code.
            const QStringView inner = QStringView(map.text).mid(from, to - from);
            if (!shown && inner.size() > 2 && inner.startsWith(QLatin1Char(' ')) && inner.endsWith(QLatin1Char(' '))
                && !inner.trimmed().isEmpty()) {
                ++from;
                --to;
            }
            const int boxStart = m_cursor.position();
            if (shown)
                content(map, node.start, node.innerStart, markerFormat(code));
            content(map, from, to, code);
            if (shown)
                content(map, node.innerEnd, node.end, markerFormat(code));
            if (!m_inTable)
                m_boxes.append({boxStart, m_cursor.position(), Decoration::CodeSpan, code.font()});
            break;
        }
        case InlineType::Math: {
            const bool display = node.title == QLatin1String("display");
            if (shown) {
                QTextCharFormat code = codeFormat(format);
                code.clearBackground();
                content(map, node.start, node.innerStart, markerFormat(code));
                content(map, node.innerStart, node.innerEnd, code);
                content(map, node.innerEnd, node.end, markerFormat(code));
                // The formula as it will look, after its source.
                if (!m_context.print) {
                    QTextCharFormat preview = format;
                    preview.setForeground(m_theme.muted);
                    const int at = map.map(node.end);
                    const int position = m_cursor.position();
                    m_cursor.insertText(QStringLiteral(" "), format);
                    if (insertFormula(node.target, display, preview))
                        addRun(position, m_cursor.position() - position, at, 0, true);
                    else {
                        m_cursor.setPosition(position);
                        m_cursor.setPosition(position + 1, QTextCursor::KeepAnchor);
                        m_cursor.removeSelectedText();
                    }
                }
            } else if (!math(node.target, display, format, map.map(node.start), map.map(node.end))) {
                QTextCharFormat error = format;
                error.setForeground(m_theme.error);
                content(map, node.start, node.end, error);
            }
            break;
        }
        case InlineType::Link: {
            const QTextCharFormat link = linkFormat(format, node.target);
            if (shown)
                content(map, node.start, node.innerStart, markerFormat(format));
            inlineNodes(map, node.children, link, caret);
            if (shown)
                linkTail(map, node, format);
            break;
        }
        case InlineType::Image: {
            const QString alt = plainText(map.text, node.children);
            if (shown) {
                // The source in monospace, as Typora shows it, the description in the text's colour.
                QTextCharFormat mono = codeFormat(format);
                content(map, node.start, node.innerStart, markerFormat(mono));
                mono.setForeground(m_theme.text);
                content(map, node.innerStart, node.innerEnd, mono);
                content(map, node.innerEnd, node.end, markerFormat(mono));
                const int at = map.map(node.end);
                const int before = int(m_out.runs.size());
                if (m_loneImage) {
                    // A picture alone in its paragraph stays centred under its source.
                    QTextBlockFormat centred = m_cursor.blockFormat();
                    centred.setAlignment(Qt::AlignHCenter);
                    m_cursor.insertBlock(centred, format);
                } else {
                    m_cursor.insertText(QString(LineSeparator), format);
                }
                addRun(m_cursor.position() - 1, 1, at, 0, true);
                image(node.target, alt, QString(), QString(), 0, format, at, at);
                if (m_out.runs.size() > before + 1) {
                    // The picture and the break before it are one unit.
                    Run &brk = m_out.runs[before];
                    brk.docLength += m_out.runs.last().docLength;
                    m_out.runs.removeLast();
                }
            } else {
                image(node.target, alt, QString(), QString(), 0, format, map.map(node.start), map.map(node.end));
            }
            break;
        }
        case InlineType::AutoLink: {
            const QTextCharFormat link = linkFormat(format, node.target);
            if (shown)
                content(map, node.start, node.end, link);
            else
                content(map, node.innerStart, node.innerEnd, link);
            break;
        }
        case InlineType::HtmlTag:
            if (shown) {
                content(map, node.start, node.end, markerFormat(format));
            } else if (node.target == QLatin1String("br")) {
                atomic(QString(LineSeparator), map.map(node.start), map.map(node.end), format);
            } else if (node.target == QLatin1String("img")) {
                const QString style = htmlAttribute(node.title, QStringLiteral("style"));
                static const QRegularExpression zoom(QStringLiteral("zoom\\s*:\\s*(\\d+(?:\\.\\d+)?)\\s*%"));
                image(htmlAttribute(node.title, QStringLiteral("src")), htmlAttribute(node.title, QStringLiteral("alt")),
                      htmlAttribute(node.title, QStringLiteral("width")), htmlAttribute(node.title, QStringLiteral("height")),
                      zoom.match(style).captured(1).toDouble(), format, map.map(node.start), map.map(node.end));
            } else if (node.target == QLatin1String("!--")) {
                QTextCharFormat comment = format;
                comment.setForeground(m_theme.marker);
                content(map, node.start, node.end, comment);
            } else {
                // Other tags are invisible; a zero-width run keeps the caret mapping whole.
                addRun(m_cursor.position(), 0, map.map(node.end), 0, false);
            }
            break;
        case InlineType::FootnoteRef: {
            if (shown) {
                content(map, node.start, node.end, markerFormat(format));
            } else {
                // As Typora: the number raised, in the text's colour, on a grey pill.
                QTextCharFormat note = linkFormat(format, QStringLiteral("#fn:") + node.target);
                note.setForeground(m_theme.text);
                note.setVerticalAlignment(QTextCharFormat::AlignSuperScript);
                note.setFontUnderline(false);
                const int start = m_cursor.position();
                const QChar thin(0x2009);
                atomic(thin + node.target + thin, map.map(node.start), map.map(node.end), note);
                if (!m_inTable)
                    m_boxes.append({start, m_cursor.position(), Decoration::Pill, format.font()});
            }
            break;
        }
        }
    }
}

void BlockBuilder::linkTail(const ContentMap &map, const InlineNode &node, const QTextCharFormat &format)
{
    const QStringView tail = QStringView(map.text).mid(node.innerEnd, node.end - node.innerEnd);
    const QTextCharFormat marker = markerFormat(format);
    const qsizetype url = tail.startsWith(QLatin1String("](")) && !node.target.isEmpty()
        ? tail.indexOf(node.target, 2)
        : -1;
    if (url < 0) {
        content(map, node.innerEnd, node.end, marker);
        return;
    }
    const int urlStart = node.innerEnd + int(url);
    const int urlEnd = urlStart + int(node.target.size());
    content(map, node.innerEnd, urlStart, marker);
    QTextCharFormat target = marker;
    target.setForeground(m_theme.link);
    target.setFontUnderline(true);
    target.setUnderlineColor(m_theme.link);
    content(map, urlStart, urlEnd, target);
    int rest = urlEnd;
    if (!node.title.isEmpty()) {
        const qsizetype title = tail.indexOf(node.title, urlEnd - node.innerEnd);
        if (title > 0) {
            // The title with its quotes, which are one character on either side.
            const int titleStart = node.innerEnd + int(title) - 1;
            const int titleEnd = std::min(node.end, titleStart + int(node.title.size()) + 2);
            content(map, urlEnd, titleStart, marker);
            QTextCharFormat italic = format;
            italic.setFontItalic(true);
            italic.setAnchor(false);
            italic.setFontUnderline(false);
            content(map, titleStart, titleEnd, italic);
            rest = titleEnd;
        }
    }
    content(map, rest, node.end, marker);
}

QTextCharFormat BlockBuilder::styledFormat(const InlineNode &node, QTextCharFormat format) const
{
    switch (node.type) {
    case InlineType::Emph: format.setFontItalic(true); break;
    case InlineType::Strong: format.setFontWeight(QFont::Bold); break;
    case InlineType::Strike: format.setFontStrikeOut(true); break;
    case InlineType::Highlight:
        format.setBackground(m_theme.highlightBackground);
        if (m_theme.dark)
            format.setForeground(QColor(0xff, 0xff, 0xff));
        break;
    case InlineType::HtmlSpan: {
        const QString &tag = node.target;
        if (tag == QLatin1String("u") || tag == QLatin1String("ins"))
            format.setFontUnderline(true);
        else if (tag == QLatin1String("b") || tag == QLatin1String("strong"))
            format.setFontWeight(QFont::Bold);
        else if (tag == QLatin1String("i") || tag == QLatin1String("em"))
            format.setFontItalic(true);
        else if (tag == QLatin1String("s") || tag == QLatin1String("del") || tag == QLatin1String("strike"))
            format.setFontStrikeOut(true);
        else if (tag == QLatin1String("sup"))
            format.setVerticalAlignment(QTextCharFormat::AlignSuperScript);
        else if (tag == QLatin1String("sub"))
            format.setVerticalAlignment(QTextCharFormat::AlignSubScript);
        else if (tag == QLatin1String("mark"))
            format.setBackground(m_theme.highlightBackground);
        else if (tag == QLatin1String("kbd") || tag == QLatin1String("code"))
            format = codeFormat(format);
        else if (tag == QLatin1String("a")) {
            const QString href = htmlAttribute(node.title, QStringLiteral("href"));
            if (!href.isEmpty())
                format = linkFormat(format, href);
        } else if (tag == QLatin1String("font") || tag == QLatin1String("span")) {
            QString color = htmlAttribute(node.title, QStringLiteral("color"));
            const QString style = htmlAttribute(node.title, QStringLiteral("style"));
            const qsizetype at = style.indexOf(QLatin1String("color:"));
            if (color.isEmpty() && at >= 0 && (at == 0 || (!style.at(at - 1).isLetter() && style.at(at - 1) != QLatin1Char('-'))))
                color = style.mid(at + 6).section(QLatin1Char(';'), 0, 0).trimmed();
            const QColor parsed = QColor::fromString(color);
            if (parsed.isValid())
                format.setForeground(parsed);
        }
        break;
    }
    default: break;
    }
    return format;
}

void BlockBuilder::inlineContent(const ContentMap &map, const QTextCharFormat &format)
{
    const QList<InlineNode> nodes = cachedInline(map.text, m_context.references);
    const int caret = active() ? map.fromSource(m_context.caret) : -1;
    inlineNodes(map, nodes, format, caret);
}

void BlockBuilder::image(const QString &target, const QString &alt, const QString &width, const QString &height,
                         qreal zoomPercent, const QTextCharFormat &format, int sourceFrom, int sourceTo)
{
    m_out.hasImages = true;
    ImageStore::State state = ImageStore::State::Failed;
    const QImage picture = m_context.images ? m_context.images->image(target, m_context.baseDir, &state) : QImage();
    if (picture.isNull()) {
        QTextCharFormat note = format;
        note.setForeground(m_theme.muted);
        note.setFontItalic(true);
        QString label = alt.isEmpty() ? target : alt;
        if (state == ImageStore::State::Loading) {
            m_out.waitingForImages = true;
            label = QStringLiteral("⧗ ") + label;
        } else {
            label = QStringLiteral("⚠ ") + label;
        }
        atomic(label, sourceFrom, sourceTo, note);
        return;
    }
    const QString name = QStringLiteral("ot-image://%1").arg(++m_imageCount);
    m_out.doc->addResource(QTextDocument::ImageResource, QUrl(name), picture);
    qreal w = picture.width() / picture.devicePixelRatio();
    qreal h = picture.height() / picture.devicePixelRatio();
    const qreal givenW = imageLength(width, m_docWidth);
    const qreal givenH = imageLength(height, h);
    if (givenW > 0 && givenH > 0) {
        w = givenW;
        h = givenH;
    } else if (givenW > 0 && w > 0) {
        h = h * givenW / w;
        w = givenW;
    } else if (givenH > 0 && h > 0) {
        w = w * givenH / h;
        h = givenH;
    }
    if (zoomPercent > 0) {
        w *= zoomPercent / 100.0;
        h *= zoomPercent / 100.0;
    }
    const qreal limit = m_docWidth - 2;
    if (w > limit) {
        h = h * limit / w;
        w = limit;
    }
    QTextImageFormat imageFormat;
    imageFormat.merge(format);
    imageFormat.setName(name);
    imageFormat.setWidth(w);
    imageFormat.setHeight(h);
    imageFormat.clearBackground();
    imageFormat.setVerticalAlignment(QTextCharFormat::AlignBaseline);
    const int position = m_cursor.position();
    m_cursor.insertImage(imageFormat);
    addRun(position, 1, sourceFrom, sourceTo - sourceFrom, true);
}

} // namespace ot
