#pragma once

#include "Document.h"
#include "EditorTheme.h"
#include "Inline.h"
#include "MathRenderer.h"

#include <QList>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QTextDocument>

#include <memory>

namespace markwell {

class ImageStore;

/// Ties a stretch of the laid-out document to a stretch of block text. When
/// both lengths are equal and the run is not atomic, characters correspond one
/// to one; otherwise the run is one unit (a formula, a picture, an entity) and
/// only its two ends correspond.
struct Run {
    int docPos = 0;
    int docLength = 0;
    int sourcePos = 0;
    int sourceLength = 0;
    bool atomic = false;
};

struct Decoration {
    enum Type { CodeBox, MathBox, MathSource, QuoteBar, Rule, HeadingRule, Bullet, Number, Checkbox, Label, CodeSpan, Pill };
    Type type = CodeBox;
    QRectF rect;
    QString text;
    bool checked = false;
    int level = 0;
};

struct TocEntry {
    int level = 1;
    QString title;
    friend bool operator==(const TocEntry &, const TocEntry &) = default;
};

/// Whether a paragraph is "[TOC]", which shows the document's headings.
bool isTableOfContents(const Block &block);

struct RenderContext {
    const EditorTheme *theme = nullptr;
    qreal width = 600;
    qreal zoom = 1.0;
    /// The caret's offset in the block text while the block is being edited, -1 otherwise.
    int caret = -1;
    int listNumber = 1;
    int listDepth = 0;
    QString baseDir;
    const LinkReferences *references = nullptr;
    ImageStore *images = nullptr;
    /// For printing and export: no editing state, pictures that are loading left out.
    bool print = false;
    /// The headings, for a "[TOC]" paragraph.
    const QList<TocEntry> *toc = nullptr;
    /// First automatic equation number for a display math block (0 disables numbering).
    int mathNumber = 0;
    /// Document-wide label → tag text map for \ref/\eqref, and its cache context ID.
    const MathLabels *mathLabels = nullptr;
    quint64 mathLabelsContext = 0;
};

/// One block, laid out and ready to paint. Coordinates are relative to the
/// block's top-left corner.
class RenderedBlock
{
public:
    std::unique_ptr<QTextDocument> doc;
    QList<Run> runs;
    QList<Decoration> decorations;
    QPointF docOffset;
    qreal height = 0;
    qreal marginTop = 0;
    qreal marginBottom = 0;
    /// Room below the document inside the block (padding of code boxes, heading rules).
    qreal bottomPad = 0;
    bool waitingForImages = false;
    bool hasImages = false;

    int toDoc(int source) const;
    int toSource(int docPos) const;
    /// The caret's rectangle, one pixel wide, at a source offset.
    QRectF caretRect(int source, int extra = 0) const;
    /// The whole line holding a source offset, spacing included.
    QRectF lineRect(int source) const;
    qreal docHeight() const;
    /// The source offset nearest to a point.
    int hitTest(const QPointF &point) const;
    /// Rectangles covering a source range, line by line, for selection and search hits.
    QList<QRectF> rangeRects(int from, int to) const;
    /// The link under a point, empty when none.
    QString anchorAt(const QPointF &point) const;
    /// The visual line that holds a source offset, as source offsets [start, end].
    Segment lineAt(int source) const;
};

std::unique_ptr<RenderedBlock> renderBlock(const Block &block, const RenderContext &context);

/// The room kept above and below a block. It depends on the kind of block
/// (and a heading's level) only, so it is known without laying the block out.
struct BlockMargins {
    qreal top = 0;
    qreal bottom = 0;
};
BlockMargins blockMargins(const Block &block, const EditorTheme &theme, qreal zoom);

/// Guesses how tall blocks will be from their text and the theme's metrics,
/// without laying anything out. The editor lays out only the blocks near the
/// screen; the rest of a long document stands in at these heights until it is
/// scrolled to. Guessing close keeps the scroll bar honest, nothing more.
class HeightEstimator
{
public:
    HeightEstimator() = default;
    HeightEstimator(const EditorTheme &theme, qreal width, qreal zoom);
    /// The block as shown when not being edited.
    qreal estimate(const Block &block, int listDepth, int tocEntries) const;

private:
    /// Lines of `length` characters wrapped at `width`.
    qreal wrappedLines(qsizetype length, qreal charWidth, qreal width) const;
    qreal textHeight(QStringView text, qreal width) const;

    qreal m_width = 600;
    qreal m_zoom = 1.0;
    qreal m_fontSize = 16;
    qreal m_bodyLine = 26;
    qreal m_bodyChar = 8;
    qreal m_monoLine = 22;
    qreal m_monoChar = 8;
    qreal m_quoteIndent = 19;
    qreal m_codePadX = 13;
    qreal m_codePadY = 8;
    qreal m_tocLine = 23;
    qreal m_headingLine[7] = {};
    qreal m_headingChar[7] = {};
    qreal m_headingPad[7] = {};
};

/// What decides how a block being edited looks: which constructs the caret
/// stands in. Equal keys render alike, so a block need not be laid out again.
QString revealKey(const Block &block, int caret, const LinkReferences *references);

/// Inline parsing is cached by text; references changing makes the cache stale.
QList<InlineNode> cachedInline(const QString &text, const LinkReferences *references);
void clearInlineCache();

} // namespace markwell
