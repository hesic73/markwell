#include "Exporter.h"

#include "Inline.h"
#include "MarkdownEditor.h"
#include "MathRenderer.h"

#include <QDate>
#include <QLocale>
#include <QPagedPaintDevice>
#include <QPainter>
#include <QRegularExpression>

namespace markwell {

namespace {

QString escape(const QString &text)
{
    return text.toHtmlEscaped();
}

QString mathSvg(const QString &latex, bool display, const EditorTheme &theme, int svgId,
                const MathTypesetOptions &mathOptions = {}, qreal columnPx = 0)
{
    const qreal size = theme.fontSize * (display ? 1.2 : 1.08);
    MathTypesetOptions options = mathOptions;
    // The export measure, in em at the SVG's font size. multline uses it;
    // other formulas do not (see math::typeset).
    if (display && columnPx > 0 && size > 0 && !(options.displayWidthEm > 0))
        options.displayWidthEm = static_cast<double>(columnPx / size);
    const std::shared_ptr<const Formula> formula = math::typesetEm(latex, display, options);
    if (!formula || formula->hasFatalError())
        return QStringLiteral("<code class=\"math-error\">%1</code>").arg(escape(latex));
    constexpr qreal padding = 0.1;
    QString svg = formula->toSvg(size, theme.text, padding, true, theme.error);
    if (svg.isEmpty())
        return QStringLiteral("<code class=\"math-error\">%1</code>").arg(escape(latex));
    // Scope glyph <defs> IDs per formula so multiple SVGs in one HTML page never collide.
    const QString prefix = QStringLiteral("math%1_g").arg(svgId);
    svg.replace(QLatin1String("id=\"g"), QStringLiteral("id=\"%1").arg(prefix));
    svg.replace(QLatin1String("xlink:href=\"#g"), QStringLiteral("xlink:href=\"#%1").arg(prefix));
    const qsizetype start = svg.indexOf(QLatin1String("<svg"));
    if (start > 0)
        svg = svg.mid(start);
    const qreal descentEm = formula->hasTags() ? formula->tagDescent() : formula->descent();
    const qreal depth = (descentEm + padding) * size;
    const QString style = display ? QStringLiteral("display:block;margin:0 auto;")
                                  : QStringLiteral("vertical-align:-%1px;").arg(depth, 0, 'f', 1);
    svg.replace(0, 4, QStringLiteral("<svg style=\"%1\"").arg(style));
    return svg;
}

QString slug(const QString &title)
{
    QString out = title.toLower();
    out.replace(QRegularExpression(QStringLiteral("[^\\w\\- ]")), QString());
    out.replace(QLatin1Char(' '), QLatin1Char('-'));
    return out;
}

class HtmlWriter
{
public:
    HtmlWriter(const EditorTheme &theme, const LinkReferences &references, bool autoNumberMath = false,
               qreal mathColumnPx = 0)
        : m_theme(theme)
        , m_references(references)
        , m_autoNumberMath(autoNumberMath)
        , m_mathColumnPx(mathColumnPx)
    {
    }

    QString inlineHtml(const QString &text)
    {
        return nodes(text, parseInline(text, &m_references));
    }

