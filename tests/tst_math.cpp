#include "BlockRenderer.h"
#include "Document.h"
#include "EditorTheme.h"
#include "Exporter.h"
#include "MarkdownEditor.h"
#include "MathRenderer.h"

#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

using namespace ot;

namespace {

bool hasInkInRect(const QImage &img, const QRect &rect, QRgb bg = qRgb(255, 255, 255))
{
    const QRect clamped = rect.intersected(img.rect());
    for (int y = clamped.top(); y <= clamped.bottom(); ++y) {
        for (int x = clamped.left(); x <= clamped.right(); ++x) {
            if (img.pixel(x, y) != bg)
                return true;
        }
    }
    return false;
}

bool hasRedPixel(const QImage &img)
{
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c.red() > 150 && c.green() < 60 && c.blue() < 60)
                return true;
        }
    }
    return false;
}

} // namespace

class TestMath : public QObject
{
    Q_OBJECT

private slots:
    void availableAndBasicMetrics()
    {
        QVERIFY(math::available());
        const auto inlineF = math::typeset(QStringLiteral("\\sum_{i=1}^n i"), false, 16, Qt::black);
        const auto displayF = math::typeset(QStringLiteral("\\sum_{i=1}^n i"), true, 16, Qt::black);
        QVERIFY(inlineF);
        QVERIFY(displayF);
        QVERIFY(!inlineF->hasErrors());
        QVERIFY(!displayF->hasErrors());
        QVERIFY(inlineF->width() > 0);
        QVERIFY(inlineF->ascent() > 0);
        // Display style puts limits above/below the sum, making it taller than inline style.
        QVERIFY(displayF->ascent() + displayF->descent() > inlineF->ascent() + inlineF->descent());
        // Empty / whitespace input produces nothing.
        QVERIFY(!math::typeset(QString(), true, 16, Qt::black));
        QVERIFY(!math::typeset(QStringLiteral("   \n\t  "), false, 16, Qt::black));
    }

    void sizeAndColorIndependentCaching()
    {
        math::clearCache();
        QCOMPARE(math::cacheSize(), std::size_t(0));

        const QString src = QStringLiteral("x^2 + y^2 = z^2");
        const auto f16 = math::typeset(src, false, 16.0, Qt::black);
        QVERIFY(f16);
        QCOMPARE(math::cacheSize(), std::size_t(1));

        // Different sizes and colours must reuse the single cached layout entry.
        const auto f24 = math::typeset(src, false, 24.0, Qt::blue);
        const auto f32 = math::typeset(src, false, 32.0, Qt::white);
        QVERIFY(f24 && f32);
        QCOMPARE(math::cacheSize(), std::size_t(1));

        // Metrics scale linearly with pixelSize.
        QVERIFY(std::abs(f24->width() / f16->width() - 1.5) < 1e-6);
        QVERIFY(std::abs(f32->width() / f16->width() - 2.0) < 1e-6);
        QVERIFY(std::abs(f24->ascent() / f16->ascent() - 1.5) < 1e-6);

        // Display mode is a separate cache entry.
        const auto fDisp = math::typeset(src, true, 16.0, Qt::black);
        QVERIFY(fDisp);
        QCOMPARE(math::cacheSize(), std::size_t(2));

        // Painting in blue actually draws blue pixels (colour applied at draw time).
        QImage img(200, 60, QImage::Format_RGB32);
        img.fill(Qt::white);
        {
            QPainter p(&img);
            f24->draw(&p, QPointF(10, 40), 1.0);
        }
        bool foundBlue = false;
        for (int y = 0; y < img.height() && !foundBlue; ++y) {
            for (int x = 0; x < img.width(); ++x) {
                const QColor c = img.pixelColor(x, y);
                if (c.blue() > 180 && c.red() < 60 && c.green() < 60) {
                    foundBlue = true;
                    break;
                }
            }
        }
        QVERIFY(foundBlue);
    }

