#pragma once

#include <QColor>
#include <QPointF>
#include <QString>

#include <cstddef>
#include <memory>

class QPainter;

namespace ot {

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

    /// Renders the formula to a standalone SVG string using ot-math's outline writer.
    /// When `errorColor` is valid, error items use that colour instead of the default red.
    virtual QString toSvg(qreal pxPerEm, const QColor &color, qreal padding = 0.1, bool drawTags = true,
                          const QColor &errorColor = QColor()) const = 0;
};

/// Typesets LaTeX math via ot-math. Layout is size- and colour-independent and
/// cached by (latex, display) so zooming or switching themes never re-typesets.
namespace math {

/// False when the math fonts could not be found; formulas then stay as text.
bool available();

/// Whether braces, environments and \left/\right pairs balance (and no trailing ^/_).
bool isComplete(const QString &latex);

/// Typesets LaTeX once per (latex, display); `pixelSize` and `color` are applied
/// at draw time and do not enter the cache key. Returns nullptr when fonts are
/// unavailable or the source is empty.
std::shared_ptr<const Formula> typeset(const QString &latex, bool display, qreal pixelSize = 1.0,
                                       const QColor &color = Qt::black);

/// Typesets LaTeX in em units (pixelSize == 1.0); pass pixelSize and colour at draw time.
std::shared_ptr<const Formula> typesetEm(const QString &latex, bool display);

/// Number of entries currently held in the math engine's LRU cache.
std::size_t cacheSize();

/// Clears the math engine's formula cache.
void clearCache();

} // namespace math

} // namespace ot
