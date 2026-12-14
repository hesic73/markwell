#include "EditorOverlays.h"
#include "ImageStore.h"
#include "MarkdownEditor.h"
#include "QuickOpen.h"
#include "SourceEditor.h"

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QMenu>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextFragment>
#include <QTest>

using namespace ot;

namespace {

void type(MarkdownEditor &editor, const QString &text)
{
    for (const QChar c : text) {
        if (c == QLatin1Char('\n'))
            QTest::keyClick(&editor, Qt::Key_Return);
        else
            QTest::keyClicks(&editor, QString(c));
    }
}

QList<BlockKind> kinds(const MarkdownEditor &editor)
{
    QList<BlockKind> out;
    for (const Block &block : editor.blocks())
        out.append(block.kind);
    return out;
}

qreal renderedImageWidth(const QString &markdown)
{
    const EditorTheme theme = EditorTheme::github();
    ImageStore images;
    RenderContext context;
    context.theme = &theme;
    context.width = 600;
    context.images = &images;
    context.baseDir = QStringLiteral(OT_TEST_DATA);
    Block block;
    block.kind = BlockKind::Html;
    block.text = markdown;
    const auto rendered = renderBlock(block, context);
    for (QTextBlock text = rendered->doc->begin(); text != rendered->doc->end(); text = text.next()) {
        for (QTextBlock::iterator it = text.begin(); !it.atEnd(); ++it) {
            if (it.fragment().charFormat().isImageFormat())
                return it.fragment().charFormat().toImageFormat().width();
        }
    }
    return 0;
}

} // namespace

class TestEditor : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<MarkdownEditor> make(const QString &markdown = {})
    {
        auto editor = std::make_unique<MarkdownEditor>();
        editor->resize(900, 700);
        editor->setMarkdown(markdown);
        return editor;
    }