    QString nodes(const QString &text, const QList<InlineNode> &list)
    {
        QString out;
        for (const InlineNode &node : list) {
            const QString inner = text.mid(node.innerStart, node.innerEnd - node.innerStart);
            switch (node.type) {
            case InlineType::Text:
            case InlineType::Escape:
                out += escape(inner);
                break;
            case InlineType::Entity:
                out += text.mid(node.start, node.end - node.start);
                break;
            case InlineType::SoftBreak:
                out += QStringLiteral("\n");
                break;
            case InlineType::HardBreak:
                out += QStringLiteral("<br>\n");
                break;
            case InlineType::Emph:
                out += QStringLiteral("<em>") + nodes(text, node.children) + QStringLiteral("</em>");
                break;
            case InlineType::Strong:
                out += QStringLiteral("<strong>") + nodes(text, node.children) + QStringLiteral("</strong>");
                break;
            case InlineType::Strike:
                out += QStringLiteral("<del>") + nodes(text, node.children) + QStringLiteral("</del>");
                break;
            case InlineType::Highlight:
                out += QStringLiteral("<mark>") + nodes(text, node.children) + QStringLiteral("</mark>");
                break;
            case InlineType::Code: {
                QString code = inner;
                if (code.size() > 2 && code.startsWith(QLatin1Char(' ')) && code.endsWith(QLatin1Char(' '))
                    && !code.trimmed().isEmpty())
                    code = code.mid(1, code.size() - 2);
                out += QStringLiteral("<code>") + escape(code) + QStringLiteral("</code>");
                break;
            }
            case InlineType::Math: {
                MathTypesetOptions mathOptions;
                mathOptions.labels = m_mathLabels.isEmpty() ? nullptr : &m_mathLabels;
                mathOptions.labelContext = m_mathLabelsContext;
                const bool displayMath = node.title == QLatin1String("display");
                out += mathSvg(node.target, displayMath, m_theme, ++m_svgId, mathOptions,
                               displayMath ? m_mathColumnPx : 0);
                break;
            }
            case InlineType::Link:
                out += QStringLiteral("<a href=\"%1\"%2>").arg(escape(node.target),
                                                               node.title.isEmpty() ? QString()
                                                                                    : QStringLiteral(" title=\"%1\"").arg(escape(node.title)))
                    + nodes(text, node.children) + QStringLiteral("</a>");
                break;
            case InlineType::Image:
                out += QStringLiteral("<img src=\"%1\" alt=\"%2\">").arg(escape(node.target), escape(plainText(text, node.children)));
                break;
            case InlineType::AutoLink:
                out += QStringLiteral("<a href=\"%1\">%2</a>").arg(escape(node.target), escape(inner));
                break;
            case InlineType::HtmlTag:
                out += node.title;
                break;
            case InlineType::HtmlSpan:
                out += text.mid(node.start, node.innerStart - node.start) + nodes(text, node.children)
                    + text.mid(node.innerEnd, node.end - node.innerEnd);
                break;
            case InlineType::FootnoteRef:
                out += QStringLiteral("<sup class=\"footnote\"><a href=\"#fn-%1\">%1</a></sup>").arg(escape(node.target));
                break;
            }
        }
        return out;
    }

