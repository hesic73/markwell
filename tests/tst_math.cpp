#include "BlockRenderer.h"
#include "Document.h"
#include "EditorTheme.h"
#include "Exporter.h"
#include "MarkdownEditor.h"
#include "MathRenderer.h"
#include "Settings.h"

#include <QApplication>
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
        // Huge explicit dimensions must either be clamped by mathset or rejected by MaxExtentEm.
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

    void autoNumberingOffByDefault()
    {
        // Matches Typora: Preferences > Markdown > Math > Auto numbering is off by default,
        // and the preference is marked implemented so the UI enables it.
        const Settings::Definition *def = Settings::definition(pref::MathNumbering);
        QVERIFY(def != nullptr);
        QVERIFY(def->implemented);
        QCOMPARE(def->fallback.toBool(), false);

        MarkdownEditor editor;
        editor.resize(700, 400);
        editor.show();
        QVERIFY(!editor.autoNumberMath());

        editor.setMarkdown(QStringLiteral("Intro.\n\n$$\n\\begin{equation}\nE = mc^2 \\label{eq:e}\n\\end{equation}\n$$\n"));
        editor.setCaret({0, 0});
        QApplication::processEvents();
        QCOMPARE(editor.mathNumberForBlock(1), 0);
        QVERIFY(editor.mathLabels().isEmpty());

        const QImage offImg = editor.viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
        // No right-aligned tag when numbering is off.
        QVERIFY(!hasInkInRect(offImg, QRect(offImg.width() - 90, 0, 85, offImg.height())));

        editor.setAutoNumberMath(true);
        QApplication::processEvents();
        QCOMPARE(editor.mathNumberForBlock(1), 1);
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:e")), QStringLiteral("1"));

        const QImage onImg = editor.viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
        QVERIFY(onImg != offImg);
        // Right-aligned "(1)" tag appears near the right edge of the column.
        QVERIFY(hasInkInRect(onImg, QRect(onImg.width() - 90, 0, 85, onImg.height())));
    }

    void numberingOrderAndEnvironments()
    {
        const QString md = QStringLiteral(
            "$$\na + b\n$$\n\n"
            "$$\n\\begin{equation}\nE = mc^2 \\label{eq:einstein}\n\\end{equation}\n$$\n\n"
            "$$\n\\begin{equation*}\nx = 0\n\\end{equation*}\n$$\n\n"
            "$$\n\\begin{align}\na &= b \\label{eq:a} \\\\\nc &= d \\notag \\\\\ne &= f \\tag{*} \\label{eq:star} \\\\\ng &= h \\label{eq:g}\n\\end{align}\n$$\n\n"
            "$$\n\\begin{gather}\np = q \\\\\nr = s \\label{eq:s}\n\\end{gather}\n$$\n\n"
            "$$\n\\begin{multline}\nx + y \\\\\n+ z = 0 \\label{eq:ml}\n\\end{multline}\n$$\n");

        MarkdownEditor editor;
        editor.setAutoNumberMath(true);
        editor.setMarkdown(md);
        QCOMPARE(editor.blocks().size(), 6);
        // Block 0: bare display math (no numbered environment).
        QCOMPARE(editor.mathNumberForBlock(0), 0);
        // Block 1: equation -> 1.
        QCOMPARE(editor.mathNumberForBlock(1), 1);
        // Block 2: equation* -> unnumbered.
        QCOMPARE(editor.mathNumberForBlock(2), 0);
        // Block 3: align with 4 rows, one \notag and one explicit \tag{*} -> consumes 2 numbers (2, 3).
        QCOMPARE(editor.mathNumberForBlock(3), 2);
        // Block 4: gather with 2 rows -> consumes 2 numbers (4, 5).
        QCOMPARE(editor.mathNumberForBlock(4), 4);
        // Block 5: multline -> consumes 1 number (6).
        QCOMPARE(editor.mathNumberForBlock(5), 6);

        const MathLabels &labels = editor.mathLabels();
        QCOMPARE(labels.value(QStringLiteral("eq:einstein")), QStringLiteral("1"));
        QCOMPARE(labels.value(QStringLiteral("eq:a")), QStringLiteral("2"));
        QCOMPARE(labels.value(QStringLiteral("eq:star")), QStringLiteral("*"));
        QCOMPARE(labels.value(QStringLiteral("eq:g")), QStringLiteral("3"));
        QCOMPARE(labels.value(QStringLiteral("eq:s")), QStringLiteral("5"));
        QCOMPARE(labels.value(QStringLiteral("eq:ml")), QStringLiteral("6"));
    }

    void incrementalRenumberingOnInsertAndDelete()
    {
        const QString md = QStringLiteral(
            "Intro paragraph.\n\n"
            "$$\n\\begin{equation}\nx = 1 \\label{eq:first}\n\\end{equation}\n$$\n\n"
            "$$\n\\begin{align}\ny &= 2 \\label{eq:y1} \\\\\nz &= 3 \\label{eq:y2}\n\\end{align}\n$$\n\n"
            "See $\\eqref{eq:first}$ and $\\eqref{eq:y2}$.\n");

        MarkdownEditor editor;
        editor.resize(700, 600);
        editor.show();
        editor.setAutoNumberMath(true);
        editor.setMarkdown(md);
        // Put caret at end of intro so none of the math blocks are in edit mode.
        editor.setCaret({0, 0});
        QApplication::processEvents();

        QCOMPARE(editor.mathNumberForBlock(1), 1);
        QCOMPARE(editor.mathNumberForBlock(2), 2);
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:first")), QStringLiteral("1"));
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:y2")), QStringLiteral("3"));
        const QImage initialImg = editor.viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);

        // Insert a new numbered display block at the top (after intro).
        editor.setCaret({0, int(editor.blocks()[0].text.size())});
        editor.insertMarkdown(QStringLiteral("\n\n$$\n\\begin{equation}\nw = 0 \\label{eq:zero}\n\\end{equation}\n$$"));
        editor.setCaret({0, 0});
        QApplication::processEvents();

        QCOMPARE(editor.mathNumberForBlock(1), 1); // newly inserted w = 0
        QCOMPARE(editor.mathNumberForBlock(2), 2); // shifted from 1
        QCOMPARE(editor.mathNumberForBlock(3), 3); // shifted from 2
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:zero")), QStringLiteral("1"));
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:first")), QStringLiteral("2"));
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:y1")), QStringLiteral("3"));
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:y2")), QStringLiteral("4"));
        const QImage afterInsertImg = editor.viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
        QVERIFY(afterInsertImg != initialImg);

        // Delete the inserted display block above: downstream blocks must renumber back.
        editor.setCaret({1, 0});
        editor.deleteBlock();
        editor.setCaret({0, 0});
        QApplication::processEvents();

        QCOMPARE(editor.mathNumberForBlock(1), 1);
        QCOMPARE(editor.mathNumberForBlock(2), 2);
        QVERIFY(!editor.mathLabels().contains(QStringLiteral("eq:zero")));
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:first")), QStringLiteral("1"));
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:y2")), QStringLiteral("3"));
        const QImage afterDeleteImg = editor.viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(afterDeleteImg, initialImg);

        // Virtualized large document: inserting a numbered equation at the top updates
        // far-below blocks that have not been laid out yet.
        QString large = QStringLiteral("Top.\n\n");
        for (int i = 0; i < 120; ++i)
            large += QStringLiteral("Paragraph %1.\n\n$$\n\\begin{equation}\nx_{%1} = %1 \\label{eq:v%1}\n\\end{equation}\n$$\n\n").arg(i);
        editor.setMarkdown(large);
        const int lastEqBlock = int(editor.blocks().size()) - 1;
        QCOMPARE(editor.mathNumberForBlock(lastEqBlock), 120);
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:v119")), QStringLiteral("120"));

        editor.setCaret({0, 4});
        editor.insertMarkdown(QStringLiteral("\n\n$$\n\\begin{equation}\n\\text{new}\n\\end{equation}\n$$"));
        QCOMPARE(editor.mathNumberForBlock(int(editor.blocks().size()) - 1), 121);
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:v119")), QStringLiteral("121"));
    }

    void eqrefResolutionAndExports()
    {
        // Direct formula-level check: resolved \eqref renders differently from unresolved (???)
        // and matches the exact tag text.
        MathLabels labels;
        labels.insert(QStringLiteral("eq:euler"), QStringLiteral("42"));
        MathTypesetOptions resolvedOpt;
        resolvedOpt.labels = &labels;
        resolvedOpt.labelContext = math::nextLabelContext();

        const auto unresolved = math::typesetEm(QStringLiteral("\\eqref{eq:euler}"), false);
        const auto resolved = math::typesetEm(QStringLiteral("\\eqref{eq:euler}"), false, resolvedOpt);
        const auto literal = math::typesetEm(QStringLiteral("\\text{(42)}"), false);
        QVERIFY(unresolved && resolved && literal);
        QVERIFY(unresolved->toSvg(16, Qt::black) != resolved->toSvg(16, Qt::black));
        QCOMPARE(resolved->toSvg(16, Qt::black), literal->toSvg(16, Qt::black));

        // Explicit \tag + \label resolves even when automatic numbering is OFF.
        MarkdownEditor editor;
        editor.setMarkdown(QStringLiteral("Ref $\\eqref{eq:custom}$.\n\n$$\nE = mc^2 \\tag{3.1} \\label{eq:custom}\n$$\n"));
        QVERIFY(!editor.autoNumberMath());
        QCOMPARE(editor.mathLabels().value(QStringLiteral("eq:custom")), QStringLiteral("3.1"));

        // HTML export: autoNumberMath controls numbering and resolves \eqref (forward & backward).
        const QString doc = QStringLiteral(
            "Forward ref $\\eqref{eq:two}$.\n\n"
            "$$\n\\begin{equation}\na = 1 \\label{eq:one}\n\\end{equation}\n$$\n\n"
            "$$\n\\begin{align}\nb &= 2 \\label{eq:two} \\\\\nc &= 3\n\\end{align}\n$$\n\n"
            "Back ref $\\ref{eq:one}$.\n");
        const QList<Block> blocks = blocksFromMarkdown(doc);
        HtmlOptions offOpts;
        offOpts.autoNumberMath = false;
        HtmlOptions onOpts;
        onOpts.autoNumberMath = true;
        const QString htmlOff = exportToHtml(blocks, EditorTheme::github(), QStringLiteral("Off"), QString(), offOpts);
        const QString htmlOn = exportToHtml(blocks, EditorTheme::github(), QStringLiteral("On"), QString(), onOpts);
        QVERIFY(htmlOff != htmlOn);
        // With numbering on, the display SVGs carry tags, making their rendered SVGs wider.
        QRegularExpression widthRe(QStringLiteral("<div class=\"math\"><svg[^>]*width=\"([0-9.]+)\""));
        auto mOff = widthRe.globalMatch(htmlOff);
        auto mOn = widthRe.globalMatch(htmlOn);
        QVERIFY(mOff.hasNext() && mOn.hasNext());
        QVERIFY(mOn.next().captured(1).toDouble() > mOff.next().captured(1).toDouble());
        QVERIFY(mOff.hasNext() && mOn.hasNext());
        QVERIFY(mOn.next().captured(1).toDouble() > mOff.next().captured(1).toDouble());

        // PDF print with autoNumberMath ON succeeds and produces a valid PDF.
        editor.setAutoNumberMath(true);
        editor.setMarkdown(doc);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pdfPath = dir.filePath(QStringLiteral("numbered.pdf"));
        QPdfWriter writer(pdfPath);
        writer.setPageSize(QPageSize(QPageSize::A4));
        QVERIFY(printDocument(&editor, &writer, EditorTheme::github(), PrintOptions{}));
        QFile pdfFile(pdfPath);
        QVERIFY(pdfFile.open(QIODevice::ReadOnly));
        const QByteArray bytes = pdfFile.readAll();
        QVERIFY(bytes.startsWith("%PDF-"));
        QVERIFY(bytes.size() > 1000);
    }

    void errorColorPerThemeWithoutRetypesetting()
    {
        math::clearCache();
        QCOMPARE(math::cacheSize(), std::size_t(0));

        const EditorTheme light = EditorTheme::github();
        const EditorTheme dark = EditorTheme::night();
        QVERIFY(light.error != dark.error);

        const QString badLatex = QStringLiteral("x + \\unknowncommand");
        const auto f = math::typesetEm(badLatex, true);
        QVERIFY(f && f->hasErrors());
        QCOMPARE(math::cacheSize(), std::size_t(1));

        // Paint with Github error colour and Night error colour: zero re-typesets.
        auto paintWith = [&](const EditorTheme &theme) {
            QImage img(320, 60, QImage::Format_RGB32);
            img.fill(theme.background);
            QPainter p(&img);
            f->draw(&p, QPointF(8, 40), 20.0, theme.text, -1, theme.error);
            return img;
        };
        const QImage lightImg = paintWith(light);
        const QImage darkImg = paintWith(dark);
        QCOMPARE(math::cacheSize(), std::size_t(1));

        auto hasColorNear = [](const QImage &img, const QColor &target) {
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    const QColor c = img.pixelColor(x, y);
                    if (std::abs(c.red() - target.red()) <= 8 && std::abs(c.green() - target.green()) <= 8
                        && std::abs(c.blue() - target.blue()) <= 8)
                        return true;
                }
            }
            return false;
        };
        QVERIFY2(hasColorNear(lightImg, light.error), "Light theme error colour not painted");
        QVERIFY2(hasColorNear(darkImg, dark.error), "Night theme error colour not painted");

        // BlockRenderer uses theme.error for both themes without re-typesetting.
        Block block;
        block.kind = BlockKind::MathBlock;
        block.text = QStringLiteral("$$\n") + badLatex + QStringLiteral("\n$$");
        RenderContext ctx;
        ctx.width = 600;
        ctx.theme = &light;
        const auto rLight = renderBlock(block, ctx);
        ctx.theme = &dark;
        const auto rDark = renderBlock(block, ctx);
        QCOMPARE(math::cacheSize(), std::size_t(1));

        QImage bDark(600, qCeil(rDark->height) + 10, QImage::Format_RGB32);
        bDark.fill(dark.background);
        {
            QPainter p(&bDark);
            MarkdownEditor::paintRendered(p, *rDark, dark, bDark.rect(), 1.0);
        }
        QVERIFY2(hasColorNear(bDark, dark.error), "Rendered block on Night did not use Night error colour");

        // HTML SVG export uses SvgOptions::errorColor per theme without re-typesetting.
        const QList<Block> blocks = blocksFromMarkdown(block.text + QLatin1Char('\n'));
        const QString lightHtml = exportToHtml(blocks, light, QStringLiteral("L"), QString());
        const QString darkHtml = exportToHtml(blocks, dark, QStringLiteral("D"), QString());
        QCOMPARE(math::cacheSize(), std::size_t(1));
        QVERIFY(lightHtml.contains(QStringLiteral("fill=\"%1\"").arg(light.error.name())));
        QVERIFY(darkHtml.contains(QStringLiteral("fill=\"%1\"").arg(dark.error.name())));
    }

    void multlineUsesColumnWidth()
    {
        const QString ml = QStringLiteral("\\begin{multline}\na \\\\\nbbbb \\\\\nz\n\\end{multline}");
        MathTypesetOptions narrow;
        narrow.displayWidthEm = 20;
        MathTypesetOptions wide;
        wide.displayWidthEm = 40.4; // snaps down to 40
        const auto n = math::typesetEm(ml, true, narrow);
        const auto w = math::typesetEm(ml, true, wide);
        QVERIFY(n && w);
        QVERIFY(!n->hasErrors() && !w->hasErrors());
        QVERIFY(std::abs(n->width() - 20.0) < 0.05);
        QVERIFY(std::abs(w->width() - 40.0) < 0.05);
        // A one-line formula does not grow with the column, and both widths share a cache entry.
        math::clearCache();
        const QString eq = QStringLiteral("E = mc^2");
        MathTypesetOptions a;
        a.displayWidthEm = 30;
        MathTypesetOptions b;
        b.displayWidthEm = 55;
        QVERIFY(math::typesetEm(eq, true, a));
        const auto afterEq = math::cacheSize();
        const auto again = math::typesetEm(eq, true, b);
        QCOMPARE(math::cacheSize(), afterEq);
        QVERIFY(again && std::abs(again->width() - math::typesetEm(eq, true)->width()) < 0.01);

        // Half-em buckets: 30.1 and 30.2 both snap to 30; 30.8 snaps to 30.5.
        math::clearCache();
        MathTypesetOptions bucketA;
        bucketA.displayWidthEm = 30.1;
        MathTypesetOptions bucketB;
        bucketB.displayWidthEm = 30.2;
        QVERIFY(math::typesetEm(ml, true, bucketA));
        const auto oneBucket = math::cacheSize();
        QVERIFY(math::typesetEm(ml, true, bucketB));
        QCOMPARE(math::cacheSize(), oneBucket);
        MathTypesetOptions bucketC;
        bucketC.displayWidthEm = 30.8;
        QVERIFY(math::typesetEm(ml, true, bucketC));
        QVERIFY(math::cacheSize() > oneBucket);

        // The editor's display block passes the column. A pixel of resize stays
        // in the bucket; a much wider column typesets again and reaches both edges.
        const EditorTheme theme = EditorTheme::github();
        Block block;
        block.kind = BlockKind::MathBlock;
        block.text = QStringLiteral("$$\n") + ml + QStringLiteral("\n$$");
        RenderContext ctx;
        ctx.theme = &theme;
        math::clearCache();
        ctx.width = 600;
        renderBlock(block, ctx);
        const auto renderedOnce = math::cacheSize();
        QCOMPARE(renderedOnce, std::size_t(1));
        ctx.width = 601;
        renderBlock(block, ctx);
        QCOMPARE(math::cacheSize(), renderedOnce);
        ctx.width = 640;
        const auto at640 = renderBlock(block, ctx);
        QVERIFY(math::cacheSize() > renderedOnce);

        const auto inkSpan = [](const RenderedBlock &rendered, qreal width) {
            QImage img(qCeil(width), qCeil(rendered.height) + 4, QImage::Format_RGB32);
            img.fill(Qt::white);
            QPainter p(&img);
            MarkdownEditor::paintRendered(p, rendered, EditorTheme::github(), img.rect(), 1.0);
            int minX = img.width();
            int maxX = 0;
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    if (img.pixel(x, y) == qRgb(255, 255, 255))
                        continue;
                    minX = std::min(minX, x);
                    maxX = std::max(maxX, x);
                }
            }
            return std::pair<int, int>{minX, maxX};
        };
        const auto [left, right] = inkSpan(*at640, 640);
        QVERIFY2(left < 40, qPrintable(QStringLiteral("multline left ink at %1").arg(left)));
        QVERIFY2(right > 600, qPrintable(QStringLiteral("multline right ink at %1").arg(right)));

        // A plain equation stays centred and well clear of the edges.
        Block plain;
        plain.kind = BlockKind::MathBlock;
        plain.text = QStringLiteral("$$\nE = mc^2\n$$");
        ctx.width = 640;
        const auto plainRendered = renderBlock(plain, ctx);
        const auto [plainLeft, plainRight] = inkSpan(*plainRendered, 640);
        QVERIFY(plainLeft > 150);
        QVERIFY(plainRight < 490);

        // Same column through the print layout (renderForPrint is what PDF uses).
        MarkdownEditor editor;
        editor.setMarkdown(block.text);
        const auto printed = editor.renderForPrint(640, theme);
        QCOMPARE(printed.size(), std::size_t(1));
        const auto [printLeft, printRight] = inkSpan(*printed[0], 640);
        QVERIFY(printLeft < 40);
        QVERIFY(printRight > 600);

        // Styled HTML uses the theme's content width; an unstyled page has no measure.
        const QList<Block> blocks = blocksFromMarkdown(block.text + QLatin1Char('\n'));
        const QString styled = exportToHtml(blocks, theme, QStringLiteral("M"), QString());
        HtmlOptions bare;
        bare.styled = false;
        const QString unstyled = exportToHtml(blocks, theme, QStringLiteral("M"), QString(), bare);
        QRegularExpression widthRe(QStringLiteral("width=\"([0-9.]+)\""));
        const auto styledWidth = widthRe.match(styled);
        const auto bareWidth = widthRe.match(unstyled);
        QVERIFY(styledWidth.hasMatch() && bareWidth.hasMatch());
        const double pxPerEm = theme.fontSize * 1.2;
        const double columnEm = std::floor(theme.maxWidth / pxPerEm / 0.5 + 1e-6) * 0.5;
        const double expected = (columnEm + 0.2) * pxPerEm; // 0.1em SVG padding on each side
        QVERIFY2(std::abs(styledWidth.captured(1).toDouble() - expected) < 0.1,
                 qPrintable(QStringLiteral("svg %1, expected %2")
                                .arg(styledWidth.captured(1), QString::number(expected, 'f', 3))));
        QVERIFY(bareWidth.captured(1).toDouble() < expected / 2.0);
    }

    void newMathConstructs()
    {
        const QStringList sources = {
            QStringLiteral("\\text{if $x>0$ then $y=\\frac{1}{x}$}"),
            QStringLiteral("\\begin{cases*} 1 & if $x$ is odd \\\\ 0 & otherwise \\end{cases*}"),
            QStringLiteral("\\begin{CD} A @>f>> B \\\\ @VgVV @VVhV \\\\ C @>>k> D \\end{CD}"),
            QStringLiteral("\\ketbra{\\psi}{\\phi}"),
            QStringLiteral("\\splitfrac{a+b+c}{+d+e}"),
            QStringLiteral("\\adjustlimits\\lim_{n\\to\\infty} \\sup_{p\\ge n} a_p"),
            QStringLiteral("\\cancel{x+y}"),
        };
        for (const QString &src : sources) {
            const auto f = math::typesetEm(src, true);
            QVERIFY2(f && !f->hasErrors() && !f->hasFatalError() && f->width() > 0, qPrintable(src));
        }

        QFile file(QStringLiteral(OT_TEST_DATA "/math-showcase.md"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        int mathBlocks = 0;
        for (const Block &block : blocksFromMarkdown(QString::fromUtf8(file.readAll()))) {
            if (block.kind != BlockKind::MathBlock)
                continue;
            ++mathBlocks;
            const MathInfo info = mathInfo(block.text);
            const QString latex = block.text.mid(info.latex.start, info.latex.end - info.latex.start).trimmed();
            const auto f = math::typesetEm(latex, true);
            QVERIFY2(f && !f->hasErrors() && f->width() > 0, qPrintable(latex.left(80)));
        }
        QVERIFY(mathBlocks >= 5);
    }
};

QTEST_MAIN(TestMath)
#include "tst_math.moc"
