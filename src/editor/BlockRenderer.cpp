#include "BlockRenderer.h"

#include "Highlighter.h"
#include "ImageStore.h"
#include "TextObjects.h"

#include <QAbstractTextDocumentLayout>
#include <QCache>
#include <QFontMetricsF>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextLayout>
#include <QTextTable>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace ot {

namespace {

constexpr QChar LineSeparator(0x2028);
/// Line height of headings, by level, relative to their font size, never
/// shorter than the heading font's natural Latin + CJK single-line box so an
/// empty "# " heading and one holding Latin or CJK text have identical height.
constexpr qreal HeadingLineHeights[] = {1.2, 1.2, 1.225, 1.43, 1.4, 1.4, 1.4};

qreal headingLineHeight(const QFont &font, int level)
{
    static QHash<QString, qreal> cache;
    const QString key = font.key() + QLatin1Char(':') + QString::number(level);
    if (const auto it = cache.constFind(key); it != cache.constEnd())
        return *it;
    QTextLayout probe(QStringLiteral("Ag\u4e2d"), font);
    probe.beginLayout();
    const QTextLine line = probe.createLine();
    probe.endLayout();
    const qreal natural = line.isValid() ? std::ceil(line.ascent() + line.descent())
                                         : std::ceil(QFontMetricsF(font).height());
    const qreal result = std::max(std::round(font.pixelSize() * HeadingLineHeights[level]), natural);
    cache.insert(key, result);
    return result;
}

/// Line height of code: the theme's multiple of the code's size, 0.9 of the text's.
qreal codeLineHeight(const EditorTheme &theme, qreal zoom)
{
    return std::round(theme.fontSize * zoom * 0.9 * theme.codeLineHeight);
}

QCache<QString, QList<InlineNode>> &inlineCache()
{
    static QCache<QString, QList<InlineNode>> cache(4000);
    return cache;
}

/// Where a block's layout has its origin, in document coordinates: line
/// positions are relative to it.
QPointF layoutOrigin(const QTextDocument *doc, const QTextBlock &block)
{
    return doc->documentLayout()->blockBoundingRect(block).topLeft();
}

QColor tokenColor(Token token, const EditorTheme &theme)
{
    switch (token) {
    case Token::Keyword: return theme.hlKeyword;
    case Token::String: return theme.hlString;
    case Token::Number: return theme.hlNumber;
    case Token::Comment: return theme.hlComment;
    case Token::Title: return theme.hlTitle;
    case Token::Attribute: return theme.hlAttribute;
    case Token::Added: return theme.hlAdded;
    case Token::Removed: return theme.hlRemoved;
    case Token::Builtin: return theme.hlBuiltin;
    case Token::Operator: return theme.hlOperator;
    case Token::Plain: break;
    }
    return theme.codeText;
}

bool nodeHolds(const InlineNode &node, int caret)
{
    return caret >= 0 && caret >= node.start && caret <= node.end;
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

/// Builds the laid-out document for one block.
class Builder
{
public:
    Builder(RenderedBlock &out, const Block &block, const RenderContext &context)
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

    void build()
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

private:
    RenderedBlock &m_out;
    const Block &m_block;
    const RenderContext &m_context;
    const EditorTheme &m_theme;
    qreal m_zoom;
    qreal m_fontSize;
    QTextCursor m_cursor;
    /// Open while formulas are being inserted; see insertFormula().
    QTextCursor m_editBlock;
    bool m_codeMode = false;
    qreal m_docWidth = 0;
    qreal m_bottomPad = 0;
    qreal m_rightPad = 0;
    int m_imageCount = 0;
    /// Fixed height, for blocks drawn without their document (a rule).
    qreal m_fixedHeight = -1;
    /// Set by kinds whose decorations need the finished layout.
    std::function<void()> m_decorate;
    /// Newlines of the block text that start a new paragraph, with its format.
    QHash<int, QTextBlockFormat> m_breaks;
    /// Stretches of the document drawn on a box of their own (inline code, footnote numbers).
    struct Box {
        int from = 0;
        int to = 0;
        Decoration::Type type = Decoration::CodeSpan;
        QFont font;
    };
    QList<Box> m_boxes;
    /// A paragraph holding one picture and nothing else; it is centred.
    bool m_loneImage = false;
    bool m_inTable = false;

    bool active() const { return m_context.caret >= 0; }

    void setDocWidth(qreal left, qreal right)
    {
        m_out.docOffset.setX(left);
        m_rightPad = right;
        m_docWidth = std::max<qreal>(40, m_context.width - left - right);
        m_out.doc->setTextWidth(m_docWidth);
    }

    /// Inserts a formula. Registering its handler gives the document a layout,
    /// and from then on every insertion would lay the paragraph out again: long
    /// paragraphs with math took time quadratic in their length. An edit block
    /// puts all layout off until finish(). (Not opened for every block: tables
    /// without math build faster outside one.)
    bool insertFormula(const QString &latex, bool display, const QTextCharFormat &format, qreal sizeFactor = 0,
                       bool fullWidth = false, bool *hasErrors = nullptr, int equationNumber = 0)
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

    void addRun(int docPos, int docLength, int source, int sourceLength, bool atomic)
    {
        m_out.runs.append({docPos, docLength, source, sourceLength, atomic});
    }

    // ---- Formats ---------------------------------------------------------

    QTextCharFormat bodyFormat(const QColor &color = {}) const
    {
        QTextCharFormat format;
        format.setFont(m_theme.bodyFont(m_zoom));
        format.setForeground(color.isValid() ? color : m_theme.text);
        return format;
    }

    QTextCharFormat markerFormat(QTextCharFormat format) const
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

    QTextCharFormat codeFormat(QTextCharFormat format) const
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

    QTextCharFormat linkFormat(QTextCharFormat format, const QString &href) const
    {
        format.setForeground(m_theme.link);
        format.setAnchor(true);
        format.setAnchorHref(href);
        format.setFontUnderline(true);
        format.setUnderlineColor(m_theme.link);
        return format;
    }

    QTextBlockFormat lineFormat(qreal lineHeight, Qt::Alignment align = Qt::AlignLeft) const
    {
        QTextBlockFormat format;
        format.setLineHeight(lineHeight, QTextBlockFormat::FixedHeight);
        format.setAlignment(align);
        return format;
    }

    qreal bodyLineHeight() const { return std::round(m_fontSize * m_theme.lineHeight); }

    // ---- Inserting text ----------------------------------------------------

    /// Block text [from, to), one to one.
    void source(int from, int to, const QTextCharFormat &format)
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

    /// Content [from, to) of a content map, split where the source jumps.
    void content(const ContentMap &map, int from, int to, const QTextCharFormat &format)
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

    void atomic(const QString &display, int sourceFrom, int sourceTo, const QTextCharFormat &format)
    {
        const int position = m_cursor.position();
        m_cursor.insertText(display, format);
        addRun(position, int(display.size()), sourceFrom, sourceTo - sourceFrom, true);
    }

    bool math(const QString &latex, bool display, const QTextCharFormat &format, int sourceFrom, int sourceTo,
              qreal sizeFactor = 0, bool fullWidth = false, int equationNumber = 0)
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

    /// A length from an HTML attribute: percents are of `base`, anything else is pixels.
    qreal imageLength(const QString &given, qreal base) const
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

    /// A picture; when it cannot be shown, its description in its place.
    /// `zoomPercent` is Typora's `style="zoom:N%"`: a scale of the size after
    /// width and height, or of the picture's own size when neither is set.
    void image(const QString &target, const QString &alt, const QString &width, const QString &height,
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

    // ---- Inline Markdown -----------------------------------------------------

    void inlineNodes(const ContentMap &map, const QList<InlineNode> &nodes, const QTextCharFormat &format, int caret)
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

    /// What follows a link's text while the caret is in it: the target in the
    /// link's colour, underlined, and the title in italics, as Typora shows them.
    void linkTail(const ContentMap &map, const InlineNode &node, const QTextCharFormat &format)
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

    QTextCharFormat styledFormat(const InlineNode &node, QTextCharFormat format) const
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

    void inlineContent(const ContentMap &map, const QTextCharFormat &format)
    {
        const QList<InlineNode> nodes = cachedInline(map.text, m_context.references);
        const int caret = active() ? map.fromSource(m_context.caret) : -1;
        inlineNodes(map, nodes, format, caret);
    }

    // ---- Kinds ---------------------------------------------------------------

    void paragraph()
    {
        setDocWidth(0, 0);
        m_cursor.setBlockFormat(lineFormat(bodyLineHeight()));
        if (m_context.toc && isTableOfContents(m_block)) {
            tableOfContents();
            return;
        }
        if (m_block.text.startsWith(QLatin1String("[^"))) {
            const QList<FootnoteDefinition> definitions = footnoteDefinitions(m_block.text);
            if (!definitions.isEmpty()) {
                footnotes(definitions);
                return;
            }
        }
        const ContentMap map = contentMap(m_block);
        if (m_block.text.contains(QLatin1String("!["))) {
            int images = 0;
            bool other = false;
            for (const InlineNode &node : cachedInline(map.text, m_context.references)) {
                if (node.type == InlineType::Image)
                    ++images;
                else if (node.type != InlineType::Text || !QStringView(map.text).mid(node.start, node.end - node.start).trimmed().isEmpty())
                    other = true;
            }
            m_loneImage = images == 1 && !other;
            if (m_loneImage && !active()) {
                QTextBlockFormat centred = m_cursor.blockFormat();
                centred.setAlignment(Qt::AlignHCenter);
                m_cursor.setBlockFormat(centred);
            }
        }
        inlineContent(map, bodyFormat());
    }

    /// Footnote definitions, as Typora lists them: a muted "[^ 1 ]:" label, the
    /// text a little smaller, and a link back to the reference.
    void footnotes(const QList<FootnoteDefinition> &definitions)
    {
        const qreal size = std::round(m_fontSize * 0.875);
        QTextCharFormat text = bodyFormat(m_theme.dark ? m_theme.muted : QColor(0x55, 0x55, 0x55));
        QFont font = text.font();
        font.setPixelSize(int(size));
        text.setFont(font);
        QTextCharFormat label = markerFormat(text);
        QTextCharFormat number = text;
        number.setForeground(m_theme.text);
        number.setFontWeight(QFont::Bold);
        const qreal line = std::round(size * m_theme.lineHeight);
        int previousEnd = 0;
        for (int i = 0; i < definitions.size(); ++i) {
            const FootnoteDefinition &definition = definitions[i];
            QTextBlockFormat format = lineFormat(line);
            if (i == 0) {
                m_cursor.setBlockFormat(format);
            } else {
                format.setTopMargin(std::round(0.9 * size));
                m_breaks.insert(definition.lineStart - 1, format);
                source(previousEnd, definition.lineStart, text);
            }
            const bool editing = active() && m_context.caret >= definition.lineStart && m_context.caret <= definition.end;
            if (editing) {
                source(definition.lineStart, definition.contentStart, label);
            } else {
                const int start = m_cursor.position();
                m_cursor.insertText(QStringLiteral("[^ "), label);
                m_cursor.insertText(definition.label, number);
                m_cursor.insertText(QStringLiteral(" ]:  "), label);
                addRun(start, m_cursor.position() - start, definition.lineStart, definition.contentStart - definition.lineStart,
                       true);
            }
            ContentMap map;
            map.text = m_block.text.mid(definition.contentStart, definition.end - definition.contentStart);
            map.sourceOf.reserve(map.text.size() + 1);
            for (int at = definition.contentStart; at <= definition.end; ++at)
                map.sourceOf.append(at);
            inlineNodes(map, cachedInline(map.text, m_context.references), text,
                        editing ? m_context.caret - definition.contentStart : -1);
            const int backStart = m_cursor.position();
            m_cursor.insertText(QStringLiteral(" "), text);
            // "↩" followed by VS15: drawn as text, not as an emoji.
            m_cursor.insertText(QString(QChar(0x21a9)) + QChar(0xfe0e), linkFormat(text, QStringLiteral("#fnref:") + definition.label));
            addRun(backStart, m_cursor.position() - backStart, definition.end, 0, true);
            previousEnd = definition.end;
        }
    }

    /// The headings of the document, each a link to its heading, indented by level.
    void tableOfContents()
    {
        const int length = int(m_block.text.size());
        if (active())
            source(0, length, markerFormat(bodyFormat()));
        const QList<TocEntry> &entries = *m_context.toc;
        int top = 6;
        for (const TocEntry &entry : entries)
            top = std::min(top, entry.level);
        const int start = m_cursor.position();
        bool first = !active();
        // As Typora's: a little smaller than the text, the top level bold, each level further in.
        QTextCharFormat entryFormat = bodyFormat();
        QFont font = entryFormat.font();
        font.setPixelSize(qRound(0.9 * m_fontSize));
        entryFormat.setFont(font);
        const qreal lineHeight = std::round(0.9 * m_fontSize * m_theme.lineHeight);
        for (const TocEntry &entry : entries) {
            QTextBlockFormat line = lineFormat(lineHeight);
            line.setLeftMargin(std::round(29 * m_zoom) * (entry.level - top));
            if (first)
                m_cursor.setBlockFormat(line);
            else
                m_cursor.insertBlock(line);
            first = false;
            QTextCharFormat link = linkFormat(entryFormat, QLatin1Char('#') + entry.title);
            link.setFontUnderline(false);
            if (entry.level == top)
                link.setFontWeight(QFont::Bold);
            m_cursor.insertText(entry.title.isEmpty() ? QStringLiteral(" ") : entry.title, link);
        }
        if (entries.isEmpty()) {
            QTextCharFormat note = bodyFormat(m_theme.muted);
            note.setFontItalic(true);
            if (active())
                m_cursor.insertBlock(lineFormat(bodyLineHeight()));
            m_cursor.insertText(QStringLiteral("(no headings yet)"), note);
        }
        // All of it stands for the source as one unit: the caret goes to its end.
        addRun(start, m_cursor.position() - start, active() ? length : 0, active() ? 0 : length, true);
    }

    void heading()
    {
        setDocWidth(0, 0);
        const int level = headingLevel(m_block);
        QTextCharFormat format;
        const QFont font = m_theme.headingFont(level, m_zoom);
        format.setFont(font);
        format.setForeground(level == 6 ? m_theme.muted : m_theme.heading);
        m_out.doc->setDefaultFont(font);
        m_cursor.setBlockFormat(lineFormat(headingLineHeight(font, level)));
        m_cursor.setBlockCharFormat(format);
        // As in Typora, the "#" marks stay hidden while editing: the level is set with Ctrl+1..6.
        inlineContent(contentMap(m_block), format);
        if (level <= m_theme.headingRuleLevels) {
            const qreal pad = std::round(0.3 * font.pixelSize());
            m_bottomPad = pad + 1;
            m_decorate = [this] {
                Decoration line;
                line.type = Decoration::HeadingRule;
                line.rect = QRectF(0, m_out.height - 1, m_context.width, 1);
                m_out.decorations.append(line);
            };
        }
    }

    void listItem()
    {
        const ListInfo info = listInfo(m_block.text);
        const qreal indent = std::round(30 * m_zoom) * (m_context.listDepth + 1);
        setDocWidth(indent, 0);
        m_cursor.setBlockFormat(lineFormat(bodyLineHeight()));
        inlineContent(contentMap(m_block), bodyFormat());
        const int depth = m_context.listDepth;
        const int number = m_context.listNumber;
        m_decorate = [this, info, indent, depth, number] {
            const QTextBlock first = m_out.doc->begin();
            const QTextLayout *layout = first.layout();
            if (!layout || layout->lineCount() == 0)
                return;
            const QTextLine line = layout->lineAt(0);
            const QPointF origin = layoutOrigin(m_out.doc.get(), first);
            const qreal baseline = m_out.docOffset.y() + origin.y() + line.y() + line.ascent();
            const QFontMetricsF metrics(m_theme.bodyFont(m_zoom));
            Decoration mark;
            mark.level = depth;
            if (info.task) {
                const qreal size = std::round(14 * m_zoom);
                const qreal centreY = baseline - metrics.xHeight() / 2.0;
                mark.type = Decoration::Checkbox;
                mark.checked = info.checked;
                mark.rect = QRectF(indent - std::round(8 * m_zoom) - size, centreY - size / 2.0, size, size);
            } else if (info.ordered) {
                mark.type = Decoration::Number;
                mark.text = QString::number(number) + info.delimiter;
                const qreal width = metrics.horizontalAdvance(mark.text);
                // The rectangle ends on the baseline, where the number is drawn.
                mark.rect = QRectF(indent - std::round(6 * m_zoom) - width, baseline - metrics.ascent(), width,
                                   metrics.ascent());
            } else {
                // Typora's (the browser's) bullets: a disc, then a circle of about 7px, then a 6px square.
                mark.level = m_theme.squareBullets ? 2 : depth % 3;
                const qreal size = std::max<qreal>(4, std::round((mark.level == 1 ? 7 : 6) * m_zoom));
                const qreal centreY = baseline - metrics.xHeight() / 2.0;
                mark.type = Decoration::Bullet;
                mark.rect = QRectF(indent - std::round(15 * m_zoom) - size / 2.0, centreY - size / 2.0, size, size);
            }
            m_out.decorations.append(mark);
        };
    }

    void quote()
    {
        // As Typora (a blockquote holding paragraphs and blockquotes): runs of
        // lines at one depth are paragraphs, indented by depth, each depth
        // with its own bar beside its lines; an empty ">" line is the gap
        // between paragraphs, not a line of its own.
        const ContentMap map = contentMap(m_block);
        const qreal step = std::round(m_theme.quoteIndent * m_zoom);
        const qreal gap = std::round(0.875 * m_fontSize);
        setDocWidth(step, std::round(15 * m_zoom));
        QList<int> paragraphDepths;
        int maxDepth = 1;
        int lineStart = 0;
        int previousDepth = 0;
        bool previousEmpty = false;
        for (int line = 0; lineStart <= map.text.size(); ++line) {
            int lineEnd = int(map.text.indexOf(QLatin1Char('\n'), lineStart));
            if (lineEnd < 0)
                lineEnd = int(map.text.size());
            const int depth = std::max(1, map.lineDepth.value(line, 1));
            maxDepth = std::max(maxDepth, depth);
            const bool empty = QStringView(map.text).mid(lineStart, lineEnd - lineStart).trimmed().isEmpty();
            QTextBlockFormat format = lineFormat(empty ? gap : bodyLineHeight());
            format.setLeftMargin((depth - 1) * step);
            if (line == 0) {
                m_cursor.setBlockFormat(format);
                paragraphDepths.append(depth);
            } else if (empty || previousEmpty || depth != previousDepth) {
                if (!empty && !previousEmpty)
                    format.setTopMargin(gap);
                m_breaks.insert(map.map(lineStart - 1), format);
                paragraphDepths.append(depth);
            }
            previousDepth = depth;
            previousEmpty = empty;
            lineStart = lineEnd + 1;
        }
        inlineContent(map, bodyFormat(m_theme.quoteText));
        m_decorate = [this, paragraphDepths, maxDepth, step] {
            QList<std::pair<qreal, qreal>> extents;
            for (QTextBlock block = m_out.doc->begin(); block.isValid(); block = block.next()) {
                const QRectF rect = m_out.doc->documentLayout()->blockBoundingRect(block);
                extents.append({rect.top() + block.blockFormat().topMargin(), rect.bottom()});
            }
            const qreal width = std::max<qreal>(1, std::round(m_theme.quoteBarWidth * m_zoom));
            for (int depth = 1; depth <= maxDepth; ++depth) {
                // One bar for each run of paragraphs at this depth or deeper.
                int i = 0;
                while (i < paragraphDepths.size() && i < extents.size()) {
                    if (paragraphDepths[i] < depth) {
                        ++i;
                        continue;
                    }
                    const qreal top = depth == 1 ? 0 : extents[i].first;
                    while (i + 1 < paragraphDepths.size() && i + 1 < extents.size() && paragraphDepths[i + 1] >= depth)
                        ++i;
                    const qreal bottom = depth == 1 ? m_out.height : extents[i].second;
                    Decoration bar;
                    bar.type = Decoration::QuoteBar;
                    bar.rect = QRectF((depth - 1) * step, top, width, bottom - top);
                    m_out.decorations.append(bar);
                    ++i;
                }
            }
        };
    }

    void codeText(int from, int to, const QString &language, const QTextCharFormat &format)
    {
        if (to <= from) {
            addRun(m_cursor.position(), 0, from, 0, false);
            return;
        }
        const QString code = m_block.text.mid(from, to - from);
        const QList<TokenSpan> spans = highlight(code, language);
        int at = 0;
        for (const TokenSpan &span : spans) {
            if (span.start > at)
                source(from + at, from + int(span.start), format);
            QTextCharFormat colored = format;
            colored.setForeground(tokenColor(span.token, m_theme));
            if (span.token == Token::Comment)
                colored.setFontItalic(false);
            source(from + int(span.start), from + int(span.start + span.length), colored);
            at = int(span.start + span.length);
        }
        if (at < code.size())
            source(from + at, to, format);
    }

    void code()
    {
        m_codeMode = true;
        const qreal padX = std::round(m_theme.codePaddingX * m_zoom);
        const qreal padY = std::round(m_theme.codePaddingY * m_zoom);
        m_out.docOffset.setY(padY);
        m_bottomPad = padY;
        setDocWidth(padX, padX);
        const QFont mono = m_theme.monoFont(m_zoom);
        QTextCharFormat format;
        format.setFont(mono);
        format.setForeground(m_theme.codeText);
        m_out.doc->setDefaultFont(mono);
        QTextOption option = m_out.doc->defaultTextOption();
        option.setTabStopDistance(QFontMetricsF(mono).horizontalAdvance(QLatin1Char(' ')) * 4);
        m_out.doc->setDefaultTextOption(option);
        m_cursor.setBlockFormat(lineFormat(codeLineHeight(m_theme, m_zoom)));

        Segment code{0, int(m_block.text.size())};
        QString language;
        // Typora hides the fences of a code block even while it is edited (the
        // language has a field of its own), but shows them while one is being typed.
        bool showFences = active();
        if (m_block.kind == BlockKind::CodeFence) {
            const FenceInfo info = fenceInfo(m_block.text);
            code = info.code;
            language = info.language;
            showFences = showFences && !info.codeLines;
        } else if (m_block.kind == BlockKind::FrontMatter) {
            const int first = int(m_block.text.indexOf(QLatin1Char('\n')));
            const int last = int(m_block.text.lastIndexOf(QLatin1Char('\n')));
            code = first < last ? Segment{first + 1, last} : Segment{first, first};
            // Typora shows front matter as plain, muted text, its keys not coloured.
            format.setForeground(m_theme.muted);
        }
        if (showFences && code.start > 0)
            source(0, code.start, markerFormat(format));
        codeText(code.start, code.end, language, format);
        if (showFences && code.end < m_block.text.size())
            source(code.end, int(m_block.text.size()), markerFormat(format));

        m_decorate = [this] {
            Decoration box;
            box.type = Decoration::CodeBox;
            box.rect = QRectF(0, 0, m_context.width, m_out.height);
            m_out.decorations.prepend(box);
        };
    }

    /// LaTeX source coloured as Typora's math editor does: commands, and braces.
    void texSource(int from, int to, const QTextCharFormat &format)
    {
        QTextCharFormat command = format;
        command.setForeground(m_theme.texCommand);
        QTextCharFormat brace = format;
        brace.setForeground(m_theme.texBrace);
        const QString &text = m_block.text;
        int plain = from;
        int i = from;
        while (i < to) {
            const QChar c = text.at(i);
            int end = i;
            const QTextCharFormat *styled = nullptr;
            if (c == QLatin1Char('\\') && i + 1 < to) {
                end = i + 2;
                while (text.at(i + 1).isLetter() && end < to && text.at(end).isLetter())
                    ++end;
                styled = &command;
            } else if (c == QLatin1Char('{') || c == QLatin1Char('}')) {
                end = i + 1;
                styled = &brace;
            }
            if (!styled) {
                ++i;
                continue;
            }
            if (i > plain)
                source(plain, i, format);
            source(i, end, *styled);
            plain = i = end;
        }
        if (to > plain)
            source(plain, to, format);
    }

    void mathBlock()
    {
        const MathInfo info = mathInfo(m_block.text);
        const QString latex = m_block.text.mid(info.latex.start, info.latex.end - info.latex.start).trimmed();
        QTextCharFormat format = bodyFormat();
        if (active()) {
            // Typora's math card: a strip labelled "Math", the source on grey with
            // its TeX coloured, and the formula as it will look under it, all in one frame.
            m_codeMode = true;
            const qreal padX = std::round(8 * m_zoom);
            const qreal header = std::round(18 * m_zoom);
            const qreal sourcePad = std::round(4 * m_zoom);
            const qreal previewPad = std::round(16 * m_zoom);
            m_out.docOffset.setY(header + sourcePad);
            m_bottomPad = previewPad;
            setDocWidth(padX, padX);
            const QFont mono = m_theme.monoFont(m_zoom);
            QTextCharFormat code;
            code.setFont(mono);
            code.setForeground(m_theme.codeText);
            QTextCharFormat fence = markerFormat(code);
            fence.setFont(m_theme.monoFont(m_zoom, 0.75));
            m_cursor.setBlockFormat(lineFormat(codeLineHeight(m_theme, m_zoom)));
            source(0, info.latex.start, fence);
            texSource(info.latex.start, info.latex.end, code);
            source(info.latex.end, int(m_block.text.size()), fence);
            const int sourceBlocks = m_out.doc->blockCount();
            // The formula as it will look, under its source.
            const int position = m_cursor.position();
            QTextBlockFormat preview = lineFormat(bodyLineHeight(), Qt::AlignHCenter);
            preview.setLineHeight(0, QTextBlockFormat::SingleHeight);
            preview.setTopMargin(sourcePad + previewPad);
            m_cursor.insertBlock(preview);
            bool hasErrors = false;
            const bool inserted = !latex.isEmpty()
                && insertFormula(latex, true, format, 0, true, &hasErrors, m_context.mathNumber);
            const bool typesets = inserted && !hasErrors;
            if (!inserted) {
                QTextCharFormat note = bodyFormat(latex.isEmpty() ? m_theme.muted : m_theme.error);
                note.setFontItalic(true);
                m_cursor.insertText(latex.isEmpty() ? QStringLiteral("(empty formula)") : QStringLiteral("(cannot typeset this formula)"),
                                    note);
            }
            addRun(position, m_cursor.position() - position, int(m_block.text.size()), 0, true);
            m_decorate = [this, sourceBlocks, header, sourcePad, typesets] {
                QRectF area;
                QTextBlock block = m_out.doc->begin();
                for (int i = 0; i < sourceBlocks && block.isValid(); ++i, block = block.next())
                    area |= m_out.doc->documentLayout()->blockBoundingRect(block);
                Decoration card;
                card.type = Decoration::MathBox;
                card.rect = QRectF(0, 0, m_context.width, m_out.height);
                Decoration sourceArea;
                sourceArea.type = Decoration::MathSource;
                sourceArea.rect = QRectF(0, header, m_context.width, area.bottom() + m_out.docOffset.y() + sourcePad - header);
                Decoration label;
                label.type = Decoration::Label;
                label.text = QStringLiteral("Math");
                label.checked = typesets;
                label.rect = QRectF(0, 0, m_context.width - std::round(10 * m_zoom), header);
                m_out.decorations.prepend(sourceArea);
                m_out.decorations.prepend(card);
                m_out.decorations.append(label);
            };
            return;
        }
        setDocWidth(0, 0);
        QTextBlockFormat centred;
        centred.setAlignment(Qt::AlignHCenter);
        m_cursor.setBlockFormat(centred);
        if (latex.isEmpty()) {
            QTextCharFormat note = bodyFormat(m_theme.marker);
            atomic(QStringLiteral("$$ $$"), info.latex.start, info.latex.start, note);
            return;
        }
        if (!math(latex, true, format, info.latex.start, info.latex.end, 0, true, m_context.mathNumber)) {
            QTextCharFormat error = format;
            error.setFont(m_theme.monoFont(m_zoom));
            error.setForeground(m_theme.error);
            m_codeMode = true;
            source(0, int(m_block.text.size()), error);
        }
    }

    void table()
    {
        m_inTable = true;
        tableBody();
    }

    void tableBody()
    {
        setDocWidth(0, 0);
        const TableInfo info = tableInfo(m_block.text);
        const int columns = std::max(1, info.columns);
        const int rows = std::max(1, int(info.rows.size()));

        QTextTableFormat format;
        format.setBorder(1);
        format.setBorderBrush(m_theme.tableBorder);
        format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
        format.setBorderCollapse(true);
        format.setCellSpacing(0);
        format.setCellPadding(0);
        format.setMargin(0);
        format.setWidth(QTextLength(QTextLength::PercentageLength, 100));
        QTextTable *table = m_cursor.insertTable(rows, columns, format);

        const qreal padX = std::round(13 * m_zoom);
        const qreal padY = std::round(6 * m_zoom);
        for (int r = 0; r < rows; ++r) {
            const TableInfo::Row row = r < info.rows.size() ? info.rows[r] : TableInfo::Row{};
            for (int c = 0; c < columns; ++c) {
                QTextTableCell cell = table->cellAt(r, c);
                QTextTableCellFormat cellFormat = cell.format().toTableCellFormat();
                cellFormat.setLeftPadding(padX);
                cellFormat.setRightPadding(padX);
                cellFormat.setTopPadding(padY);
                cellFormat.setBottomPadding(padY);
                if (r == 0)
                    cellFormat.setBackground(m_theme.tableHeaderBackground);
                else if (r % 2 == 0)
                    cellFormat.setBackground(m_theme.tableStripe);
                cell.setFormat(cellFormat);

                m_cursor = cell.firstCursorPosition();
                const Align align = c < info.aligns.size() ? info.aligns[c] : Align::None;
                const Qt::Alignment alignment = align == Align::Center ? Qt::AlignHCenter
                    : align == Align::Right                         ? Qt::AlignRight
                                                                    : Qt::AlignLeft;
                m_cursor.setBlockFormat(lineFormat(bodyLineHeight(), alignment));
                if (c >= row.cells.size())
                    continue;
                const Segment segment = row.cells[c];
                ContentMap map;
                map.text = m_block.text.mid(segment.start, segment.end - segment.start);
                for (int i = segment.start; i <= segment.end; ++i)
                    map.sourceOf.append(i);
                QTextCharFormat text = bodyFormat();
                if (r == 0)
                    text.setFontWeight(QFont::Bold);
                const QList<InlineNode> nodes = cachedInline(map.text, m_context.references);
                const bool inCell = active() && m_context.caret >= segment.start && m_context.caret <= segment.end;
                inlineNodes(map, nodes, text, inCell ? m_context.caret - segment.start : -1);
            }
        }
        // Qt keeps an empty paragraph before and after a table; they should take no room.
        for (QTextBlock block = m_out.doc->begin(); block.isValid(); block = block.next()) {
            if (m_out.doc->rootFrame() != QTextCursor(block).currentFrame())
                continue;
            QTextCursor collapse(block);
            QTextBlockFormat tiny;
            tiny.setLineHeight(0.01, QTextBlockFormat::FixedHeight);
            collapse.setBlockFormat(tiny);
            QTextCharFormat small;
            QFont font = m_theme.bodyFont(m_zoom);
            font.setPixelSize(1);
            small.setFont(font);
            collapse.setBlockCharFormat(small);
        }
    }

    void rule()
    {
        setDocWidth(0, 0);
        if (active()) {
            m_cursor.setBlockFormat(lineFormat(bodyLineHeight()));
            source(0, int(m_block.text.size()), markerFormat(bodyFormat()));
            return;
        }
        addRun(0, 0, 0, int(m_block.text.size()), true);
        m_fixedHeight = std::max<qreal>(2, std::round(2 * m_zoom));
        m_decorate = [this] {
            Decoration line;
            line.type = Decoration::Rule;
            line.rect = QRectF(0, 0, m_context.width, m_out.height);
            m_out.decorations.append(line);
        };
    }

    void html()
    {
        setDocWidth(0, 0);
        m_cursor.setBlockFormat(lineFormat(bodyLineHeight()));
        if (active()) {
            QTextCharFormat format;
            format.setFont(m_theme.monoFont(m_zoom));
            format.setForeground(m_theme.muted);
            source(0, int(m_block.text.size()), format);
            return;
        }
        ContentMap map = contentMap(m_block);
        const QList<InlineNode> nodes = cachedInline(map.text, m_context.references);
        inlineNodes(map, nodes, bodyFormat(), -1);
    }

    void finish()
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

    /// The boxes behind a stretch of text, one for each line it is on. They
    /// hug the text (Typora's inline code is about 18px tall in 26px lines)
    /// and stand a little out on either side.
    void addBoxes(const Box &box)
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
};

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
    Builder builder(*out, block, context);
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

} // namespace ot
