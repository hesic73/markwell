#include "TextObjects.h"

#include "MathRenderer.h"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QFontInfo>
#include <QHash>
#include <QPainter>
#include <QPointer>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QTextObjectInterface>

#include <algorithm>

namespace markwell {

namespace {

constexpr int MathDisplayProperty = QTextFormat::UserProperty + 21;
constexpr int MathSizeProperty = QTextFormat::UserProperty + 22;
constexpr int MathColorProperty = QTextFormat::UserProperty + 23;
constexpr int MathScaleProperty = QTextFormat::UserProperty + 24;
constexpr int MathColumnWidthProperty = QTextFormat::UserProperty + 25;
/// Paint-time colour of error glyphs. Invalid keeps the red stored by the engine.
constexpr int MathErrorColorProperty = QTextFormat::UserProperty + 26;
constexpr int MathFormulaProperty = QTextFormat::UserProperty + 27;

/// Minimum horizontal gap (in em) between a display formula and its right-aligned \tag.
constexpr qreal TagGapEm = 1.0;

std::shared_ptr<const Formula> formulaFor(const QTextFormat &format)
{
    const QVariant stored = format.property(MathFormulaProperty);
    if (stored.isValid()) {
        if (auto formula = stored.value<std::shared_ptr<const Formula>>())
            return formula;
    }
    return math::typesetEm(format.stringProperty(MathSourceProperty), format.boolProperty(MathDisplayProperty));
}

/// Draws typeset LaTeX. Qt gives an inline object the descent of its format's
/// font, so each formula carries a font chosen for a descent as deep as the
/// formula's own; the line then makes room below the baseline too.
class MathObject : public QObject, public QTextObjectInterface
{
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)

public:
    using QObject::QObject;

    QSizeF intrinsicSize(QTextDocument *, int, const QTextFormat &format) override
    {
        const std::shared_ptr<const Formula> formula = formulaFor(format);
        if (!formula)
            return {};
        const qreal pxPerEm = format.doubleProperty(MathSizeProperty) * format.doubleProperty(MathScaleProperty);
        const QFontMetricsF metrics(format.toCharFormat().font());
        const qreal fw = formula->width() * pxPerEm;
        const qreal ascent = (formula->hasTags() ? formula->tagAscent() : formula->ascent()) * pxPerEm;
        const qreal colWidth = format.doubleProperty(MathColumnWidthProperty);
        if (formula->hasTags()) {
            const qreal tagW = formula->maxTagWidth() * pxPerEm;
            const qreal gap = TagGapEm * pxPerEm;
            const qreal totalW = colWidth > 0 ? std::max(colWidth, fw + gap + tagW) : (fw + gap + tagW);
            return QSizeF(totalW, ascent + metrics.descent());
        }
        return QSizeF(fw, ascent + metrics.descent());
    }

    void drawObject(QPainter *painter, const QRectF &rect, QTextDocument *document, int position,
                    const QTextFormat &format) override
    {
        const std::shared_ptr<const Formula> formula = formulaFor(format);
        if (!formula)
            return;
        const qreal pxPerEm = format.doubleProperty(MathSizeProperty) * format.doubleProperty(MathScaleProperty);
        const QColor color = format.colorProperty(MathColorProperty);
        const QColor errorColor = format.colorProperty(MathErrorColorProperty);
        const qreal ascent = (formula->hasTags() ? formula->tagAscent() : formula->ascent()) * pxPerEm;
        qreal baseline = rect.top() + ascent;
        const QTextBlock block = document->findBlock(position);
        if (const QTextLayout *layout = block.layout()) {
            const QTextLine line = layout->lineForTextPosition(position - block.position());
            if (line.isValid())
                baseline = document->documentLayout()->blockBoundingRect(block).top() + line.y() + line.ascent();
        }
        const qreal colWidth = format.doubleProperty(MathColumnWidthProperty);
        if (colWidth > 0 && formula->hasTags()) {
            // Centre the equation in the column unless it would crowd the right-aligned tag.
            const qreal fw = formula->width() * pxPerEm;
            const qreal tagW = formula->maxTagWidth() * pxPerEm;
            const qreal gap = TagGapEm * pxPerEm;
            qreal fx = (rect.width() - fw) / 2.0;
            const qreal maxFx = rect.width() - tagW - gap - fw;
            if (fx > maxFx)
                fx = std::max<qreal>(0.0, maxFx);
            formula->draw(painter, QPointF(rect.left() + fx, baseline), pxPerEm, color, rect.right(), errorColor);
        } else {
            formula->draw(painter, QPointF(rect.left(), baseline), pxPerEm, color, -1, errorColor);
        }
    }
};

MathObject *mathObject()
{
    static QPointer<MathObject> object;
    if (!object)
        object = new MathObject(QCoreApplication::instance());
    return object;
}

/// The smallest pixel size of the font whose descent reaches `depth`.
QFont fontWithDescent(const QFont &base, qreal depth)
{
    // Measuring fonts is slow, and the same few depths come back all the time.
    static QHash<QString, int> cache;
    const QString key = base.key() + QLatin1Char('|') + QString::number(qRound(depth * 8));
    QFont font = base;
    if (const auto found = cache.constFind(key); found != cache.constEnd()) {
        font.setPixelSize(*found);
        return font;
    }
    int chosen = 399;
    for (int pixels = 4; pixels < 400; pixels += 1) {
        font.setPixelSize(pixels);
        if (QFontMetricsF(font).descent() >= depth) {
            chosen = pixels;
            break;
        }
    }
    if (cache.size() > 4096)
        cache.clear();
    cache.insert(key, chosen);
    font.setPixelSize(chosen);
    return font;
}

} // namespace