    void isCompleteAndLivePreview()
    {
        QVERIFY(math::isComplete(QStringLiteral("x^2 + 1")));
        QVERIFY(math::isComplete(QStringLiteral("\\frac{a}{b}")));
        QVERIFY(!math::isComplete(QStringLiteral("\\frac{a}{b")));
        QVERIFY(!math::isComplete(QStringLiteral("x^")));
        QVERIFY(!math::isComplete(QStringLiteral("\\left( x")));
        QVERIFY(!math::isComplete(QStringLiteral("\\begin{align} a &= b")));

        // Partial input renders with placeholders and sets hasErrors().
        const auto partial = math::typeset(QStringLiteral("\\frac{a}"), true, 20, Qt::black);
        QVERIFY(partial);
        QVERIFY(partial->hasErrors());
        QVERIFY(partial->width() > 0);

        // Math card: valid formula shows tick; partial/error formula still previews but without tick.
        const EditorTheme theme = EditorTheme::github();
        RenderContext ctx;
        ctx.theme = &theme;
        ctx.width = 600;
        ctx.caret = 4;

        Block validBlock;
        validBlock.kind = BlockKind::MathBlock;
        validBlock.text = QStringLiteral("$$\n\\frac{a}{b}\n$$");
        const auto rValid = renderBlock(validBlock, ctx);
        bool validTick = false;
        for (const Decoration &d : rValid->decorations) {
            if (d.type == Decoration::Label)
                validTick = d.checked;
        }
        QVERIFY(validTick);

        Block partialBlock;
        partialBlock.kind = BlockKind::MathBlock;
        partialBlock.text = QStringLiteral("$$\n\\frac{a}\n$$");
        const auto rPartial = renderBlock(partialBlock, ctx);
        bool partialTick = true;
        for (const Decoration &d : rPartial->decorations) {
            if (d.type == Decoration::Label)
                partialTick = d.checked;
        }
        QVERIFY(!partialTick);
        // Still shows a rendered preview object (not "(cannot typeset this formula)").
        QVERIFY(!rPartial->doc->toPlainText().contains(QLatin1String("cannot typeset")));
    }

    void taggedDisplayEquationsRightAligned()
    {
        const auto f = math::typeset(QStringLiteral("E = mc^2 \\tag{1}"), true, 20, Qt::black);
        QVERIFY(f);
        QVERIFY(!f->hasErrors());
        QVERIFY(f->hasTags());
        QVERIFY(f->maxTagWidth() > 0);

        // Render a tagged display math block in a 600px column and verify ink at both center and right edge.
        const EditorTheme theme = EditorTheme::github();
        RenderContext ctx;
        ctx.theme = &theme;
        ctx.width = 600;
        Block block;
        block.kind = BlockKind::MathBlock;
        block.text = QStringLiteral("$$\nE = mc^2 \\tag{1}\n$$");
        const auto rendered = renderBlock(block, ctx);
        QVERIFY(rendered->height > 10);

        QImage img(600, qCeil(rendered->height) + 10, QImage::Format_RGB32);
        img.fill(Qt::white);
        {
            QPainter p(&img);
            MarkdownEditor::paintRendered(p, *rendered, theme, img.rect(), 1.0);
        }
        // Formula centred around x = 300.
        QVERIFY(hasInkInRect(img, QRect(220, 0, 160, img.height())));
        // Tag "(1)" flush at the right edge of the 600px column.
        QVERIFY(hasInkInRect(img, QRect(540, 0, 60, img.height())));
        // Clean gap between centred formula and right-aligned tag.
        QVERIFY(!hasInkInRect(img, QRect(440, 0, 60, img.height())));

        // Multi-row align with per-row tags.
        const auto multi = math::typeset(
            QStringLiteral("\\begin{align} a &= b + c \\tag{2a} \\\\ d &= e + f \\tag{2b} \\end{align}"), true, 20,
            Qt::black);
        QVERIFY(multi);
        QVERIFY(!multi->hasErrors());
        QVERIFY(multi->hasTags());
    }

    void errorRenderingAndAdversarialInputs()
    {
        // Unknown command renders red error text and never crashes.
        const auto err = math::typeset(QStringLiteral("x + \\nonexistentcommand"), true, 20, Qt::black);
        QVERIFY(err);
        QVERIFY(err->hasErrors());
        QVERIFY(!err->hasFatalError());
        QImage img(300, 60, QImage::Format_RGB32);
        img.fill(Qt::white);
        {
            QPainter p(&img);
            err->draw(&p, QPointF(5, 40), 1.0);
        }
        QVERIFY(hasRedPixel(img));

        // Adversarial formulas that trip engine limits must report errors and stay bounded.
        const QStringList limitBombs = {
            QStringLiteral("\\def\\a{\\a\\a}\\a"),
            QStringLiteral("\\def\\a{\\b\\b}\\def\\b{\\c\\c}\\def\\c{\\d\\d}\\def\\d{\\e\\e}"
                           "\\def\\e{\\f\\f}\\def\\f{\\g\\g}\\def\\g{\\h\\h}\\def\\h{\\i\\i}"
                           "\\def\\i{\\j\\j}\\def\\j{\\k\\k}\\def\\k{\\l\\l}\\def\\l{\\m\\m}"
                           "\\def\\m{\\n\\n}\\def\\n{\\o\\o}\\def\\o{xx}\\a"),
            QStringLiteral("\\newcommand{\\a}[1]{\\a{#1}\\a{#1}}\\a{x}"),
            QString(300, QLatin1Char('{')) + QLatin1Char('x') + QString(300, QLatin1Char('}')),
            QString(70000, QLatin1Char('x')),
            QStringLiteral("\\begin{array}{*{10000}{c}} a \\end{array}"),
        };
        // Huge explicit dimensions must either be clamped by ot-math or rejected by MaxExtentEm.
        const QStringList hugeDimens = {
            QStringLiteral("\\rule{100000pt}{100000pt}"),
            QStringLiteral("\\hspace{100000cm}x"),
        };
        QElapsedTimer timer;
        timer.start();
        for (const QString &src : limitBombs) {
            const auto f = math::typeset(src, true, 16, Qt::black);
            if (f) {
                QVERIFY(std::isfinite(f->width()));
                QVERIFY(std::isfinite(f->ascent()));
                QVERIFY(std::isfinite(f->descent()));
                QVERIFY(f->width() < 20000);
                QVERIFY(f->ascent() + f->descent() < 20000);
                QVERIFY2(f->hasErrors(), qPrintable(QStringLiteral("Expected error for: %1").arg(src.left(60))));
            }
        }
        for (const QString &src : hugeDimens) {
            const auto f = math::typeset(src, true, 16, Qt::black);
            if (f) {
                QVERIFY(std::isfinite(f->width()));
                QVERIFY(std::isfinite(f->ascent()));
                QVERIFY(std::isfinite(f->descent()));
                QVERIFY(f->width() < 20000);
                QVERIFY(f->ascent() + f->descent() < 20000);
            }
        }
        QVERIFY2(timer.elapsed() < 5000, qPrintable(QStringLiteral("Adversarial suite took %1 ms").arg(timer.elapsed())));
    }

