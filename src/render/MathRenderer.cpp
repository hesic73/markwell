#include "MathRenderer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPainter>

#include <mathset/engine.h>
#include <mathset/qt/renderer.h>
#include <mathset/svg.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <string>

namespace ot {

namespace {

constexpr std::size_t CacheEntries = 2048;
/// Guard against pathological explicit dimensions (\rule{100000pt}{...}) blowing up
/// Qt layout or export canvas sizes.
constexpr double MaxExtentEm = 1000.0;

QString resolveMathFont()
{
    const auto pickFrom = [](const QString &candidate) -> QString {
        if (candidate.isEmpty())
            return {};
        const QFileInfo info(candidate);
        if (info.isFile())
            return info.absoluteFilePath();
        const QString nested = QDir(candidate).filePath(QStringLiteral("latinmodern-math.otf"));
        if (QFileInfo::exists(nested))
            return QFileInfo(nested).absoluteFilePath();
        return {};
    };

    const QStringList candidates = {
        qEnvironmentVariable("MATHSET_FONTS"),
        qEnvironmentVariable("MATHSET_MATH_FONT"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/open-typora/fonts"),
#ifdef MATHSET_INSTALL_FONTS
        QStringLiteral(MATHSET_INSTALL_FONTS),
#endif
        QStringLiteral(MATHSET_SOURCE_FONTS),
    };
    for (const QString &candidate : candidates) {
        const QString found = pickFrom(candidate);
        if (!found.isEmpty())
            return found;
    }
    return {};
}

struct MathState {
    std::shared_ptr<mathset::Engine> engine;
    std::shared_ptr<mathset::qt::Renderer> renderer;

    MathState()
    {
        const QString fontPath = resolveMathFont();
        if (fontPath.isEmpty())
            return;
        mathset::Engine::Config config;
        config.fonts.mathFont = fontPath.toStdString();
        config.cacheEntries = CacheEntries;
        std::string err;
        engine = mathset::Engine::create(config, &err);
        if (engine)
            renderer = std::make_shared<mathset::qt::Renderer>(engine->fonts());
    }

    bool ready() const { return engine != nullptr && renderer != nullptr; }
};

/// Initialised lazily on first formula so opening documents without math pays zero startup cost.
MathState &state()
{
    static MathState instance;
    return instance;
}

void recolorList(mathset::DisplayList &list, const mathset::Color &c)
{
    for (mathset::DisplayItem &item : list.items) {
        if (item.inheritsColor)
            item.color = c;
    }
}

class OtFormula final : public Formula
{
public:
    OtFormula(std::shared_ptr<const mathset::Formula> formula, std::shared_ptr<mathset::qt::Renderer> renderer,
              std::shared_ptr<const mathset::FontSet> fonts, qreal pixelSize, const QColor &color)
        : m_formula(std::move(formula))
        , m_renderer(std::move(renderer))
        , m_fonts(std::move(fonts))
        , m_pixelSize(pixelSize)
        , m_color(color)
        , m_tagAscent(m_formula->list.height)
        , m_tagDescent(m_formula->list.depth)
    {
        for (const mathset::PlacedTag &tag : m_formula->tags) {
            m_maxTagWidth = std::max(m_maxTagWidth, tag.box.width);
            m_tagAscent = std::max(m_tagAscent, tag.box.height - tag.baseline);
            m_tagDescent = std::max(m_tagDescent, tag.box.depth + tag.baseline);
        }
        for (const mathset::Diagnostic &diag : m_formula->diagnostics) {
            if (diag.severity == mathset::Diagnostic::Severity::Fatal) {
                m_hasFatal = true;
                break;
            }
        }
    }

    qreal width() const override { return m_formula->list.width * m_pixelSize; }
    qreal ascent() const override { return m_formula->list.height * m_pixelSize; }
    qreal descent() const override { return m_formula->list.depth * m_pixelSize; }
    bool hasErrors() const override { return m_formula->hasErrors(); }
    bool hasFatalError() const override { return m_hasFatal; }
    bool hasTags() const override { return !m_formula->tags.empty(); }
    int equationsUsed() const override { return m_formula->equationsUsed; }
    qreal maxTagWidth() const override { return m_maxTagWidth * m_pixelSize; }
    qreal tagAscent() const override { return m_tagAscent * m_pixelSize; }
    qreal tagDescent() const override { return m_tagDescent * m_pixelSize; }

    void draw(QPainter *painter, const QPointF &origin, qreal scale) const override
    {
        draw(painter, origin, m_pixelSize * scale, m_color, -1, QColor());
    }

    void draw(QPainter *painter, const QPointF &origin, qreal pxPerEm, const QColor &color, qreal tagRight,
              const QColor &errorColor) const override
    {
        if (!painter || pxPerEm <= 0)
            return;
        m_renderer->drawFormula(*painter, *m_formula, origin, pxPerEm, color, tagRight, errorColor);
    }

    QString toSvg(qreal pxPerEm, const QColor &color, qreal padding, bool drawTags,
                  const QColor &errorColor) const override
    {
        mathset::SvgOptions opt;
        opt.pixelsPerEm = pxPerEm;
        opt.padding = padding;
        opt.drawTags = drawTags;
        if (errorColor.isValid()) {
            opt.errorColor = mathset::Color{
                static_cast<uint8_t>(errorColor.red()),
                static_cast<uint8_t>(errorColor.green()),
                static_cast<uint8_t>(errorColor.blue()),
                static_cast<uint8_t>(errorColor.alpha()),
            };
        }
        const mathset::Color target{
            static_cast<uint8_t>(color.red()),
            static_cast<uint8_t>(color.green()),
            static_cast<uint8_t>(color.blue()),
            static_cast<uint8_t>(color.alpha()),
        };
        // mathset::toSvg reads DisplayItem::color directly rather than taking a
        // paint-time colour, so substitute the requested colour on items that
        // inherit the default text colour without re-typesetting.
        if (target.r == 0 && target.g == 0 && target.b == 0 && target.a == 255)
            return QString::fromStdString(mathset::toSvg(*m_fonts, *m_formula, opt));

        mathset::Formula colored = *m_formula;
        recolorList(colored.list, target);
        for (mathset::PlacedTag &tag : colored.tags)
            recolorList(tag.box, target);
        return QString::fromStdString(mathset::toSvg(*m_fonts, colored, opt));
    }

private:
    std::shared_ptr<const mathset::Formula> m_formula;
    std::shared_ptr<mathset::qt::Renderer> m_renderer;
    std::shared_ptr<const mathset::FontSet> m_fonts;
    qreal m_pixelSize = 1.0;
    QColor m_color;
    double m_maxTagWidth = 0.0;
    double m_tagAscent = 0.0;
    double m_tagDescent = 0.0;
    bool m_hasFatal = false;
};

bool isSaneExtent(const mathset::Formula &f)
{
    const double w = f.list.width;
    const double h = f.list.height;
    const double d = f.list.depth;
    if (!std::isfinite(w) || !std::isfinite(h) || !std::isfinite(d))
        return false;
    if (w < 0 || h < 0 || d < 0 || w > MaxExtentEm || (h + d) > MaxExtentEm)
        return false;
    for (const mathset::PlacedTag &t : f.tags) {
        if (!std::isfinite(t.box.width) || !std::isfinite(t.box.height) || !std::isfinite(t.box.depth)
            || !std::isfinite(t.baseline))
            return false;
        if (t.box.width > MaxExtentEm || (t.box.height + t.box.depth) > MaxExtentEm)
            return false;
    }
    return true;
}

bool mayDefineMacros(const QString &latex)
{
    return latex.contains(QLatin1String("\\def")) || latex.contains(QLatin1String("\\newcommand"))
        || latex.contains(QLatin1String("\\renewcommand")) || latex.contains(QLatin1String("\\newenvironment"))
        || latex.contains(QLatin1String("\\let")) || latex.contains(QLatin1String("\\gdef"))
        || latex.contains(QLatin1String("\\edef")) || latex.contains(QLatin1String("\\xdef"));
}

bool mayHaveNumberedEnv(const QString &latex)
{
    if (!latex.contains(QLatin1String("\\begin")))
        return false;
    return latex.contains(QLatin1String("equation")) || latex.contains(QLatin1String("align"))
        || latex.contains(QLatin1String("gather")) || latex.contains(QLatin1String("multline"))
        || latex.contains(QLatin1String("eqnarray"));
}

bool mayReferenceLabels(const QString &latex)
{
    return latex.contains(QLatin1String("\\ref")) || latex.contains(QLatin1String("\\eqref")) || mayDefineMacros(latex);
}

/// `multline` / `multlined` are the only constructs whose line width is the
/// caller's measure. The engine cache key includes `displayWidth` for every
/// formula, so a width is passed only for those, snapped down to 0.5em: a
/// resize inside that bucket must not miss, and every other formula keeps
/// one entry however the window moves.
double multlineDisplayWidth(const QString &source, bool display, double requestedEm)
{
    if (!display || !(requestedEm > 0.0) || !std::isfinite(requestedEm))
        return 0.0;
    if (!source.contains(QLatin1String("multline")))
        return 0.0;
    constexpr double bucket = 0.5;
    const double snapped = std::floor(requestedEm / bucket + 1e-6) * bucket;
    return snapped > 0.0 ? snapped : 0.0;
}

} // namespace

namespace math {

bool available()
{
    return state().ready();
}

bool isComplete(const QString &latex)
{
    return mathset::isComplete(latex.toStdString());
}

quint64 nextLabelContext()
{
    static std::atomic<quint64> counter{1};
    return counter.fetch_add(1, std::memory_order_relaxed);
}

MathBlockScan scanDisplayBlock(const QString &latex)
{
    MathBlockScan out;
    const QString source = latex.trimmed();
    if (source.isEmpty())
        return out;
    const bool hasLabel = source.contains(QLatin1String("\\label"));
    if (!hasLabel && !mayHaveNumberedEnv(source) && !mayDefineMacros(source))
        return out;

    const std::string utf8 = source.toStdString();
    mathset::ParseOptions opt;
    opt.display = true;
    opt.equationNumber = 1;
    const mathset::ParseResult r1 = mathset::parse(utf8, opt);
    out.equationsUsed = r1.equationsUsed;
    if (r1.labels.empty())
        return out;

    mathset::ParseResult r0;
    const bool checkExplicit = r1.equationsUsed > 0;
    if (checkExplicit) {
        opt.equationNumber = 0;
        r0 = mathset::parse(utf8, opt);
    }

    for (std::size_t i = 0; i < r1.labels.size(); ++i) {
        const mathset::LabelInfo &l1 = r1.labels[i];
        if (l1.name.empty() || l1.tag.empty())
            continue;
        MathBlockLabel entry;
        entry.name = QString::fromStdString(l1.name);
        bool explicitTag = !checkExplicit;
        if (checkExplicit && i < r0.labels.size() && r0.labels[i].name == l1.name && !r0.labels[i].tag.empty())
            explicitTag = true;
        if (explicitTag) {
            entry.explicitTag = QString::fromStdString(l1.tag);
        } else {
            bool ok = false;
            const int n = QString::fromStdString(l1.tag).toInt(&ok);
            if (ok && n >= 1)
                entry.autoOffset = n - 1;
            else
                entry.explicitTag = QString::fromStdString(l1.tag);
        }
        out.labels.append(std::move(entry));
    }
    return out;
}

std::shared_ptr<const Formula> typeset(const QString &latex, bool display, qreal pixelSize, const QColor &color,
                                       const MathTypesetOptions &options)
{
    const QString source = latex.trimmed();
    if (source.isEmpty())
        return nullptr;
    MathState &s = state();
    if (!s.ready())
        return nullptr;

    // Layout is size- and colour-independent: keep TypesetOptions colours at
    // their defaults so zooming or switching themes never misses the cache.
    mathset::TypesetOptions opt;
    opt.display = display;
    opt.displayWidth = multlineDisplayWidth(source, display, options.displayWidthEm);
    opt.equationNumber = options.equationNumber > 0 ? options.equationNumber : 0;
    quint64 context = 0;
    if (options.labels && !options.labels->isEmpty() && mayReferenceLabels(source)) {
        const MathLabels *labels = options.labels;
        opt.resolveLabel = [labels](std::string_view name) -> std::optional<std::string> {
            const auto it = labels->constFind(QString::fromUtf8(name.data(), qsizetype(name.size())));
            if (it == labels->constEnd())
                return std::nullopt;
            return it->toStdString();
        };
        context = options.labelContext;
    }
    std::shared_ptr<const mathset::Formula> f = s.engine->typeset(source.toStdString(), opt, context);
    if (!f || !isSaneExtent(*f))
        return nullptr;
    if (f->list.width <= 0 && (f->list.height + f->list.depth) <= 0 && f->list.items.empty() && f->tags.empty())
        return nullptr;

    return std::make_shared<OtFormula>(std::move(f), s.renderer, s.engine->fonts(), pixelSize, color);
}

std::shared_ptr<const Formula> typesetEm(const QString &latex, bool display, const MathTypesetOptions &options)
{
    return typeset(latex, display, 1.0, Qt::black, options);
}

std::size_t cacheSize()
{
    MathState &s = state();
    return s.ready() ? s.engine->cacheSize() : 0;
}

void clearCache()
{
    MathState &s = state();
    if (s.ready())
        s.engine->clearCache();
}

} // namespace math

} // namespace ot
