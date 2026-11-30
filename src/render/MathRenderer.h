#pragma once

#include <QColor>
#include <QHash>
#include <QList>
#include <QMetaType>
#include <QPointF>
#include <QString>

#include <cstddef>
#include <memory>

class QPainter;

namespace ot {

/// Document-wide label name → displayed tag text (e.g. "eq:euler" → "1" or "3.1").
using MathLabels = QHash<QString, QString>;

/// One \label found inside a display math block, independent of its block position.
struct MathBlockLabel {
    QString name;
    /// Non-negative offset from the block's starting automatic equation number;
    /// -1 when the label attaches to an explicit \tag instead.
    int autoOffset = -1;
    /// Non-empty when autoOffset < 0 and an explicit \tag is present.
    QString explicitTag;
    friend bool operator==(const MathBlockLabel &, const MathBlockLabel &) = default;
};

/// Position-independent numbering and label summary for one display math block.
struct MathBlockScan {
    int equationsUsed = 0;
    QList<MathBlockLabel> labels;
    friend bool operator==(const MathBlockScan &, const MathBlockScan &) = default;
};

/// Document-state options for typesetting a formula (automatic numbering and labels).
struct MathTypesetOptions {
    /// First automatic equation number for unstarred display environments; 0 disables numbering.
    int equationNumber = 0;
    /// Document label map for \ref/\eqref, or nullptr when none.
    const MathLabels *labels = nullptr;
    /// Process-wide unique context ID identifying `*labels` (from math::nextLabelContext()).
    quint64 labelContext = 0;
    /// Line width for `multline` and `multlined`, in em at the formula's font size.
    /// 0 keeps those environments at their natural width. Other formulas ignore it,
    /// and a positive value is snapped down to a multiple of 0.5em, so dragging the
    /// window does not re-typeset the document.
    double displayWidthEm = 0;
};

/// One laid-out formula, ready to draw at any size and colour.
class Formula
{
public:
    virtual ~Formula() = default;
    /// Width in pixels at the formula's nominal pixelSize (or in em when pixelSize == 1).
    virtual qreal width() const = 0;
    /// Height above the baseline.
    virtual qreal ascent() const = 0;
    /// Depth below the baseline.
    virtual qreal descent() const = 0;
    /// Whether parsing or layout reported an error (Error or Fatal diagnostic).
    virtual bool hasErrors() const { return false; }
    /// Whether a fatal resource limit was exceeded (source too long, macro loop, etc.).
    virtual bool hasFatalError() const { return false; }
    /// Whether the formula carries one or more \tag boxes.
    virtual bool hasTags() const { return false; }
    /// How many automatic equation numbers this formula consumed.
    virtual int equationsUsed() const { return 0; }
    /// Widest \tag box at the formula's nominal pixelSize (0 when untagged).
    virtual qreal maxTagWidth() const { return 0; }
    /// Ascent above the baseline including any \tag boxes.
    virtual qreal tagAscent() const { return ascent(); }
    /// Depth below the baseline including any \tag boxes.
    virtual qreal tagDescent() const { return descent(); }

    /// Draws with the baseline starting at `origin`, scaled by `scale`, using the
    /// nominal pixelSize and colour passed to typeset().
    virtual void draw(QPainter *painter, const QPointF &origin, qreal scale) const = 0;

    /// Draws with the baseline starting at `origin` using explicit `pxPerEm` and `color`.
    /// Tags are right-aligned to `tagRight` (in painter coordinates) when `tagRight >= 0`,
    /// or placed 1em after the formula otherwise. When `errorColor` is valid, error items
    /// are painted in that colour without re-typesetting.
    virtual void draw(QPainter *painter, const QPointF &origin, qreal pxPerEm, const QColor &color,
                      qreal tagRight = -1, const QColor &errorColor = QColor()) const = 0;

    /// Renders the formula to a standalone SVG string using mathset's outline writer.
    /// When `errorColor` is valid, error items use that colour instead of the default red.
    virtual QString toSvg(qreal pxPerEm, const QColor &color, qreal padding = 0.1, bool drawTags = true,
                          const QColor &errorColor = QColor()) const = 0;
};

/// Typesets LaTeX math via mathset. Layout is size- and colour-independent.
/// The text colour and the error colour are applied when drawing, so zooming
/// or switching themes never re-typesets. An equation number and a label map
/// do change the layout; they are part of the engine's cache key.
namespace math {

/// False when the math fonts could not be found; formulas then stay as text.
bool available();

/// Whether braces, environments and \left/\right pairs balance (and no trailing ^/_).
bool isComplete(const QString &latex);

/// Typesets LaTeX once per (latex, display, equationNumber, labelContext) and, only
/// when the source contains `multline`, the column width in em snapped to 0.5em.
/// `pixelSize` and `color` are applied at draw time and do not enter the cache key.
/// Returns nullptr when fonts are unavailable or the source is empty.
std::shared_ptr<const Formula> typeset(const QString &latex, bool display, qreal pixelSize = 1.0,
                                       const QColor &color = Qt::black, const MathTypesetOptions &options = {});

/// Typesets LaTeX in em units (pixelSize == 1.0); pass pixelSize and colour at draw time.
std::shared_ptr<const Formula> typesetEm(const QString &latex, bool display, const MathTypesetOptions &options = {});

/// Fast parse-only scan (no font lookup or layout) to find how many automatic
/// equation numbers a display block consumes and which \label definitions it holds.
MathBlockScan scanDisplayBlock(const QString &latex);

/// Allocates a process-wide unique context ID for a document's MathLabels map.
quint64 nextLabelContext();

/// Number of entries currently held in the math engine's LRU cache.
std::size_t cacheSize();

/// Clears the math engine's formula cache.
void clearCache();

} // namespace math

} // namespace ot

Q_DECLARE_METATYPE(std::shared_ptr<const ot::Formula>)