    void htmlSvgExportAndPdfPrint()
    {
        const QString md = QStringLiteral("Inline $a^2 + b^2 = c^2$ and $E = mc^2$.\n\n"
                                          "$$\n\\int_0^1 x^2\\,dx = \\frac{1}{3} \\tag{1}\n$$\n\n"
                                          "$$\n\\def\\a{\\a\\a}\\a\n$$\n");
        const QList<Block> blocks = blocksFromMarkdown(md);
        const EditorTheme dark = EditorTheme::byName(QStringLiteral("Night"));
        const QString html = exportToHtml(blocks, dark, QStringLiteral("Math Test"), QString());

        // Must emit inline SVGs with unique per-formula glyph IDs.
        QVERIFY(html.contains(QLatin1String("<svg style=\"vertical-align:-")));
        QVERIFY(html.contains(QLatin1String("<svg style=\"display:block;margin:0 auto;\"")));
        QVERIFY(html.contains(QLatin1String("id=\"otm1_g")));
        QVERIFY(html.contains(QLatin1String("id=\"otm2_g")));
        QVERIFY(html.contains(QLatin1String("id=\"otm3_g")));
        // Dark theme text colour applied to SVG paths (not hardcoded black).
        QVERIFY(html.contains(QStringLiteral("fill=\"%1\"").arg(dark.text.name())));
        // Fatal macro bomb falls back to math-error code block.
        QVERIFY(html.contains(QLatin1String("<code class=\"math-error\">")));

        // Verify no duplicate id="..." attributes across all SVGs.
        QRegularExpression idRe(QStringLiteral("id=\"([^\"]+)\""));
        QSet<QString> ids;
        auto it = idRe.globalMatch(html);
        while (it.hasNext()) {
            const QString id = it.next().captured(1);
            QVERIFY2(!ids.contains(id), qPrintable(QStringLiteral("Duplicate SVG id: %1").arg(id)));
            ids.insert(id);
        }
        QVERIFY(!ids.isEmpty());

        // PDF printing with math + tags produces a valid non-empty PDF.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pdfPath = dir.filePath(QStringLiteral("math.pdf"));
        MarkdownEditor editor;
        editor.setMarkdown(QStringLiteral("Text $E=mc^2$ end.\n\n$$\n\\sum_{k=1}^n k \\tag{1}\n$$\n"));
        QPdfWriter writer(pdfPath);
        writer.setPageSize(QPageSize(QPageSize::A4));
        QVERIFY(printDocument(&editor, &writer, EditorTheme::github(), PrintOptions{}));
        QFile pdfFile(pdfPath);
        QVERIFY(pdfFile.open(QIODevice::ReadOnly));
        const QByteArray bytes = pdfFile.readAll();
        QVERIFY(bytes.startsWith("%PDF-"));
        QVERIFY(bytes.size() > 1000);
    }

    void cjkInMathText()
    {
        const auto f = math::typeset(QStringLiteral("\\text{速度} = \\frac{\\text{距离}}{\\text{时间}}"), true, 20, Qt::black);
        QVERIFY(f);
        QVERIFY(!f->hasErrors());
        QVERIFY(f->width() > 20);
        QImage img(300, 80, QImage::Format_RGB32);
        img.fill(Qt::white);
        {
            QPainter p(&img);
            f->draw(&p, QPointF(10, 50), 1.0);
        }
        QVERIFY(hasInkInRect(img, img.rect()));
    }
};

QTEST_MAIN(TestMath)
#include "tst_math.moc"
