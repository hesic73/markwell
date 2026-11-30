#include "MathRenderer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPainter>

#include <otmath/engine.h>
#include <otmath/qt/renderer.h>
#include <otmath/svg.h>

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
        qEnvironmentVariable("OT_MATH_FONTS"),
        qEnvironmentVariable("OTMATH_MATH_FONT"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/../share/open-typora/fonts"),
        QStringLiteral(OT_MATH_SOURCE_FONTS),
    };
    for (const QString &candidate : candidates) {
        const QString found = pickFrom(candidate);
        if (!found.isEmpty())
            return found;
    }
    return {};
}

struct MathState {
    std::shared_ptr<otmath::Engine> engine;
    std::shared_ptr<otmath::qt::Renderer> renderer;

    MathState()
    {
        const QString fontPath = resolveMathFont();
        if (fontPath.isEmpty())
            return;
        otmath::Engine::Config config;
        config.fonts.mathFont = fontPath.toStdString();
        config.cacheEntries = CacheEntries;
        std::string err;
        engine = otmath::Engine::create(config, &err);
        if (engine)
            renderer = std::make_shared<otmath::qt::Renderer>(engine->fonts());
    }

    bool ready() const { return engine != nullptr && renderer != nullptr; }
};

/// Initialised lazily on first formula so opening documents without math pays zero startup cost.
MathState &state()
{
    static MathState instance;
    return instance;
}

void recolorList(otmath::DisplayList &list, const otmath::Color &c)
{
    for (otmath::DisplayItem &item : list.items) {
        if (item.inheritsColor)
            item.color = c;
    }
}

class OtFormula final : public Formula
{
public:
    OtFormula(std::shared_ptr<const otmath::Formula> formula, std::shared_ptr<otmath::qt::Renderer> renderer,
              std::shared_ptr<const otmath::FontSet> fonts, qreal pixelSize, const QColor &color)
        : m_formula(std::move(formula))
        , m_renderer(std::move(renderer))
        , m_fonts(std::move(fonts))
        , m_pixelSize(pixelSize)
        , m_color(color)
        , m_tagAscent(m_formula->list.height)
        , m_tagDescent(m_formula->list.depth)
    {
        for (const otmath::PlacedTag &tag : m_formula->tags) {
            m_maxTagWidth = std::max(m_maxTagWidth, tag.box.width);
            m_tagAscent = std::max(m_tagAscent, tag.box.height - tag.baseline);
            m_tagDescent = std::max(m_tagDescent, tag.box.depth + tag.baseline);
        }
        for (const otmath::Diagnostic &diag : m_formula->diagnostics) {
            if (diag.severity == otmath::Diagnostic::Severity::Fatal) {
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
        otmath::SvgOptions opt;
        opt.pixelsPerEm = pxPerEm;
        opt.padding = padding;
        opt.drawTags = drawTags;
        if (errorColor.isValid()) {
            opt.errorColor = otmath::Color{
                static_cast<uint8_t>(errorColor.red()),
                static_cast<uint8_t>(errorColor.green()),
                static_cast<uint8_t>(errorColor.blue()),
                static_cast<uint8_t>(errorColor.alpha()),
            };
        }
        const otmath::Color target{
            static_cast<uint8_t>(color.red()),
            static_cast<uint8_t>(color.green()),
            static_cast<uint8_t>(color.blue()),
            static_cast<uint8_t>(color.alpha()),
        };
        // otmath::toSvg reads DisplayItem::color directly rather than taking a
        // paint-time colour, so substitute the requested colour on items that
        // inherit the default text colour without re-typesetting.
        if (target.r == 0 && target.g == 0 && target.b == 0 && target.a == 255)
            return QString::fromStdString(otmath::toSvg(*m_fonts, *m_formula, opt));

        otmath::Formula colored = *m_formula;
        recolorList(colored.list, target);
        for (otmath::PlacedTag &tag : colored.tags)
            recolorList(tag.box, target);
        return QString::fromStdString(otmath::toSvg(*m_fonts, colored, opt));
    }

private:
    std::shared_ptr<const otmath::Formula> m_formula;
    std::shared_ptr<otmath::qt::Renderer> m_renderer;
    std::shared_ptr<const otmath::FontSet> m_fonts;
    qreal m_pixelSize = 1.0;
    QColor m_color;
    double m_maxTagWidth = 0.0;
    double m_tagAscent = 0.0;
    double m_tagDescent = 0.0;
    bool m_hasFatal = false;
};

bool isSaneExtent(const otmath::Formula &f)
{
    const double w = f.list.width;
    const double h = f.list.height;
    const double d = f.list.depth;
    if (!std::isfinite(w) || !std::isfinite(h) || !std::isfinite(d))
        return false;
    if (w < 0 || h < 0 || d < 0 || w > MaxExtentEm || (h + d) > MaxExtentEm)
        return false;
    for (const otmath::PlacedTag &t : f.tags) {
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

} // namespace

namespace math {

bool available()
{
    return state().ready();
}

bool isComplete(const QString &latex)
{
    return otmath::isComplete(latex.toStdString());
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
    otmath::ParseOptions opt;
    opt.display = true;
    opt.equationNumber = 1;
    const otmath::ParseResult r1 = otmath::parse(utf8, opt);
    out.equationsUsed = r1.equationsUsed;
    if (r1.labels.empty())
        return out;

    otmath::ParseResult r0;
    const bool checkExplicit = r1.equationsUsed > 0;
    if (checkExplicit) {
        opt.equationNumber = 0;
        r0 = otmath::parse(utf8, opt);
    }

    for (std::size_t i = 0; i < r1.labels.size(); ++i) {
        const otmath::LabelInfo &l1 = r1.labels[i];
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
    otmath::TypesetOptions opt;
    opt.display = display;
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
    std::shared_ptr<const otmath::Formula> f = s.engine->typeset(source.toStdString(), opt, context);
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