bool mathTypesets(const QString &latex, bool display, qreal pixelSize)
{
    Q_UNUSED(pixelSize);
    const std::shared_ptr<const Formula> formula = math::typesetEm(latex, display);
    return formula != nullptr && !formula->hasErrors();
}

bool insertMath(QTextCursor &cursor, const QString &latex, bool display, const QTextCharFormat &textFormat,
                qreal maxWidth, qreal sizeFactor, bool fullWidth, bool *hasErrors, const QColor &errorColor,
                const MathTypesetOptions &mathOptions)
{
    const QFont font = textFormat.font();
    const int pixels = font.pixelSize() > 0 ? font.pixelSize() : QFontInfo(font).pixelSize();
    // A touch larger than the text, as in typeset documents; display math more so.
    const qreal factor = sizeFactor > 0 ? sizeFactor : (display ? 1.2 : 1.08);
    const qreal pixelSize = pixels * factor;
    const QColor color = textFormat.foreground().color();
    MathTypesetOptions options = mathOptions;
    // Display blocks take the content column. Converted to em at this formula's
    // size; typeset() applies it to multline only.
    if (display && fullWidth && maxWidth > 0 && pixelSize > 0 && !(options.displayWidthEm > 0))
        options.displayWidthEm = static_cast<double>(maxWidth / pixelSize);
    const std::shared_ptr<const Formula> formula = math::typesetEm(latex, display, options);
    if (!formula)
        return false;
    if (hasErrors)
        *hasErrors = formula->hasErrors();

    QAbstractTextDocumentLayout *layout = cursor.document()->documentLayout();
    if (!layout->handlerForObject(MathObjectType))
        layout->registerHandler(MathObjectType, mathObject());

    // A formula wider than the column is shrunk, down to a limit where it stays readable.
    const bool tagged = formula->hasTags();
    const qreal unscaledWidth = tagged ? (formula->width() + TagGapEm + formula->maxTagWidth()) * pixelSize
                                       : formula->width() * pixelSize;
    const qreal scale = maxWidth > 0 && unscaledWidth > maxWidth ? qMax(0.5, maxWidth / unscaledWidth) : 1.0;
    const qreal descentPx = (tagged ? formula->tagDescent() : formula->descent()) * pixelSize * scale;

    QTextCharFormat format = textFormat;
    format.setObjectType(MathObjectType);
    format.setVerticalAlignment(QTextCharFormat::AlignBaseline);
    format.setFont(fontWithDescent(textFormat.font(), descentPx));
    format.setProperty(MathSourceProperty, latex);
    format.setProperty(MathDisplayProperty, display);
    format.setProperty(MathSizeProperty, pixelSize);
    format.setProperty(MathColorProperty, color);
    format.setProperty(MathScaleProperty, scale);
    format.setProperty(MathColumnWidthProperty, (fullWidth && tagged && maxWidth > 0) ? maxWidth : 0.0);
    if (errorColor.isValid())
        format.setProperty(MathErrorColorProperty, errorColor);
    format.setProperty(MathFormulaProperty, QVariant::fromValue(formula));
    format.setBackground(Qt::NoBrush);
    cursor.insertText(QString(QChar::ObjectReplacementCharacter), format);
    return true;
}

} // namespace markwell

#include "TextObjects.moc"