    QString blocks(const QList<Block> &list)
    {
        // First pass: assign automatic equation numbers and collect \label → tag mappings
        // so forward and backward \eqref/\ref references both resolve.
        QList<int> equationNumbers(list.size(), 0);
        m_mathLabels.clear();
        int nextEq = 1;
        for (int i = 0; i < list.size(); ++i) {
            if (list[i].kind != BlockKind::MathBlock)
                continue;
            const MathInfo info = mathInfo(list[i].text);
            const QString latex = list[i].text.mid(info.latex.start, info.latex.end - info.latex.start).trimmed();
            const MathBlockScan scanned = math::scanDisplayBlock(latex);
            if (m_autoNumberMath && scanned.equationsUsed > 0)
                equationNumbers[i] = nextEq;
            for (const MathBlockLabel &entry : scanned.labels) {
                if (entry.autoOffset >= 0) {
                    if (m_autoNumberMath)
                        m_mathLabels.insert(entry.name, QString::number(nextEq + entry.autoOffset));
                } else if (!entry.explicitTag.isEmpty()) {
                    m_mathLabels.insert(entry.name, entry.explicitTag);
                }
            }
            nextEq += scanned.equationsUsed;
        }
        m_mathLabelsContext = m_mathLabels.isEmpty() ? 0 : math::nextLabelContext();

        QString out;
        struct Open {
            int indent;
            bool ordered;
        };
        QList<Open> lists;
        const auto closeLists = [&](int indent) {
            while (!lists.isEmpty() && lists.last().indent >= indent) {
                out += lists.last().ordered ? QStringLiteral("</li></ol>\n") : QStringLiteral("</li></ul>\n");
                lists.removeLast();
            }
        };
        for (int i = 0; i < list.size(); ++i) {
            const Block &block = list[i];
            if (block.kind != BlockKind::ListItem)
                closeLists(0);
            switch (block.kind) {
            case BlockKind::Paragraph:
                if (!block.text.trimmed().isEmpty())
                    out += QStringLiteral("<p>") + inlineHtml(contentMap(block).text) + QStringLiteral("</p>\n");
                break;
            case BlockKind::Heading: {
                const int level = headingLevel(block);
                const QString text = contentMap(block).text;
                out += QStringLiteral("<h%1 id=\"%2\">").arg(level).arg(escape(slug(plainText(text, parseInline(text)))))
                    + inlineHtml(text) + QStringLiteral("</h%1>\n").arg(level);
                break;
            }
            case BlockKind::ListItem: {
                const ListInfo info = listInfo(block.text);
                if (!lists.isEmpty() && lists.last().indent > info.indent)
                    closeLists(info.indent + 1);
                if (!lists.isEmpty() && lists.last().indent == info.indent && lists.last().ordered != info.ordered)
                    closeLists(info.indent);
                if (lists.isEmpty() || lists.last().indent < info.indent) {
                    out += info.ordered ? QStringLiteral("<ol start=\"%1\">\n").arg(info.number) : QStringLiteral("<ul>\n");
                    lists.append({info.indent, info.ordered});
                } else {
                    out += QStringLiteral("</li>\n");
                }
                out += info.task ? QStringLiteral("<li class=\"task\"><input type=\"checkbox\" disabled%1> ")
                                       .arg(info.checked ? QStringLiteral(" checked") : QString())
                                 : QStringLiteral("<li>");
                out += inlineHtml(contentMap(block).text);
                break;
            }
            case BlockKind::Quote: {
                const QString text = contentMap(block).text;
                out += QStringLiteral("<blockquote>\n");
                for (const QString &paragraph : text.split(QRegularExpression(QStringLiteral("\\n\\s*\\n"))))
                    out += QStringLiteral("<p>") + inlineHtml(paragraph) + QStringLiteral("</p>\n");
                out += QStringLiteral("</blockquote>\n");
                break;
            }
            case BlockKind::CodeFence: {
                const FenceInfo info = fenceInfo(block.text);
                out += QStringLiteral("<pre><code%1>").arg(info.language.isEmpty() ? QString()
                                                                                   : QStringLiteral(" class=\"language-%1\"").arg(escape(info.language)))
                    + escape(block.text.mid(info.code.start, info.code.end - info.code.start)) + QStringLiteral("</code></pre>\n");
                break;
            }
            case BlockKind::IndentedCode: {
                QStringList lines = block.text.split(QLatin1Char('\n'));
                for (QString &line : lines)
                    line = line.mid(std::min<qsizetype>(4, line.size() - line.trimmed().size()));
                out += QStringLiteral("<pre><code>") + escape(lines.join(QLatin1Char('\n'))) + QStringLiteral("</code></pre>\n");
                break;
            }
            case BlockKind::MathBlock: {
                const MathInfo info = mathInfo(block.text);
                MathTypesetOptions mathOptions;
                mathOptions.equationNumber = equationNumbers[i];
                mathOptions.labels = m_mathLabels.isEmpty() ? nullptr : &m_mathLabels;
                mathOptions.labelContext = m_mathLabelsContext;
                out += QStringLiteral("<div class=\"math\">")
                    + mathSvg(block.text.mid(info.latex.start, info.latex.end - info.latex.start).trimmed(), true, m_theme,
                              ++m_svgId, mathOptions, m_mathColumnPx)
                    + QStringLiteral("</div>\n");
                break;
            }
            case BlockKind::Table: {
                const TableInfo info = tableInfo(block.text);
                out += QStringLiteral("<table>\n");
                for (int r = 0; r < info.rows.size(); ++r) {
                    out += r == 0 ? QStringLiteral("<thead><tr>") : QStringLiteral("<tr>");
                    for (int c = 0; c < info.columns; ++c) {
                        const QString tag = r == 0 ? QStringLiteral("th") : QStringLiteral("td");
                        const Align align = info.aligns.value(c);
                        const QString style = align == Align::Center ? QStringLiteral(" style=\"text-align:center\"")
                            : align == Align::Right                  ? QStringLiteral(" style=\"text-align:right\"")
                            : align == Align::Left                   ? QStringLiteral(" style=\"text-align:left\"")
                                                                     : QString();
                        QString cell;
                        if (c < info.rows[r].cells.size()) {
                            const Segment segment = info.rows[r].cells[c];
                            cell = inlineHtml(block.text.mid(segment.start, segment.end - segment.start));
                        }
                        out += QStringLiteral("<%1%2>%3</%1>").arg(tag, style, cell);
                    }
                    out += r == 0 ? QStringLiteral("</tr></thead>\n<tbody>\n") : QStringLiteral("</tr>\n");
                }
                out += QStringLiteral("</tbody></table>\n");
                break;
            }
            case BlockKind::Rule:
                out += QStringLiteral("<hr>\n");
                break;
            case BlockKind::Html:
                out += block.text + QLatin1Char('\n');
                break;
            case BlockKind::FrontMatter:
                break;
            }
        }
        closeLists(0);
        return out;
    }

private:
    const EditorTheme &m_theme;
    const LinkReferences &m_references;
    bool m_autoNumberMath = false;
    /// Content width of a styled page (the body's max-width). 0 when the page
    /// has no measure, so multline keeps its natural width.
    qreal m_mathColumnPx = 0;
    MathLabels m_mathLabels;
    quint64 m_mathLabelsContext = 0;
    int m_svgId = 0;
};

QString css(const EditorTheme &t)
{
    const QString body = t.bodyFamilies.isEmpty() ? QStringLiteral("sans-serif")
                                                  : QStringLiteral("\"%1\", sans-serif").arg(t.bodyFamilies.join(QStringLiteral("\", \"")));
    const QString mono = QStringLiteral("\"%1\", monospace").arg(t.monoFamilies.join(QStringLiteral("\", \"")));
    return QStringLiteral(R"(
html { font-size: %1px; background: %2; }
body { font-family: %3; color: %4; line-height: %5; max-width: %6px; margin: 0 auto; padding: 30px 30px 100px; background: %2; }
a { color: %7; }
h1, h2, h3, h4, h5, h6 { color: %8; font-weight: bold; line-height: 1.4; margin: 1rem 0; }
h1 { font-size: 2.25em; line-height: 1.2; border-bottom: 1px solid %9; padding-bottom: .3em; }
h2 { font-size: 1.75em; line-height: 1.225; border-bottom: 1px solid %9; padding-bottom: .3em; }
h3 { font-size: 1.5em; line-height: 1.43; } h4 { font-size: 1.25em; } h6 { color: %10; }
p, blockquote, ul, ol, table, pre { margin: 0.8em 0; }
ul, ol { padding-left: 30px; } li.task { list-style: none; } li.task input { margin: 0 0.4em 0 -1.4em; }
blockquote { border-left: 4px solid %11; padding: 0 15px; color: %12; }
code { font-family: %13; font-size: 0.9em; background: %14; padding: 0 2px; border-radius: 2px; }
pre { background: %15; border: 1px solid %16; border-radius: 3px; padding: 8px 12px; overflow: auto; line-height: 1.5; }
pre code { background: none; padding: 0; }
table { border-collapse: collapse; width: 100%; } th, td { border: 1px solid %17; padding: 6px 13px; }
tr:nth-child(2n) td { background: %18; }
hr { height: 2px; border: 0; background: %19; margin: 16px 0; }
mark { background: %20; }
.math { text-align: center; margin: 0.8em 0; overflow-x: auto; }
img { max-width: 100%; }
)")
        .arg(t.fontSize)
        .arg(t.background.name(), body, t.text.name())
        .arg(t.lineHeight)
        .arg(t.maxWidth)
        .arg(t.link.name(), t.heading.name(), t.headingRule.name(), t.muted.name(), t.quoteBar.name(),
             t.quoteText.name(), mono, t.inlineCodeBackground.name(), t.codeBackground.name(), t.codeBorder.name(),
             t.tableBorder.name(), t.tableStripe.name(), t.rule.name())
        .arg(t.highlightBackground.name());
}

} // namespace

QString exportToHtml(const QList<Block> &blocks, const EditorTheme &theme, const QString &title, const QString &baseDir,
                     const HtmlOptions &options)
{
    Q_UNUSED(baseDir);
    LinkReferences references;
    static const QRegularExpression definition(QStringLiteral("^ {0,3}\\[([^\\]^][^\\]]*)\\]:\\s*<?([^\\s>]+)>?"));
    for (const Block &block : blocks) {
        if (block.kind != BlockKind::Paragraph)
            continue;
        for (const QString &line : block.text.split(QLatin1Char('\n'))) {
            const QRegularExpressionMatch match = definition.match(line);
            if (match.hasMatch())
                references.insert(referenceKey(match.captured(1)), match.captured(2));
        }
    }
    // Styled pages set the body's content max-width to the theme measure.
    // (The padding is outside that, content-box.) Unstyled pages have no column.
    const qreal mathColumn = options.styled ? theme.maxWidth : 0;
    HtmlWriter writer(theme, references, options.autoNumberMath, mathColumn);
    QString body = writer.blocks(blocks);
    QString style;
    if (options.styled) {
        style = QStringLiteral("<style>%1</style>\n").arg(css(theme));
        if (options.outline) {
            // The headings in a fixed column on the left, linked to their ids.
            QString list;
            for (const MarkdownEditor::Heading &heading : MarkdownEditor::headingsOf(blocks)) {
                const QString text = plainText(heading.title, parseInline(heading.title));
                list += QStringLiteral("<li class=\"outline-h%1\"><a href=\"#%2\">%3</a></li>\n")
                            .arg(heading.level)
                            .arg(escape(slug(text)), escape(text));
            }
            body = QStringLiteral("<nav class=\"outline\"><ul>\n%1</ul></nav>\n<main>\n%2</main>\n").arg(list, body);
            style += QStringLiteral(
                         "<style>nav.outline { position: fixed; top: 0; left: 0; bottom: 0; width: 260px; overflow: auto;"
                         " padding: 30px 16px; box-sizing: border-box; border-right: 1px solid %1; background: %2;"
                         " font-size: 14px; line-height: 1.6; }"
                         " nav.outline ul { list-style: none; padding: 0; margin: 0; }"
                         " nav.outline a { color: %3; text-decoration: none; }"
                         " nav.outline .outline-h2 { padding-left: 14px; } nav.outline .outline-h3 { padding-left: 28px; }"
                         " nav.outline .outline-h4 { padding-left: 42px; } nav.outline .outline-h5 { padding-left: 56px; }"
                         " nav.outline .outline-h6 { padding-left: 70px; }"
                         " @media (min-width: 900px) { body { padding-left: 290px; } }"
                         " @media (max-width: 899px) { nav.outline { display: none; } }</style>\n")
                         .arg(theme.border.name(), theme.sidebarBackground.name(), theme.sidebarText.name());
        }
    }
    return QStringLiteral("<!doctype html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n"
                          "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
                          "<title>%1</title>\n%2%3</head>\n<body>\n%4%5</body>\n</html>\n")
        .arg(escape(title), style, options.head.isEmpty() ? QString() : options.head + QLatin1Char('\n'), body,
             options.body.isEmpty() ? QString() : options.body + QLatin1Char('\n'));
}

QString markdownToHtml(const QString &markdown, const EditorTheme &theme, bool autoNumberMath)
{
    const LinkReferences references;
    HtmlWriter writer(theme, references, autoNumberMath);
    return QStringLiteral("<html><head><meta charset=\"utf-8\"></head><body>%1</body></html>")
        .arg(writer.blocks(blocksFromMarkdown(markdown)));
}

QString expandPageText(const QString &text, const PrintOptions &options, int page, int pageCount)
{
    QString out = text;
    out.replace(QLatin1String("${title}"), options.title);
    out.replace(QLatin1String("${author}"), options.author);
    out.replace(QLatin1String("${date}"), QLocale().toString(QDate::currentDate(), QLocale::ShortFormat));
    out.replace(QLatin1String("${pageNo}"), QString::number(page));
    out.replace(QLatin1String("${pageCount}"), QString::number(pageCount));
    return out;
}

bool printDocument(const MarkdownEditor *editor, QPagedPaintDevice *device, const EditorTheme &theme,
                   const PrintOptions &options)
{
    // Lay out in CSS pixels, as on screen, and scale to the device.
    const qreal scale = device->logicalDpiX() / 96.0;
    const QRectF pageRect = device->pageLayout().paintRectPixels(device->logicalDpiX());
    const qreal width = pageRect.width() / scale;
    // Room for a header and a footer, when there are any.
    constexpr qreal band = 30;
    const qreal top = options.header.trimmed().isEmpty() ? 0 : band;
    const qreal bottom = options.footer.trimmed().isEmpty() ? 0 : band;
    const qreal height = pageRect.height() / scale - top - bottom;
    if (height < 50)
        return false;

    const std::vector<std::unique_ptr<RenderedBlock>> rendered = editor->renderForPrint(width, theme);
    const QList<Block> &blocks = editor->blocks();
    int topLevel = 7;
    if (options.pageBreakOnTopHeadings) {
        for (const Block &block : blocks) {
            if (block.kind == BlockKind::Heading)
                topLevel = std::min(topLevel, headingLevel(block));
        }
    }

    // First where everything goes, so that "${pageCount}" is known before painting.
    struct Piece {
        int page;
        size_t block;
        qreal y;      // on the page
        qreal from;   // into the block, for blocks taller than a page
        qreal length;
    };
    QList<Piece> pieces;
    int page = 0;
    qreal y = 0;
    for (size_t i = 0; i < rendered.size(); ++i) {
        const RenderedBlock &block = *rendered[i];
        const Block &source = blocks[int(i)];
        if (i > 0)
            y += MarkdownEditor::gapBetween(blocks[int(i) - 1], *rendered[i - 1], source, block, 1.0);
        if (source.kind == BlockKind::Paragraph && source.text.trimmed().isEmpty())
            continue;
        const bool breakHere = source.kind == BlockKind::Heading && headingLevel(source) == topLevel;
        if (y > 0 && (breakHere || (y + block.height > height && block.height <= height))) {
            ++page;
            y = 0;
        }
        // A block taller than a page is drawn in slices, one per page.
        qreal drawn = 0;
        while (true) {
            const qreal room = height - y;
            pieces.append({page, i, y, drawn, std::min(room, block.height - drawn)});
            if (block.height - drawn <= room) {
                y += block.height - drawn;
                break;
            }
            drawn += room;
            ++page;
            y = 0;
        }
    }
    const int pageCount = page + 1;

    QPainter painter;
    if (!painter.begin(device))
        return false;
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.scale(scale, scale);
    const auto paintBands = [&](int number) {
        QFont font = theme.bodyFont();
        font.setPixelSize(11);
        painter.setFont(font);
        painter.setPen(theme.muted);
        const auto paintText = [&](const QString &text, qreal at) {
            const QStringList parts = expandPageText(text, options, number, pageCount).split(QLatin1Char('|'));
            const QRectF line(0, at, width, band - 10);
            if (parts.size() == 1) {
                painter.drawText(line, Qt::AlignCenter, parts[0].trimmed());
                return;
            }
            painter.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, parts.value(0).trimmed());
            painter.drawText(line, Qt::AlignCenter, parts.value(1).trimmed());
            painter.drawText(line, Qt::AlignRight | Qt::AlignVCenter, parts.value(2).trimmed());
        };
        if (top > 0)
            paintText(options.header, 0);
        if (bottom > 0)
            paintText(options.footer, top + height + 10);
    };
    int current = 0;
    paintBands(1);
    for (const Piece &piece : std::as_const(pieces)) {
        while (current < piece.page) {
            device->newPage();
            ++current;
            paintBands(current + 1);
        }
        painter.save();
        painter.translate(0, top + piece.y - piece.from);
        const QRectF clip(0, piece.from, width, piece.length);
        painter.setClipRect(clip);
        MarkdownEditor::paintRendered(painter, *rendered[piece.block], theme, clip, 1.0);
        painter.restore();
    }
    painter.end();
    return true;
}

