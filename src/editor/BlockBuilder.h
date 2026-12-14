#pragma once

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

inline constexpr QChar LineSeparator(0x2028);
/// Line height of headings, by level, relative to their font size, never
/// shorter than the heading font's natural Latin + CJK single-line box so an
/// empty "# " heading and one holding Latin or CJK text have identical height.
inline constexpr qreal HeadingLineHeights[] = {1.2, 1.2, 1.225, 1.43, 1.4, 1.4, 1.4};

inline qreal headingLineHeight(const QFont &font, int level)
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
inline qreal codeLineHeight(const EditorTheme &theme, qreal zoom)
{
    return std::round(theme.fontSize * zoom * 0.9 * theme.codeLineHeight);
}

/// Where a block's layout has its origin, in document coordinates: line
/// positions are relative to it.
inline QPointF layoutOrigin(const QTextDocument *doc, const QTextBlock &block)
{
    return doc->documentLayout()->blockBoundingRect(block).topLeft();
}

inline bool nodeHolds(const InlineNode &node, int caret)
{
    return caret >= 0 && caret >= node.start && caret <= node.end;
}

/// Builds the laid-out document for one block.
class BlockBuilder
{
public:
    BlockBuilder(RenderedBlock &out, const Block &block, const RenderContext &context);
    void build();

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

    void setDocWidth(qreal left, qreal right);
    /// Inserts a formula. Registering its handler gives the document a layout,
    /// and from then on every insertion would lay the paragraph out again: long
    /// paragraphs with math took time quadratic in their length. An edit block
    /// puts all layout off until finish(). (Not opened for every block: tables
    /// without math build faster outside one.)
    bool insertFormula(const QString &latex, bool display, const QTextCharFormat &format, qreal sizeFactor = 0,
                       bool fullWidth = false, bool *hasErrors = nullptr, int equationNumber = 0);

    void addRun(int docPos, int docLength, int source, int sourceLength, bool atomic);
    // ---- Formats ---------------------------------------------------------

    QTextCharFormat bodyFormat(const QColor &color = {}) const;
    QTextCharFormat markerFormat(QTextCharFormat format) const;
    QTextCharFormat codeFormat(QTextCharFormat format) const;
    QTextCharFormat linkFormat(QTextCharFormat format, const QString &href) const;
    QTextBlockFormat lineFormat(qreal lineHeight, Qt::Alignment align = Qt::AlignLeft) const;
    qreal bodyLineHeight() const { return std::round(m_fontSize * m_theme.lineHeight); }

    // ---- Inserting text ----------------------------------------------------

    /// Block text [from, to), one to one.
    void source(int from, int to, const QTextCharFormat &format);
    /// Content [from, to) of a content map, split where the source jumps.
    void content(const ContentMap &map, int from, int to, const QTextCharFormat &format);
    void atomic(const QString &display, int sourceFrom, int sourceTo, const QTextCharFormat &format);
    bool math(const QString &latex, bool display, const QTextCharFormat &format, int sourceFrom, int sourceTo,
              qreal sizeFactor = 0, bool fullWidth = false, int equationNumber = 0);

    /// A length from an HTML attribute: percents are of `base`, anything else is pixels.
    qreal imageLength(const QString &given, qreal base) const;
    /// A picture; when it cannot be shown, its description in its place.
    /// `zoomPercent` is Typora's `style="zoom:N%"`: a scale of the size after
    /// width and height, or of the picture's own size when neither is set.
    void image(const QString &target, const QString &alt, const QString &width, const QString &height,
               qreal zoomPercent, const QTextCharFormat &format, int sourceFrom, int sourceTo);

    // ---- Inline Markdown -----------------------------------------------------

    void inlineNodes(const ContentMap &map, const QList<InlineNode> &nodes, const QTextCharFormat &format, int caret);
    /// What follows a link's text while the caret is in it: the target in the
    /// link's colour, underlined, and the title in italics, as Typora shows them.
    void linkTail(const ContentMap &map, const InlineNode &node, const QTextCharFormat &format);
    QTextCharFormat styledFormat(const InlineNode &node, QTextCharFormat format) const;
    void inlineContent(const ContentMap &map, const QTextCharFormat &format);
    // ---- Kinds ---------------------------------------------------------------

    void paragraph();
    /// Footnote definitions, as Typora lists them: a muted "[^ 1 ]:" label, the
    /// text a little smaller, and a link back to the reference.
    void footnotes(const QList<FootnoteDefinition> &definitions);
    /// The headings of the document, each a link to its heading, indented by level.
    void tableOfContents();
    void heading();
    void listItem();
    void quote();
    void codeText(int from, int to, const QString &language, const QTextCharFormat &format);
    void code();
    /// LaTeX source coloured as Typora's math editor does: commands, and braces.
    void texSource(int from, int to, const QTextCharFormat &format);
    void mathBlock();
    void table();
    void tableBody();
    void rule();
    void html();
    void finish();
    /// The boxes behind a stretch of text, one for each line it is on. They
    /// hug the text (Typora's inline code is about 18px tall in 26px lines)
    /// and stand a little out on either side.
    void addBoxes(const Box &box);
};

} // namespace ot
