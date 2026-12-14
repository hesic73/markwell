// The editor on long documents, where only the blocks near the screen are laid
// out and the rest stand at estimated heights.

#include "MarkdownEditor.h"

#include <QApplication>
#include <QImage>
#include <QScrollBar>
#include <QTest>

using namespace markwell;

namespace {

/// A long document with every kind of block, as bench/gen.py writes it, and a
/// few kinds more.
QString longDocument(int sections)
{
    QString out = QStringLiteral("---\ntitle: long\n---\n\n[TOC]\n\n");
    for (int i = 0; i < sections; ++i) {
        out += QStringLiteral("## Section %1\n\n").arg(i);
        for (int k = 0; k < 3; ++k)
            out += QStringLiteral("Some **bold** text with *emph*, `code`, a [link](http://x.com/%1) and math "
                                  "$a_{%1}^2+b^2=c^2$ here. ")
                       .arg(i);
        out += QStringLiteral("\n\n- item one\n- item two with $\\alpha$\n- [ ] task\n\n");
        out += QStringLiteral("```python\ndef f(x):\n    return x*2  # comment\n```\n\n");
        out += QStringLiteral("$$\n\\int_0^\\infty e^{-x^2}\\,dx=\\frac{\\sqrt{\\pi}}{2}\n$$\n\n");
        out += QStringLiteral("| a | b | c |\n|---|---|---|\n| 1 | 2 | 3 |\n\n");
        if (i % 7 == 0)
            out += QStringLiteral("> A quote %1\n> > nested\n\n1. one\n2. two\n   - nested\n\n---\n\n").arg(i);
    }
    out += QStringLiteral("The end of it: needle.\n");
    return out;
}

/// The caret's rectangle, in viewport coordinates.
QRect caretRect(MarkdownEditor &editor)
{
    // Public in QWidget: what input methods are told.
    return static_cast<QWidget &>(editor).inputMethodQuery(Qt::ImCursorRectangle).toRect().translated(-editor.viewport()->pos());
}

bool caretOnScreen(MarkdownEditor &editor)
{
    const QRect rect = caretRect(editor);
    return rect.isValid() && rect.top() >= 0 && rect.bottom() <= editor.viewport()->height();
}

QImage grab(MarkdownEditor &editor)
{
    QApplication::processEvents();
    return editor.viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
}

/// Whether `after` shows `before` moved down by `shift` pixels (up when negative),
/// row for row. Antialiasing where a shape is cut by the edge of the view may
/// differ by a shade.
bool shifted(const QImage &before, const QImage &after, int shift)
{
    if (before.size() != after.size() || std::abs(shift) >= before.height())
        return false;
    for (int y = 0; y < before.height(); ++y) {
        const int from = y - shift;
        if (from < 0 || from >= before.height())
            continue;
        const auto *a = reinterpret_cast<const QRgb *>(before.constScanLine(from));
        const auto *b = reinterpret_cast<const QRgb *>(after.constScanLine(y));
        for (int x = 0; x < before.width(); ++x) {
            if (std::abs(qRed(a[x]) - qRed(b[x])) > 2 || std::abs(qGreen(a[x]) - qGreen(b[x])) > 2
                || std::abs(qBlue(a[x]) - qBlue(b[x])) > 2)
                return false;
        }
    }
    return true;
}

} // namespace

class TestLargeDocument : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<MarkdownEditor> make(const QString &markdown)
    {
        auto editor = std::make_unique<MarkdownEditor>();
        editor->resize(1000, 800);
        editor->show();
        editor->setMarkdown(markdown);
        QApplication::processEvents();
        return editor;
    }