QString markdownReference()
{
    return QStringLiteral(R"md(# Markdown Reference

Markwell shows a document as it reads. Put the caret into **anything** and its Markdown appears, so it can be changed; move away and it is formatted again.

## Text

Write **strong**, *emphasis*, ***both***, `code`, ~~strike~~, ==highlight==, <u>underline</u>, H<sub>2</sub>O and x<sup>2</sup>. A [link](https://example.com), an autolink <https://example.com>, and a bare one: https://www.qt.io.

Escapes such as \*this\* stay literal. Entities: &copy; &rarr; &hellip;

## Lists

- An item
- Another, with a nested list
  - nested item
    - deeper
- [ ] a task to do
- [x] a task done

1. First
2. Second
3. Third

## Quotes

> A quote can run
> over several lines.
>
> And hold paragraphs.

## Code

```cpp
#include <iostream>

int main() {
    std::cout << "Hello, world!" << std::endl; // greet
    return 0;
}
```

## Math

Inline math sits in the line: $e^{i\pi} + 1 = 0$, and $\sum_{k=1}^n k = \frac{n(n+1)}{2}$.

$$
\int_0^\infty e^{-x^2}\,dx = \frac{\sqrt{\pi}}{2}
$$

## Tables

| Shortcut | Action | Notes |
| :------- | :----: | ----: |
| Ctrl+B | Strong | **bold** |
| Ctrl+I | Emphasis | *italic* |
| Ctrl+/ | Source mode | toggles |

---

## Typing shortcuts

Start a line with `# ` for a heading, `- ` or `1. ` for a list, `> ` for a quote, `- [ ] ` for a task. Type ```` ``` ```` or `$$` and press Enter for a code or math block, or `| a | b |` and Enter for a table.
)md");
}

} // namespace markwell