private slots:
    void typingHeading()
    {
        auto e = make();
        type(*e, QStringLiteral("# Hello"));
        QCOMPARE(e->markdown(), QStringLiteral("# Hello\n"));
        QCOMPARE(kinds(*e), QList<BlockKind>{BlockKind::Heading});
    }

    void headingMarksStayHidden()
    {
        auto e = make(QStringLiteral("## Title\n"));
        e->setCaret({0, 0});
        QCOMPARE(e->caret().offset, 3); // the caret cannot stand in "## "
        QTest::keyClick(e.get(), Qt::Key_Backspace);
        QCOMPARE(e->markdown(), QStringLiteral("Title\n"));
    }

    void paragraphsSplitOnEnter()
    {
        auto e = make();
        type(*e, QStringLiteral("one\ntwo"));
        QCOMPARE(e->markdown(), QStringLiteral("one\n\ntwo\n"));
        QTest::keyClick(e.get(), Qt::Key_Home);
        QTest::keyClick(e.get(), Qt::Key_Backspace);
        QCOMPARE(e->markdown(), QStringLiteral("onetwo\n"));
    }

    void listContinuesAndEnds()
    {
        auto e = make();
        type(*e, QStringLiteral("- a\nb\n\nafter"));
        QCOMPARE(e->markdown(), QStringLiteral("- a\n- b\n\nafter\n"));
    }

    void orderedListCounts()
    {
        auto e = make();
        type(*e, QStringLiteral("1. a\nb"));
        QCOMPARE(e->markdown(), QStringLiteral("1. a\n2. b\n"));
    }

    void taskListContinues()
    {
        auto e = make();
        type(*e, QStringLiteral("- [ ] a\nb"));
        QCOMPARE(e->markdown(), QStringLiteral("- [ ] a\n- [ ] b\n"));
    }

    void tabNestsListItem()
    {
        auto e = make();
        type(*e, QStringLiteral("- a\nb"));
        QTest::keyClick(e.get(), Qt::Key_Tab);
        QCOMPARE(e->markdown(), QStringLiteral("- a\n  - b\n"));
        QTest::keyClick(e.get(), Qt::Key_Backtab);
        QCOMPARE(e->markdown(), QStringLiteral("- a\n- b\n"));
    }

    void backspaceAtItemStartMakesParagraph()
    {
        auto e = make();
        type(*e, QStringLiteral("- a"));
        QTest::keyClick(e.get(), Qt::Key_Home);
        QTest::keyClick(e.get(), Qt::Key_Backspace);
        QCOMPARE(e->markdown(), QStringLiteral("a\n"));
    }

    void codeFenceOnEnter()
    {
        auto e = make();
        type(*e, QStringLiteral("```py\nx = 1\ny"));
        QCOMPARE(e->markdown(), QStringLiteral("```py\nx = 1\ny\n```\n"));
        QCOMPARE(kinds(*e), QList<BlockKind>{BlockKind::CodeFence});
    }

    void mathBlockOnEnter()
    {
        auto e = make();
        type(*e, QStringLiteral("$$\nx^2"));
        QCOMPARE(e->markdown(), QStringLiteral("$$\nx^2\n$$\n"));
    }

    void tableOnEnter()
    {
        auto e = make();
        type(*e, QStringLiteral("| a | b |\n1"));
        QCOMPARE(kinds(*e), QList<BlockKind>{BlockKind::Table});
        QVERIFY(e->markdown().contains(QStringLiteral("| 1 ")));
        QTest::keyClick(e.get(), Qt::Key_Tab);
        type(*e, QStringLiteral("2|3"));
        QVERIFY2(e->markdown().contains(QStringLiteral("2\\|3")), qPrintable(e->markdown()));
    }

    void quoteContinuesAndEnds()
    {
        auto e = make();
        type(*e, QStringLiteral("> a\nb\n\nc"));
        QCOMPARE(e->markdown(), QStringLiteral("> a\n> b\n\nc\n"));
    }

    void boldToggle()
    {
        auto e = make(QStringLiteral("hello world\n"));
        e->setCaret({0, 6}, {0, 11});
        e->toggleBold();
        QCOMPARE(e->markdown(), QStringLiteral("hello **world**\n"));
        e->toggleBold();
        QCOMPARE(e->markdown(), QStringLiteral("hello world\n"));
    }

    void undoRestoresEditsMadeThroughBlockReferences()
    {
        auto e = make(QStringLiteral("hello world\n"));
        e->setCaret({0, 11}, {0, 6});
        e->toggleBold();
        e->undo();
        QCOMPARE(e->markdown(), QStringLiteral("hello world\n"));

        e->setCaret({0, 11});
        QTest::keyClick(e.get(), Qt::Key_Backspace);
        QCOMPARE(e->markdown(), QStringLiteral("hello worl\n"));
        e->undo();
        QCOMPARE(e->markdown(), QStringLiteral("hello world\n"));
    }

    void enterInTableKeepsTheSelectedCell()
    {
        const QString table = QStringLiteral("| a | b |\n| --- | --- |\n| c | d |\n");
        auto e = make(table);
        e->setCaret({0, 2});
        QTest::keyClick(e.get(), Qt::Key_Tab);
        QVERIFY(e->hasSelection());
        QTest::keyClick(e.get(), Qt::Key_Return);
        QCOMPARE(e->markdown(), table);
        QVERIFY(!e->isModified());
    }

    void deletingAcrossTableCellsKeepsTheColumns()
    {
        auto e = make(QStringLiteral("| ab | cd |\n| --- | --- |\n| e | f |\n"));
        e->setCaret({0, 8}, {0, 3});
        QTest::keyClick(e.get(), Qt::Key_Backspace);
        QCOMPARE(e->markdown(), QStringLiteral("| a | d |\n| --- | --- |\n| e | f |\n"));
    }

    void replaceAllTakesTheReplacementLiterally()
    {
        auto e = make(QStringLiteral("alpha beta\n"));
        e->setSearch(QStringLiteral("alpha"), {});
        QCOMPARE(e->replaceAll(QStringLiteral("\\alpha")), 1);
        QCOMPARE(e->markdown(), QStringLiteral("\\alpha beta\n"));
    }

    void regexReplaceSkipsEmptyMatchesAndExpandsGroups()
    {
        auto e = make(QStringLiteral("axb\n"));
        MarkdownEditor::FindOptions options;
        options.regex = true;
        e->setSearch(QStringLiteral("x*"), options);
        QCOMPARE(e->replaceAll(QStringLiteral("-")), 1);
        QCOMPARE(e->markdown(), QStringLiteral("a-b\n"));

        e->setSearch(QStringLiteral("(a)-(b)"), options);
        QCOMPARE(e->replaceAll(QStringLiteral("\\2+\\1")), 1);
        QCOMPARE(e->markdown(), QStringLiteral("b+a\n"));
    }

    void indentingAListItemKeepsTheCaretOnItsContinuationLine()
    {
        auto e = make(QStringLiteral("- one\n- abc\n  def\n"));
        e->setCaret({1, 11});
        QTest::keyClick(e.get(), Qt::Key_Tab);
        QCOMPARE(e->blocks()[1].text, QStringLiteral("  - abc\n    def"));
        QCOMPARE(e->caret().offset, 15);
    }

    void changingTheListKindKeepsNesting()
    {
        auto e = make(QStringLiteral("- a\n  - b\n"));
        e->setCaret({1, 5});
        e->toggleList(true, false);
        QCOMPARE(e->markdown(), QStringLiteral("- a\n  1. b\n"));
    }

    void footnoteGoesWhereTheSelectionEnds()
    {
        auto e = make(QStringLiteral("a\n\nlonger line\n"));
        e->setCaret({0, 1}, {1, 11});
        e->insertFootnote();
        QCOMPARE(e->markdown(), QStringLiteral("a\n\nlonger line[^1]\n\n[^1]: \n"));
    }

    void editAfterSavingAMarkedDocumentIsAModification()
    {
        auto e = make(QStringLiteral("a\n\n---\n"));
        e->markModified();
        e->markSaved();
        e->setCaret({1, 3});
        QTest::keyClick(e.get(), Qt::Key_Backspace);
        QVERIFY(e->isModified());
    }

    void languageFieldKeepsTheRestOfTheInfoString()
    {
        auto e = make(QStringLiteral("```python title=x\ncode\n```\n"));
        e->setCaret({0, 18});
        e->setCodeLanguage(QStringLiteral("rust"));
        QCOMPARE(e->markdown(), QStringLiteral("```rust title=x\ncode\n```\n"));
    }

    void undoRedo()
    {
        auto e = make();
        type(*e, QStringLiteral("abc\ndef"));
        e->undo();
        QVERIFY(e->markdown() != QStringLiteral("abc\n\ndef\n"));
        while (e->canUndo())
            e->undo();
        QCOMPARE(e->markdown(), QString());
        e->redo();
        QVERIFY(!e->markdown().isEmpty());
        QVERIFY(e->isModified());
    }

    void arrowsSkipHiddenMarkers()
    {
        auto e = make(QStringLiteral("- one\n- two\n"));
        e->setCaret({0, 5});
        QTest::keyClick(e.get(), Qt::Key_Right);
        QCOMPARE(e->caret().block, 1);
        QCOMPARE(e->caret().offset, 2);
        QTest::keyClick(e.get(), Qt::Key_Left);
        QCOMPARE(e->caret().block, 0);
        QCOMPARE(e->caret().offset, 5);
    }

    void upDownAcrossBlocks()
    {
        auto e = make(QStringLiteral("first\n\nsecond\n\nthird\n"));
        e->setCaret({0, 2});
        QTest::keyClick(e.get(), Qt::Key_Down);
        QCOMPARE(e->caret().block, 1);
        QTest::keyClick(e.get(), Qt::Key_Down);
        QCOMPARE(e->caret().block, 2);
        QTest::keyClick(e.get(), Qt::Key_Up);
        QCOMPARE(e->caret().block, 1);
    }

    void pasteSplitsBlocks()
    {
        auto e = make(QStringLiteral("start\n"));
        e->setCaret({0, 5});
        e->insertMarkdown(QStringLiteral("\n\n- a\n- b"));
        QCOMPARE(kinds(*e), (QList<BlockKind>{BlockKind::Paragraph, BlockKind::ListItem, BlockKind::ListItem}));
        QCOMPARE(e->caret().block, 2);
    }

    void selectionAcrossBlocksDeletes()
    {
        auto e = make(QStringLiteral("alpha\n\n- beta\n\ngamma\n"));
        e->setCaret({2, 2}, {0, 2});
        QTest::keyClick(e.get(), Qt::Key_Backspace);
        QCOMPARE(e->markdown(), QStringLiteral("almma\n"));
    }

    void headingCommands()
    {
        auto e = make(QStringLiteral("title\n"));
        e->setHeading(2);
        QCOMPARE(e->markdown(), QStringLiteral("## title\n"));
        e->setHeading(2);
        QCOMPARE(e->markdown(), QStringLiteral("title\n"));
        e->toggleList(false);
        QCOMPARE(e->markdown(), QStringLiteral("- title\n"));
        e->toggleQuote();
        QCOMPARE(e->markdown(), QStringLiteral("> - title\n"));
    }

    void tableRowsAndColumns()
    {
        auto e = make(QStringLiteral("| a | b |\n| - | - |\n| 1 | 2 |\n"));
        e->setCaret({0, 2});
        e->tableInsertColumn(true);
        QCOMPARE(tableInfo(e->blocks().first().text).columns, 3);
        e->tableInsertRow(true);
        QCOMPARE(tableInfo(e->blocks().first().text).rows.size(), 3);
        e->tableDeleteRow();
        QCOMPARE(tableInfo(e->blocks().first().text).rows.size(), 2);
    }

    void tableToolBar()
    {
        auto e = make(QStringLiteral("para\n\n| a | b |\n| - | - |\n| 1 | 2 |\n"));
        auto *bar = e->findChild<TableToolBar *>();
        QVERIFY(!bar || !bar->isVisibleTo(e.get()));
        const TableInfo info = tableInfo(e->blocks()[1].text);
        e->setCaret({1, info.rows[1].cells[1].start});
        bar = e->findChild<TableToolBar *>();
        QVERIFY(bar && bar->isVisibleTo(e.get()));
        QCOMPARE(e->tableSize(), QSize(2, 2));
        // It stands in the room above the table, not over it.
        QVERIFY(bar->geometry().bottom() < e->viewport()->mapFrom(e.get(), QPoint()).y() + 1000);

        // Align the caret's column; the button is a toggle.
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->buttonRect(TableToolBar::AlignCenter).center());
        QCOMPARE(tableInfo(e->blocks()[1].text).aligns.value(1), Align::Center);
        QCOMPARE(e->tableColumnAlign(), Align::Center);
        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->buttonRect(TableToolBar::AlignCenter).center());
        QCOMPARE(tableInfo(e->blocks()[1].text).aligns.value(1), Align::None);

        // The size grid: rows count the header.
        emit bar->resizeRequested(4, 3);
        QCOMPARE(e->tableSize(), QSize(3, 4));
        QCOMPARE(tableInfo(e->blocks()[1].text).rows[1].cells.size(), 3);
        QVERIFY(e->markdown().contains(QLatin1String("| 1 ")));
        e->tableResize(2, 1);
        QCOMPARE(e->tableSize(), QSize(1, 2));
        QVERIFY(!e->markdown().contains(QLatin1Char('b')));

        // More Actions holds the table commands.
        QMenu menu;
        e->fillTableMenu(&menu);
        QStringList labels;
        for (QAction *action : menu.actions())
            labels.append(action->text());
        QVERIFY(labels.contains(QStringLiteral("Add Row Below")));
        QVERIFY(labels.contains(QStringLiteral("Delete Table")));

        QTest::mouseClick(bar, Qt::LeftButton, {}, bar->buttonRect(TableToolBar::Delete).center());
        QCOMPARE(kinds(*e), (QList<BlockKind>{BlockKind::Paragraph, BlockKind::Paragraph}));
        QVERIFY(!bar->isVisibleTo(e.get()));
    }

    void codeFenceHidesFences()
    {
        auto e = make(QStringLiteral("```python\nx = 1\n```\n"));
        // The caret stays in the code: the fences are not shown while editing.
        e->setCaret({0, 0});
        QCOMPARE(e->caret().offset, 10);
        QTest::keyClick(e.get(), Qt::Key_Left);
        QCOMPARE(e->caret().offset, 10);
        QTest::keyClick(e.get(), Qt::Key_End);
        QCOMPARE(e->caret().offset, 15);
        const EditorTheme theme = EditorTheme::github();
        RenderContext context;
        context.theme = &theme;
        context.caret = 12;
        const auto r = renderBlock(e->blocks().first(), context);
        QCOMPARE(r->doc->toPlainText(), QStringLiteral("x = 1"));
        // Source offsets in the code map to the code as shown, one to one.
        QCOMPARE(r->toDoc(12), 2);
        QCOMPARE(r->toSource(2), 12);

        // The language is edited in a field of its own.
        auto *field = e->findChild<CodeLanguageField *>();
        QVERIFY(field && field->isVisibleTo(e.get()));
        QCOMPARE(field->text(), QStringLiteral("python"));
        field->setText(QStringLiteral("rust"));
        QTest::keyClick(field, Qt::Key_Return);
        QCOMPARE(e->markdown(), QStringLiteral("```rust\nx = 1\n```\n"));
        QCOMPARE(e->caret().offset, 13); // where it was in the code: the end of "x = 1"
        // Escape leaves the language as it was.
        field->setText(QStringLiteral("go"));
        QTest::keyClick(field, Qt::Key_Escape);
        QCOMPARE(field->text(), QStringLiteral("rust"));
        QCOMPARE(e->markdown(), QStringLiteral("```rust\nx = 1\n```\n"));
        // Selecting across the block takes its fences with it.
        auto across = make(QStringLiteral("```py\nx\n```\n\npara\n\n```py\ny\n```\n"));
        across->selectAll();
        QCOMPARE(across->selectedMarkdown(), QStringLiteral("```py\nx\n```\n\npara\n\n```py\ny\n```"));
        across->deleteSelection();
        QCOMPARE(across->markdown(), QString());
        // Backspace in an empty block turns it back into a paragraph, language and all.
        auto empty = make(QStringLiteral("```py\n\n```\n"));
        QTest::keyClick(empty.get(), Qt::Key_Backspace);
        QCOMPARE(kinds(*empty), QList<BlockKind>{BlockKind::Paragraph});
        // A fence still being typed shows as typed.
        auto typing = make(QStringLiteral("```py\n"));
        typing->setCaret({0, 5});
        QCOMPARE(typing->caret().offset, 5);
    }

    void syntaxHiddenWhileWindowInactive()
    {
        auto e = make(QStringLiteral("```python\nx = 1\n```\n"));
        e->show();
        e->activateWindow();
        if (!QTest::qWaitForWindowActive(e.get()))
            QSKIP("This platform does not activate windows.");
        e->setCaret({0, 12});
        auto *field = e->findChild<CodeLanguageField *>();
        QVERIFY(field && field->isVisible());
        // Another window comes forward: the block reads as it will look, its tools put away.
        QWidget other;
        other.resize(100, 100);
        other.show();
        other.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        QVERIFY(!field->isVisible());
        e->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(e.get()));
        QVERIFY(field->isVisible());
        QCOMPARE(e->caret().offset, 12);
    }

    void tableMoveRowsAndColumns()
    {
        auto e = make(QStringLiteral("| a | b |\n| - | - |\n| 1 | 2 |\n| 3 | 4 |\n"));
        const TableInfo info = tableInfo(e->blocks().first().text);
        e->setCaret({0, info.rows[1].cells[0].start});
        e->tableMoveRow(1);
        QVERIFY2(e->markdown().indexOf(QLatin1Char('3')) < e->markdown().indexOf(QLatin1Char('1')), qPrintable(e->markdown()));
        e->tableMoveColumn(1);
        const QString first = e->markdown().section(QLatin1Char('\n'), 0, 0);
        QVERIFY2(first.indexOf(QLatin1Char('b')) < first.indexOf(QLatin1Char('a')), qPrintable(first));
        e->tableDelete();
        QCOMPARE(e->markdown(), QString());
    }

    void insertCommands()
    {
        auto e = make(QStringLiteral("# Title\n\ntext\n"));
        e->setCaret({1, 4});
        e->insertFootnote();
        QCOMPARE(e->markdown(), QStringLiteral("# Title\n\ntext[^1]\n\n[^1]: \n"));
        e->insertFrontMatter();
        QCOMPARE(e->blocks().first().kind, BlockKind::FrontMatter);
        QCOMPARE(e->caret().block, 0);
        e->setCaret({1, 0});
        e->insertTableOfContents();
        QVERIFY(e->markdown().contains(QStringLiteral("[TOC]")));
    }

    void codeBlockBackToParagraph()
    {
        auto e = make(QStringLiteral("```\nsome text\n```\n"));
        e->setCaret({0, 6});
        e->setHeading(0);
        QCOMPARE(e->markdown(), QStringLiteral("some text\n"));
        QCOMPARE(e->blocks().first().kind, BlockKind::Paragraph);
    }

    void selectionWords()
    {
        auto e = make(QStringLiteral("one two three\n"));
        e->setCaret({0, 7}, {0, 0});
        QCOMPARE(e->selectionWordCount(), 2);
    }

    void findAndReplace()
    {
        auto e = make(QStringLiteral("cat dog\n\ncat\n"));
        e->setSearch(QStringLiteral("cat"), {});
        QCOMPARE(e->matchCount(), 2);
        QCOMPARE(e->replaceAll(QStringLiteral("cow")), 2);
        QCOMPARE(e->markdown(), QStringLiteral("cow dog\n\ncow\n"));
    }

    void wordCount()
    {
        auto e = make(QStringLiteral("# Hello **world**\n\n中文字\n"));
        QCOMPARE(e->wordCount(), 5);
    }

    void nestedQuoteLayout()
    {
        const EditorTheme theme = EditorTheme::github();
        RenderContext context;
        context.theme = &theme;
        context.width = 600;
        Block block;
        block.kind = BlockKind::Quote;
        block.text = QStringLiteral("> one\n> two\n>\n> > three");
        const auto r = renderBlock(block, context);
        QList<QRectF> bars;
        for (const Decoration &decoration : r->decorations) {
            if (decoration.type == Decoration::QuoteBar)
                bars.append(decoration.rect);
        }
        // Each level has its own bar, the nested one indented and beside its own lines only.
        QCOMPARE(bars.size(), 2);
        QCOMPARE(bars[0].left(), 0.0);
        QCOMPARE(bars[1].left(), theme.quoteIndent);
        QCOMPARE(bars[0].height(), r->height);
        QVERIFY(bars[1].top() > r->caretRect(block.text.indexOf(QLatin1String("two"))).bottom());
        // The nested text stands past its bar, and the outer text past the outer bar.
        QCOMPARE(r->caretRect(block.text.indexOf(QLatin1String("three"))).left(), 2 * theme.quoteIndent);
        QCOMPARE(r->caretRect(0 + 2).left(), theme.quoteIndent);
        // The empty ">" line is a gap between paragraphs, shorter than a line.
        const qreal line = std::round(theme.fontSize * theme.lineHeight);
        QVERIFY(r->height < 3 * line + line * 0.8);
        QVERIFY(r->height > 3 * line);
        // The estimate for blocks not laid out comes close.
        const HeightEstimator estimator(theme, 600, 1.0);
        QVERIFY(std::abs(estimator.estimate(block, 0, 0) - r->height) <= 4);
    }

    void mathBlockCard()
    {
        const EditorTheme theme = EditorTheme::github();
        RenderContext context;
        context.theme = &theme;
        context.width = 600;
        Block block;
        block.kind = BlockKind::MathBlock;
        block.text = QStringLiteral("$$\n\\frac{a}{b}\n$$");
        context.caret = 4;
        const auto r = renderBlock(block, context);
        QHash<int, QRectF> found;
        QString label;
        for (const Decoration &decoration : r->decorations) {
            found.insert(decoration.type, decoration.rect);
            if (decoration.type == Decoration::Label)
                label = decoration.text;
        }
        // One card around the source and the preview, the source on its own ground, labelled.
        QVERIFY(found.contains(Decoration::MathBox));
        QVERIFY(found.contains(Decoration::MathSource));
        QCOMPARE(found[Decoration::MathBox].height(), r->height);
        QVERIFY(found[Decoration::MathSource].top() > 0);
        QVERIFY(found[Decoration::MathSource].bottom() < r->height - 20);
        QCOMPARE(label, QStringLiteral("Math"));
        // TeX coloured: commands and braces.
        QTextCursor cursor(r->doc.get());
        cursor.setPosition(r->toDoc(5));
        QCOMPARE(cursor.charFormat().foreground().color(), theme.texCommand);
        cursor.setPosition(r->toDoc(9));
        QCOMPARE(cursor.charFormat().foreground().color(), theme.texBrace);
    }

    void loneImageCentredAndClickSelectsDescription()
    {
        const EditorTheme theme = EditorTheme::github();
        ImageStore images;
        RenderContext context;
        context.theme = &theme;
        context.width = 600;
        context.images = &images;
        context.baseDir = QStringLiteral(OT_TEST_DATA);
        Block block;
        block.text = QStringLiteral("![alt text](sample.png)");
        const auto r = renderBlock(block, context);
        QVERIFY(r->hasImages && !r->waitingForImages);
        const qreal left = r->caretRect(0).left();
        const qreal right = r->caretRect(int(block.text.size())).left();
        QVERIFY2(std::abs((left + right) / 2 - 300) < 2, qPrintable(QStringLiteral("%1..%2").arg(left).arg(right)));

        auto e = make(QStringLiteral("para\n\n![alt text](sample.png)\n\nafter\n"));
        e->setBaseDir(QStringLiteral(OT_TEST_DATA));
        e->show();
        QVERIFY(QTest::qWaitForWindowExposed(e.get()));
        bool selected = false;
        for (int y = 0; y < 400 && !selected; y += 6) {
            QTest::mouseClick(e->viewport(), Qt::LeftButton, {}, QPoint(e->viewport()->width() / 2, y));
            selected = e->hasSelection();
        }
        QVERIFY(selected);
        QCOMPARE(e->selectedMarkdown(), QStringLiteral("alt text"));
        QCOMPARE(e->caret().block, 1);
    }

    void inlineCodeBoxesAndFootnotes()
    {
        const EditorTheme theme = EditorTheme::github();
        RenderContext context;
        context.theme = &theme;
        context.width = 600;
        Block block;
        block.text = QStringLiteral("a `code` b[^1]");
        auto r = renderBlock(block, context);
        QList<QRectF> code;
        QList<QRectF> pills;
        for (const Decoration &decoration : r->decorations) {
            if (decoration.type == Decoration::CodeSpan)
                code.append(decoration.rect);
            else if (decoration.type == Decoration::Pill)
                pills.append(decoration.rect);
        }
        // A box around the code, shorter than the line, a pill behind the footnote number.
        QCOMPARE(code.size(), 1);
        const qreal line = std::round(theme.fontSize * theme.lineHeight);
        QVERIFY(code[0].height() < line - 4 && code[0].height() > theme.fontSize);
        QVERIFY(code[0].left() < r->caretRect(3).left() && code[0].right() > r->caretRect(7).left());
        QCOMPARE(pills.size(), 1);

        // Definitions: Typora's "[^ 1 ]:" label and a link back.
        block.text = QStringLiteral("[^1]: First.\n[^2]: Second.");
        r = renderBlock(block, context);
        const QString shown = r->doc->toPlainText();
        QVERIFY2(shown.contains(QStringLiteral("[^ 1 ]:")) && shown.contains(QStringLiteral("[^ 2 ]:")), qPrintable(shown));
        QCOMPARE(shown.count(QChar(0x21a9)), 2);
        QCOMPARE(r->doc->blockCount(), 2);
        QCOMPARE(r->toDoc(block.text.indexOf(QLatin1String("Second"))), shown.indexOf(QLatin1String("Second")));
    }

    void estimatesStayClose()
    {
        // Blocks off screen stand at estimated heights; restyling a kind of
        // block must keep its estimate near what it measures, in every theme.
        QFile file(QStringLiteral(OT_TEST_DATA "/survey.md"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QList<Block> blocks = blocksFromMarkdown(QString::fromUtf8(file.readAll()));
        ImageStore images;
        for (const QString &name : EditorTheme::names()) {
            const EditorTheme theme = EditorTheme::byName(name);
            const HeightEstimator estimator(theme, 700, 1.0);
            RenderContext context;
            context.theme = &theme;
            context.width = 700;
            context.images = &images;
            context.baseDir = QStringLiteral(OT_TEST_DATA);
            for (const Block &block : blocks) {
                if (block.kind == BlockKind::MathBlock || isTableOfContents(block)
                    || block.text.contains(QLatin1String("![")) || block.text.contains(QLatin1Char('$')))
                    continue; // formulas, pictures and the headings list are guesses by nature
                const qreal measured = renderBlock(block, context)->height;
                const qreal estimate = estimator.estimate(block, 0, 0);
                QVERIFY2(std::abs(estimate - measured) <= std::max(8.0, measured * 0.2),
                         qPrintable(QStringLiteral("%1 %2: estimated %3, measured %4")
                                        .arg(name, kindName(block.kind))
                                        .arg(estimate)
                                        .arg(measured)));
            }
        }
    }

    void countsMatchTypora()
    {
        // The survey document, whose counts were read off Typora 1.9.3.
        QFile file(QStringLiteral(OT_TEST_DATA "/survey.md"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto e = make(QString::fromUtf8(file.readAll()));
        QCOMPARE(e->wordCount(), 240);
        QCOMPARE(e->characterCount(), 1368);
        QCOMPARE(e->lineCount(), 86);
    }

    void wordRules()
    {
        const auto words = [](const QString &markdown) { return MarkdownEditor::wordCountOf(blocksFromMarkdown(markdown)); };
        QCOMPARE(words(QStringLiteral("日本語のかな\n")), 6);
        QCOMPARE(words(QStringLiteral("don't stop e-mail 3.14 a_b\n")), 6);
        QCOMPARE(words(QStringLiteral("a -> b -- c\n")), 3);
        QCOMPARE(words(QStringLiteral("```python\nx = 1\n```\n")), 3);
    }

    void caretOffsetRoundTrip()
    {
        auto e = make(QStringLiteral("# A\n\npara text\n"));
        e->setCaretOffset(9);
        QCOMPARE(e->caret().block, 1);
        QCOMPARE(e->caret().offset, 4);
        QCOMPARE(e->caretOffset(), 9);
    }

    void unchangedFileRoundTrips()
    {
        const QString source = QStringLiteral("---\ntitle: t\n---\n\n# H\n\ntext  \nmore\n\n* a\n* b\n\n    code\n\n<div>x</div>\n");
        auto e = make(source);
        QCOMPARE(e->markdown(), source);
    }

    void imagePathFollowsRelativePreference()
    {
        auto e = make();
        e->setBaseDir(QStringLiteral("/tmp/docs"));
        e->setPreferRelativeImagePaths(false);
        e->insertImage(QStringLiteral("/tmp/docs/pic.png"));
        QCOMPARE(e->markdown(), QStringLiteral("![pic](/tmp/docs/pic.png)\n"));
        e->setMarkdown(QString());
        e->setPreferRelativeImagePaths(true);
        e->insertImage(QStringLiteral("/tmp/docs/pic.png"));
        QCOMPARE(e->markdown(), QStringLiteral("![pic](pic.png)\n"));
    }

    void imageZoomAndSize()
    {
        const qreal natural = renderedImageWidth(QStringLiteral("<img src=\"sample.png\" alt=\"s\">"));
        QCOMPARE(natural, 120.0);
        const qreal zoomed = renderedImageWidth(QStringLiteral("<img src=\"sample.png\" alt=\"s\" style=\"zoom:50%;\">"));
        QCOMPARE(zoomed, 60.0);
        const qreal wide = renderedImageWidth(QStringLiteral("<img src=\"sample.png\" alt=\"s\" width=\"40\">"));
        QCOMPARE(wide, 40.0);
        const qreal tall = renderedImageWidth(QStringLiteral("<img src=\"sample.png\" alt=\"s\" height=\"20\">"));
        QCOMPARE(tall, 30.0); // 120 * 20/80, the aspect kept
    }

    void editingCommands()
    {
        auto e = make(QStringLiteral("one two\n"));
        e->setCaret({0, 5});
        e->selectWord();
        QCOMPARE(e->selectedMarkdown(), QStringLiteral("two"));
        e->selectLine();
        QCOMPARE(e->selectedMarkdown(), QStringLiteral("one two"));
        e->setCaret({0, 0});
        e->deleteWord();
        QCOMPARE(e->markdown(), QStringLiteral(" two\n"));
        e->toggleComment();
        QVERIFY(e->markdown().contains(QStringLiteral("<!--")));
        e->setMarkdown(QStringLiteral("hello\n"));
        e->setCaret({0, 0}, {0, 5});
        e->toggleComment();
        QCOMPARE(e->markdown(), QStringLiteral("<!-- hello -->\n"));
        e->setCaret({0, 0}, {0, int(e->blocks().first().text.size())});
        e->toggleComment();
        QCOMPARE(e->markdown(), QStringLiteral("hello\n"));

        e->setMarkdown(QStringLiteral("hello\n"));
        e->insertAlert(QStringLiteral("NOTE"));
        QCOMPARE(e->markdown(), QStringLiteral("> [!NOTE]\n> hello\n"));
        e->insertAlert(QStringLiteral("TIP"));
        QVERIFY(e->markdown().startsWith(QStringLiteral("> [!TIP]\n")));

        e->setMarkdown(QStringLiteral("buy milk\n"));
        e->setTaskStatus(1);
        QCOMPARE(e->markdown(), QStringLiteral("- [x] buy milk\n"));
        e->setTaskStatus(0);
        QCOMPARE(e->markdown(), QStringLiteral("- [ ] buy milk\n"));
        e->setTaskStatus(-1);
        QCOMPARE(e->markdown(), QStringLiteral("- [x] buy milk\n"));

        e->setMarkdown(QStringLiteral("see [hi](http://example.com) now\n"));
        e->setCaret({0, 6});
        QCOMPARE(e->linkAddressAtCaret(), QStringLiteral("http://example.com"));
        e->removeLink();
        QCOMPARE(e->markdown(), QStringLiteral("see hi now\n"));
    }

    void quickOpenFilter()
    {
        const QList<QuickOpenCandidate> files = {
            {QStringLiteral("/doc/test.md"), true},
            {QStringLiteral("/doc/notes.md"), true},
            {QStringLiteral("/doc/readme.md"), false},
            {QStringLiteral("/other/draft.md"), false},
            {QStringLiteral("/doc/test.md"), false},
            {QStringLiteral("/doc/ab.md"), false},
            {QStringLiteral("/doc/a-b.md"), false},
        };
        const QList<QuickOpenMatch> all = filterQuickOpen(files, QString());
        QCOMPARE(all.size(), 6);
        QCOMPARE(all.at(0).name, QStringLiteral("test.md"));
        QVERIFY(all.at(0).recent);
        QCOMPARE(all.at(0).directory, QStringLiteral("doc/"));
        QCOMPARE(all.at(1).name, QStringLiteral("notes.md"));
        QCOMPARE(all.at(2).name, QStringLiteral("a-b.md"));
        QCOMPARE(all.at(3).name, QStringLiteral("ab.md"));

        const QList<QuickOpenMatch> exact = filterQuickOpen(files, QStringLiteral("TEST"));
        QCOMPARE(exact.first().name, QStringLiteral("test.md"));

        const QList<QuickOpenMatch> fuzzy = filterQuickOpen(files, QStringLiteral("nt"));
        QCOMPARE(fuzzy.first().name, QStringLiteral("notes.md"));

        const QList<QuickOpenMatch> substring = filterQuickOpen(files, QStringLiteral("ab"));
        QCOMPARE(substring.first().name, QStringLiteral("ab.md"));
        QCOMPARE(substring.at(1).name, QStringLiteral("a-b.md"));
        QVERIFY(substring.first().score > substring.at(1).score);

        QVERIFY(filterQuickOpen(files, QStringLiteral("zzz")).isEmpty());
    }

    void sourceModeStyle()
    {
        SourceEditor editor;
        editor.resize(1200, 700);
        editor.show();
        QString text;
        for (int i = 1; i <= 12; ++i)
            text += QStringLiteral("line %1\n").arg(i);
        text += QStringLiteral("# Hello\n\nplain\n\n`code`\n");
        editor.setMarkdown(text);
        QApplication::processEvents();
        QVERIFY(editor.document()->defaultFont().styleHint() != QFont::Monospace);
        QCOMPARE(editor.horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
        QWidget *gutter = editor.findChild<QWidget *>(QStringLiteral("sourceGutter"));
        QVERIFY(gutter);
        QVERIFY(gutter->width() >= 30);

        bool pink = false;
        bool monoHash = false;
        for (QTextBlock block = editor.document()->begin(); block != editor.document()->end(); block = block.next()) {
            if (!block.text().startsWith(QLatin1Char('#')))
                continue;
            for (const QTextLayout::FormatRange &range : block.layout()->formats()) {
                if (range.format.foreground().color() == QColor(0xd9, 0x4f, 0x8a))
                    pink = true;
                if (range.start == 0 && range.format.font().styleHint() == QFont::Monospace)
                    monoHash = true;
            }
        }
        QVERIFY(pink);
        QVERIFY(monoHash);

        editor.setCaretOffset(0);
        editor.selectWord();
        QCOMPARE(editor.textCursor().selectedText(), QStringLiteral("line"));
        editor.setCaretOffset(0);
        editor.toggleComment();
        QVERIFY(editor.toPlainText().startsWith(QStringLiteral("<!--  -->")));
    }

    void emptyAndPopulatedHeadingHeightsMatch()
    {
        for (const QString &themeName : EditorTheme::names()) {
            const EditorTheme theme = EditorTheme::byName(themeName);
            RenderContext context;
            context.theme = &theme;
            context.width = 700;
            for (int level = 1; level <= 6; ++level) {
                const QString prefix = QString(level, QLatin1Char('#')) + QLatin1Char(' ');
                Block emptyBlock{BlockKind::Heading, prefix};
                Block latinBlock{BlockKind::Heading, prefix + QStringLiteral("Heading Title")};
                Block cjkBlock{BlockKind::Heading, prefix + QStringLiteral("一级标题测试")};

                context.caret = int(emptyBlock.text.size());
                const auto emptyRender = renderBlock(emptyBlock, context);
                context.caret = int(latinBlock.text.size());
                const auto latinRender = renderBlock(latinBlock, context);
                context.caret = int(cjkBlock.text.size());
                const auto cjkRender = renderBlock(cjkBlock, context);

                QCOMPARE(emptyRender->height, latinRender->height);
                QCOMPARE(emptyRender->height, cjkRender->height);

                const QRectF emptyCaret = emptyRender->caretRect(int(emptyBlock.text.size()));
                const QRectF latinCaret = latinRender->caretRect(int(latinBlock.text.size()));
                QCOMPARE(emptyCaret.height(), latinCaret.height());
                QCOMPARE(emptyCaret.top(), latinCaret.top());
            }
        }

        // Interactive typing check: "# " immediately reports H1 ImFont and taller caret than plain text.
        auto e = make();
        const QWidget *widget = e.get();
        const QRect plainCaret = widget->inputMethodQuery(Qt::ImCursorRectangle).toRect();
        type(*e, QStringLiteral("# "));
        const QRect emptyH1Caret = widget->inputMethodQuery(Qt::ImCursorRectangle).toRect();
        QVERIFY(emptyH1Caret.height() > plainCaret.height());
        const QFont imFont = widget->inputMethodQuery(Qt::ImFont).value<QFont>();
        QCOMPARE(imFont.pixelSize(), e->theme().headingFont(1, 1.0).pixelSize());
        type(*e, QStringLiteral("Title"));
        const QRect filledH1Caret = widget->inputMethodQuery(Qt::ImCursorRectangle).toRect();
        QCOMPARE(emptyH1Caret.height(), filledH1Caret.height());
        QCOMPARE(emptyH1Caret.top(), filledH1Caret.top());
    }
};

QTEST_MAIN(TestEditor)
#include "tst_editor.moc"