private slots:
    void opensAndSavesUnchanged()
    {
        const QString source = longDocument(400);
        auto e = make(source);
        QVERIFY(e->blocks().size() > 3000);
        QCOMPARE(e->markdown(), source);
        // Scrolling through it all lays everything out at some point; still the same text.
        QScrollBar *bar = e->verticalScrollBar();
        while (bar->value() < bar->maximum()) {
            bar->setValue(bar->value() + bar->pageStep() * 8);
            QApplication::processEvents();
        }
        QCOMPARE(e->markdown(), source);
    }

    void editsFarDown()
    {
        const QString source = longDocument(300);
        auto e = make(source);
        const int last = int(e->blocks().size()) - 1;
        e->goToBlock(last);
        e->typeText(QStringLiteral(" More"));
        QVERIFY(e->markdown().endsWith(QStringLiteral("needle. More\n")));
        QVERIFY(caretOnScreen(*e));
        // A new paragraph, then taken back.
        e->typeText(QStringLiteral("\nNew"));
        QCOMPARE(e->blocks().size(), last + 2);
        QCOMPARE(e->blocks().last().text, QStringLiteral("New"));
        QVERIFY(caretOnScreen(*e));
        while (e->canUndo())
            e->undo();
        QCOMPARE(e->markdown(), source);
        // In the middle: a list item gets a sibling, numbered lists keep counting.
        int item = 0;
        for (int i = int(e->blocks().size()) / 2; i < e->blocks().size(); ++i) {
            if (e->blocks()[i].text == QLatin1String("1. one")) {
                item = i;
                break;
            }
        }
        QVERIFY(item > 0);
        e->goToBlock(item);
        e->typeText(QStringLiteral("\ninserted"));
        QCOMPARE(e->blocks()[item + 1].text, QStringLiteral("2. inserted"));
        QCOMPARE(e->blocks()[item + 2].text, QStringLiteral("2. two"));
        QVERIFY(caretOnScreen(*e));
    }

    void caretAndJumpsReachFarBlocks()
    {
        auto e = make(longDocument(400));
        const int count = int(e->blocks().size());
        for (const int target : {count - 1, count / 2, 7, count * 3 / 4, 0}) {
            e->goToBlock(target);
            QApplication::processEvents();
            QCOMPARE(e->caretBlock(), target);
            QVERIFY2(caretOnScreen(*e), qPrintable(QStringLiteral("block %1").arg(target)));
        }
        // The end of the document is the end of the scroll range.
        e->goToBlock(count - 1);
        QScrollBar *bar = e->verticalScrollBar();
        bar->setValue(bar->maximum());
        QApplication::processEvents();
        QVERIFY(caretOnScreen(*e));

        // Find, from the top to the last block.
        e->setCaret({0, 0});
        e->setSearch(QStringLiteral("needle"), {});
        QVERIFY(e->findNext());
        QCOMPARE(e->caretBlock(), count - 1);
        QVERIFY(caretOnScreen(*e));

        // Ctrl+End and Ctrl+Home, then a page down.
        e->setFocus();
        e->setCaret({count / 3, 0});
        QTest::keyClick(e.get(), Qt::Key_End, Qt::ControlModifier);
        QCOMPARE(e->caretBlock(), count - 1);
        QVERIFY(caretOnScreen(*e));
        QTest::keyClick(e.get(), Qt::Key_Home, Qt::ControlModifier);
        QCOMPARE(e->caretBlock(), 0);
        QVERIFY(caretOnScreen(*e));
        QTest::keyClick(e.get(), Qt::Key_PageDown);
        QVERIFY(e->caretBlock() > 0);
        QVERIFY(caretOnScreen(*e));

        // Going there from source mode.
        const QString markdown = e->markdown();
        e->setCaretOffset(int(markdown.indexOf(QLatin1String("needle"))));
        QCOMPARE(e->caretBlock(), count - 1);
        QVERIFY(caretOnScreen(*e));

        // Zooming keeps the caret in view.
        e->setZoom(1.5);
        QVERIFY(caretOnScreen(*e));
        e->setZoom(1.0);
        QVERIFY(caretOnScreen(*e));
    }

    void clickPlacesCaret()
    {
        auto e = make(longDocument(300));
        const int target = int(e->blocks().size()) / 2;
        e->goToBlock(target);
        const Pos end = e->caret();
        const QRect caret = caretRect(*e);
        // Clicking where the caret was puts it there again.
        e->setCaret({target, 0});
        QVERIFY(e->caret() != end);
        QTest::mouseClick(e->viewport(), Qt::LeftButton, {}, caret.center());
        QCOMPARE(e->caret(), end);
    }

    void scrollingKeepsContentAnchored()
    {
        auto e = make(longDocument(400));
        // Far down, where the blocks above have never been laid out: scrolling
        // up lays them out, and what was on screen must move only by as much as
        // was scrolled. (The scroll value itself moves more or less than that
        // when the blocks laid out above turn out taller or shorter than guessed.)
        e->goToBlock(int(e->blocks().size()) * 2 / 3);
        QScrollBar *bar = e->verticalScrollBar();
        QImage before = grab(*e);
        for (int step = 0; step < 60; ++step) {
            const int scroll = std::min(bar->value(), 3 * bar->singleStep());
            bar->setValue(bar->value() - scroll);
            const QImage after = grab(*e);
            QVERIFY2(shifted(before, after, scroll), qPrintable(QStringLiteral("step %1").arg(step)));
            before = after;
        }
        // Half a screen at a time.
        for (int step = 0; step < 10; ++step) {
            const int scroll = std::min(bar->value(), bar->pageStep() / 2);
            bar->setValue(bar->value() - scroll);
            const QImage after = grab(*e);
            QVERIFY2(shifted(before, after, scroll), qPrintable(QStringLiteral("page %1").arg(step)));
            before = after;
        }
    }

    void typingKeepsTheView()
    {
        // Typing and taking it back leaves the view as it was.
        auto e = make(longDocument(200));
        e->setFocus();
        e->goToBlock(int(e->blocks().size()) / 2);
        e->typeText(QStringLiteral("x"));
        QVERIFY(caretOnScreen(*e));
        const int value = e->verticalScrollBar()->value();
        const QImage before = grab(*e);
        e->typeText(QStringLiteral("y"));
        QTest::keyClick(e.get(), Qt::Key_Backspace);
        QVERIFY(caretOnScreen(*e));
        QCOMPARE(e->verticalScrollBar()->value(), value);
        QCOMPARE(grab(*e), before);
    }

    void typewriterModeCentresFarCaret()
    {
        auto e = make(longDocument(300));
        e->setTypewriterMode(true);
        e->setCaret({int(e->blocks().size()) * 3 / 4, 0});
        QApplication::processEvents();
        const QRect caret = caretRect(*e);
        QVERIFY(std::abs(caret.center().y() - e->viewport()->height() / 2) <= 2);
        e->setCaret({int(e->blocks().size()) - 1, 0});
        QApplication::processEvents();
        QVERIFY(std::abs(caretRect(*e).center().y() - e->viewport()->height() / 2) <= 2);
    }

    void printLaysOutEverything()
    {
        auto e = make(longDocument(100));
        const auto rendered = e->renderForPrint(700, e->theme());
        QCOMPARE(qsizetype(rendered.size()), e->blocks().size());
        for (const auto &block : rendered)
            QVERIFY(block->height >= 0);
    }
};

QTEST_MAIN(TestLargeDocument)
#include "tst_largedoc.moc"
