#include "Exporter.h"
#include "FindBar.h"
#include "InWindowDialog.h"
#include "MainWindow.h"
#include "MarkdownEditor.h"
#include "PreferencesPage.h"
#include "QuickOpen.h"
#include "Settings.h"
#include "SourceEditor.h"
#include "WordCountPopover.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QMenu>
#include <QMenuBar>
#include <QStringDecoder>
#include <QToolButton>
#include <QWidgetAction>
#include <QListWidget>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QLineEdit>
#include <QTimer>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>

using namespace ot;

namespace {

void writeFile(const QString &path, const QString &text)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(text.toUtf8());
}

void triggerAction(QWidget &window, const QString &text)
{
    for (QAction *action : window.findChildren<QAction *>()) {
        if (action->text().remove(QLatin1Char('&')).section(QLatin1Char('\t'), 0, 0) == text) {
            action->trigger();
            return;
        }
    }
    QFAIL(qPrintable(QStringLiteral("no action ") + text));
}

} // namespace

/// The window around the editor: preferences, menus, the sidebar.
class TestApp : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Never touch the user's own settings.
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("open-typora-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_app"));
        QSettings().clear();
        QVERIFY(QSettings().fileName().contains(QLatin1String("qttest")));
    }

    void cleanupTestCase() { QSettings().clear(); }

    void settingsDefaults()
    {
        Settings &settings = Settings::instance();
        QCOMPARE(settings.text(pref::Theme), QStringLiteral("Github"));
        QCOMPARE(settings.number(pref::ReadingSpeed), 382);
        QCOMPARE(settings.flag(pref::StatusBar), true);
        QCOMPARE(settings.text(pref::LineEnding), QStringLiteral("lf"));
        // Every key is defined once.
        QSet<QString> keys;
        for (const Settings::Definition &d : Settings::definitions()) {
            QVERIFY2(!keys.contains(QString::fromLatin1(d.key)), d.key);
            keys.insert(QString::fromLatin1(d.key));
        }
    }

    void settingsPersist()
    {
        Settings &settings = Settings::instance();
        QSignalSpy spy(&settings, &Settings::changed);
        settings.setValue(pref::ReadingSpeed, 250);
        settings.setValue(pref::ImageInsert, QStringLiteral("assets"));
        settings.setValue(pref::ReadingSpeed, 250); // unchanged: no signal
        QCOMPARE(spy.count(), 2);
        QCOMPARE(spy.at(0).at(0).toString(), QString::fromLatin1(pref::ReadingSpeed));
        QSettings().sync();
        // Read back as a new process would: through QSettings, from the file.
        QSettings fresh;
        QCOMPARE(fresh.value(QLatin1StringView(pref::ReadingSpeed)).toInt(), 250);
        QCOMPARE(settings.number(pref::ReadingSpeed), 250);
        QCOMPARE(settings.text(pref::ImageInsert), QStringLiteral("assets"));
        settings.reset(pref::ReadingSpeed);
        QCOMPARE(settings.number(pref::ReadingSpeed), 382);
        QVERIFY(!QSettings().contains(QLatin1StringView(pref::ReadingSpeed)));
        settings.reset(pref::ImageInsert);
    }

    void settingsNotices()
    {
        Settings &settings = Settings::instance();
        settings.setNoticeHidden(QStringLiteral("focus"), true);
        QVERIFY(settings.isNoticeHidden(QStringLiteral("focus")));
        settings.resetNotices();
        QVERIFY(!settings.isNoticeHidden(QStringLiteral("focus")));
    }

    void windowAppliesSettings()
    {
        auto *window = new MainWindow;
        Settings &settings = Settings::instance();
        settings.setValue(pref::Theme, QStringLiteral("Night"));
        QCOMPARE(window->editor()->theme().name, QStringLiteral("Night"));
        settings.setValue(pref::FontSizeAuto, false);
        settings.setValue(pref::FontSize, 20);
        QCOMPARE(window->editor()->theme().fontSize, 20.0);
        settings.reset(pref::FontSizeAuto);
        settings.reset(pref::FontSize);
        settings.reset(pref::Theme);
        QCOMPARE(window->editor()->theme().name, QStringLiteral("Github"));
        QCOMPARE(window->editor()->theme().fontSize, 16.0);
        delete window;
    }

    void preferencesPage()
    {
        MainWindow window;
        triggerAction(window, QStringLiteral("Preferences..."));
        auto *page = window.findChild<PreferencesPage *>();
        QVERIFY(page);
        QVERIFY(page->isVisibleTo(&window));
        QCOMPARE(page->paneTitles(), (QStringList{QStringLiteral("Files"), QStringLiteral("Editor"),
                                                  QStringLiteral("Image"), QStringLiteral("Markdown"),
                                                  QStringLiteral("Export"), QStringLiteral("Appearance"),
                                                  QStringLiteral("General")}));

        // A check box writes its setting at once, and the window follows.
        QCheckBox *status = nullptr;
        for (QCheckBox *box : page->findChildren<QCheckBox *>()) {
            if (box->text() == QLatin1String("Show status bar"))
                status = box;
        }
        QVERIFY(status);
        QVERIFY(status->isChecked());
        status->click();
        QCOMPARE(Settings::instance().flag(pref::StatusBar), false);
        QVERIFY(window.findChild<QWidget *>(QStringLiteral("footer"))->isHidden());
        // ... and follows the setting when it changes elsewhere.
        Settings::instance().reset(pref::StatusBar);
        QVERIFY(status->isChecked());
        QVERIFY(!window.findChild<QWidget *>(QStringLiteral("footer"))->isHidden());

        // Auto Numbering Math Equations is wired to the editor.
        QComboBox *mathNum = nullptr;
        for (QComboBox *combo : page->findChildren<QComboBox *>()) {
            if (combo->itemText(0) == QLatin1String("No Automatic Equation Numbering"))
                mathNum = combo;
        }
        QVERIFY(mathNum);
        QVERIFY(mathNum->isEnabled());
        QCOMPARE(mathNum->currentIndex(), 0);
        QVERIFY(!window.editor()->autoNumberMath());
        Settings::instance().setValue(pref::MathNumbering, true);
        QCOMPARE(mathNum->currentIndex(), 1);
        QVERIFY(window.editor()->autoNumberMath());
        Settings::instance().reset(pref::MathNumbering);
        QCOMPARE(mathNum->currentIndex(), 0);
        QVERIFY(!window.editor()->autoNumberMath());

        // Searching leaves the panes that match.
        page->search(QStringLiteral("reading speed"));
        QCOMPARE(page->currentPane(), QStringLiteral("Appearance"));
        auto *nav = page->findChild<QListWidget *>(QStringLiteral("prefsNav"));
        int shown = 0;
        for (int i = 0; i < nav->count(); ++i)
            shown += nav->item(i)->isHidden() ? 0 : 1;
        QCOMPARE(shown, 1);
        page->search(QString());

        QTest::keyClick(page, Qt::Key_Escape);
        QVERIFY(!page->isVisibleTo(&window));
    }

    void imageRules()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath(QStringLiteral("elsewhere"));
        const QString picture = dir.filePath(QStringLiteral("elsewhere/pic one.png"));
        QImage image(4, 4, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(picture));
        const QString document = dir.filePath(QStringLiteral("notes.md"));
        writeFile(document, QStringLiteral("text\n"));

        Settings &settings = Settings::instance();
        settings.setValue(pref::ImageInsert, QStringLiteral("named"));
        settings.setValue(pref::ImageDotSlash, true);
        MainWindow window;
        QVERIFY(window.openFile(document));
        window.editor()->setCaret({0, 4});
        window.editor()->insertImage(picture);
        // Copied into ./notes.assets and written relative to the document.
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("notes.assets/pic one.png"))));
        QVERIFY2(window.editor()->markdown().contains(QStringLiteral("./notes.assets/pic")),
                 qPrintable(window.editor()->markdown()));

        // Without a rule the picture stays where it is.
        settings.setValue(pref::ImageInsert, QStringLiteral("none"));
        window.editor()->insertImage(picture);
        QVERIFY(window.editor()->markdown().contains(QStringLiteral("./elsewhere/pic")));
        // With relative paths off, and nothing copied, the path stays absolute.
        settings.setValue(pref::ImageRelative, false);
        window.editor()->setMarkdown(QStringLiteral("x\n"));
        window.editor()->setCaret({0, 1});
        window.editor()->insertImage(picture);
        QVERIFY(window.editor()->markdown().contains(QFileInfo(picture).absolutePath()));
        QVERIFY(window.editor()->markdown().contains(QStringLiteral("pic%20one.png")));
        QVERIFY(!window.editor()->markdown().contains(QStringLiteral("./")));
        settings.reset(pref::ImageInsert);
        settings.reset(pref::ImageDotSlash);
        settings.reset(pref::ImageRelative);
    }

    void lineEndingsKept()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("windows.md"));
        writeFile(path, QStringLiteral("# Title\r\n\r\nline\r\n"));
        MainWindow window;
        QVERIFY(window.openFile(path));
        window.editor()->setCaret({1, 4});
        window.editor()->typeText(QStringLiteral("s"));
        triggerAction(window, QStringLiteral("Save"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("# Title\r\n\r\nlines\r\n"));
    }

    void exportOptions()
    {
        const QList<Block> blocks = blocksFromMarkdown(QStringLiteral("# One\n\ntext\n\n# Two\n\n## Two a\n\n# Three\n"));
        HtmlOptions unstyled;
        unstyled.styled = false;
        const QString plain = exportToHtml(blocks, EditorTheme::github(), QStringLiteral("t"), QString(), unstyled);
        QVERIFY(!plain.contains(QLatin1String("<style")));
        QVERIFY(plain.contains(QLatin1String("<h1 id=\"one\">One</h1>")));
        HtmlOptions options;
        options.outline = true;
        options.head = QStringLiteral("<meta name=\"x\">");
        const QString styled = exportToHtml(blocks, EditorTheme::github(), QStringLiteral("t"), QString(), options);
        QVERIFY(styled.contains(QLatin1String("<style")));
        QVERIFY(styled.contains(QLatin1String("<nav class=\"outline\">")));
        QVERIFY(styled.contains(QLatin1String("<a href=\"#two-a\">Two a</a>")));
        QVERIFY(styled.indexOf(QLatin1String("<meta name=\"x\">")) < styled.indexOf(QLatin1String("</head>")));

        // Each top heading on its own page.
        MarkdownEditor editor;
        editor.resize(800, 600);
        editor.setMarkdown(QStringLiteral("# One\n\ntext\n\n# Two\n\n## Two a\n\n# Three\n"));
        QTemporaryDir dir;
        const auto pages = [&](bool breaks) {
            const QString path = dir.filePath(QStringLiteral("out.pdf"));
            {
                QPdfWriter writer(path);
                PrintOptions print;
                print.pageBreakOnTopHeadings = breaks;
                print.footer = QStringLiteral("${pageNo} / ${pageCount}");
                if (!printDocument(&editor, &writer, EditorTheme::github(), print))
                    return -1;
            }
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly))
                return -1;
            const QByteArray pdf = file.readAll();
            static const QRegularExpression count(QStringLiteral("/Count (\\d+)"));
            return count.match(QString::fromLatin1(pdf)).captured(1).toInt();
        };
        QCOMPARE(pages(false), 1);
        QCOMPARE(pages(true), 3);
        PrintOptions print;
        print.title = QStringLiteral("Doc");
        QCOMPARE(expandPageText(QStringLiteral("${title} ${pageNo}/${pageCount}"), print, 2, 5), QStringLiteral("Doc 2/5"));
    }

    void contextMenus_data()
    {
        QTest::addColumn<QString>("needle");
        QTest::addColumn<QStringList>("expected");
        QTest::addColumn<QStringList>("absent");
        QTest::addColumn<QStringList>("buttons");
        const QStringList edit{QStringLiteral("cut"), QStringLiteral("copy"), QStringLiteral("paste"), QStringLiteral("delete")};
        const QStringList inline_{QStringLiteral("bold"), QStringLiteral("italic"), QStringLiteral("code"), QStringLiteral("link")};
        const QStringList blocks{QStringLiteral("quote"), QStringLiteral("ordered"), QStringLiteral("bullets"), QStringLiteral("task")};
        QTest::newRow("paragraph") << QStringLiteral("plain words")
                                   << QStringList{QStringLiteral("Copy / Paste As…"), QStringLiteral("Paragraph"), QStringLiteral("Insert")}
                                   << QStringList{QStringLiteral("Copy Code Content"), QStringLiteral("Zoom Image")}
                                   << edit + inline_ + blocks;
        QTest::newRow("heading") << QStringLiteral("Second")
                                 << QStringList{QStringLiteral("Heading 2"), QStringLiteral("Insert")}
                                 << QStringList{QStringLiteral("Paragraph")} << edit + inline_ + blocks;
        QTest::newRow("code") << QStringLiteral("print")
                              << QStringList{QStringLiteral("Copy Code Content"), QStringLiteral("Code Fences")}
                              << QStringList{QStringLiteral("Paragraph")} << edit + blocks;
        QTest::newRow("math") << QStringLiteral("frac")
                              << QStringList{QStringLiteral("Edit\tClick"), QStringLiteral("Save Math As…"),
                                             QStringLiteral("Math Block")}
                              << QStringList{QStringLiteral("Paragraph")} << edit + inline_;
        QTest::newRow("list") << QStringLiteral("item one")
                              << QStringList{QStringLiteral("Paragraph")} << QStringList{}
                              << edit + inline_ + blocks + QStringList{QStringLiteral("outdent"), QStringLiteral("indent")};
        QTest::newRow("image") << QStringLiteral("![pic]")
                               << QStringList{QStringLiteral("Open Image Location…"), QStringLiteral("Copy Image to…"),
                                              QStringLiteral("Rename or Move Image to…"), QStringLiteral("Zoom Image"),
                                              QStringLiteral("Switch Image Syntax"), QStringLiteral("Delete Image File"),
                                              QStringLiteral("Copy Image Content"), QStringLiteral("Save Image As…")}
                               << QStringList{} << edit + inline_ + blocks;
        QTest::newRow("table") << QStringLiteral("cell")
                               << QStringList{QStringLiteral("Table"), QStringLiteral("Insert")}
                               << QStringList{QStringLiteral("Paragraph")} << edit + inline_ + blocks;
    }

    void contextMenus()
    {
        QFETCH(QString, needle);
        QFETCH(QStringList, expected);
        QFETCH(QStringList, absent);
        QFETCH(QStringList, buttons);
        QTemporaryDir dir;
        QImage picture(8, 8, QImage::Format_RGB32);
        picture.fill(Qt::blue);
        QVERIFY(picture.save(dir.filePath(QStringLiteral("pic.png"))));
        const QString path = dir.filePath(QStringLiteral("menus.md"));
        writeFile(path, QStringLiteral("plain words\n\n## Second\n\n```python\nprint(1)\n```\n\n$$\n\\frac{1}{2}\n$$\n\n"
                                       "- item one\n- item two\n\n![pic](pic.png)\n\n| a | b |\n|---|---|\n| cell | x |\n"));
        MainWindow window;
        window.resize(1000, 800);
        QVERIFY(window.openFile(path));
        MarkdownEditor *e = window.editor();
        int block = -1;
        for (int i = 0; i < e->blocks().size(); ++i) {
            if (e->blocks()[i].text.contains(needle))
                block = i;
        }
        QVERIFY(block >= 0);
        e->setCaret({block, int(e->blocks()[block].text.indexOf(needle)) + 1});

        QStringList texts;
        QStringList buttonNames;
        QTimer::singleShot(0, &window, [&] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu)
                return;
            for (QAction *action : menu->actions()) {
                if (auto *widget = qobject_cast<QWidgetAction *>(action)) {
                    for (QToolButton *button : widget->defaultWidget()->findChildren<QToolButton *>())
                        buttonNames.append(button->objectName());
                } else if (!action->isSeparator()) {
                    texts.append(action->text());
                }
            }
            menu->close();
        });
        QContextMenuEvent event(QContextMenuEvent::Keyboard, QPoint(10, 10), e->mapToGlobal(QPoint(10, 10)));
        QApplication::sendEvent(e, &event);
        for (const QString &text : expected)
            QVERIFY2(texts.contains(text), qPrintable(text + QStringLiteral(" not in ") + texts.join(QLatin1String(", "))));
        for (const QString &text : absent)
            QVERIFY2(!texts.contains(text), qPrintable(text));
        QCOMPARE(buttonNames, buttons);
        // No mnemonics: Typora shows none.
        for (const QString &text : texts)
            QVERIFY2(!text.contains(QLatin1Char('&')), qPrintable(text));
    }

    void contextMenuImageZoom()
    {
        MainWindow window;
        window.resize(1000, 800);
        MarkdownEditor *e = window.editor();
        e->setMarkdown(QStringLiteral("before ![pic](pic.png) after\n"));
        e->setCaret({0, 9});
        const auto run = [&](const QString &submenu, const QString &item) {
            QTimer::singleShot(0, &window, [&] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                QVERIFY(menu);
                for (QAction *action : menu->actions()) {
                    if (action->menu() && action->text() == submenu) {
                        for (QAction *inner : action->menu()->actions()) {
                            if (inner->text().startsWith(item))
                                inner->trigger();
                        }
                    }
                }
                menu->close();
            });
            QContextMenuEvent event(QContextMenuEvent::Keyboard, QPoint(10, 10), e->mapToGlobal(QPoint(10, 10)));
            QApplication::sendEvent(e, &event);
        };
        run(QStringLiteral("Zoom Image"), QStringLiteral("Zoom 50%"));
        QCOMPARE(e->markdown(), QStringLiteral("before <img src=\"pic.png\" alt=\"pic\" style=\"zoom:50%;\" /> after\n"));
        e->setCaret({0, 9});
        run(QStringLiteral("Switch Image Syntax"), QStringLiteral("Markdown"));
        QCOMPARE(e->markdown(), QStringLiteral("before ![pic](pic.png) after\n"));
    }

    void findBarCounter()
    {
        MainWindow window;
        window.show();
        window.editor()->setMarkdown(QStringLiteral("one two one\n\nthree one\n"));
        window.editor()->setCaret({0, 0});
        triggerAction(window, QStringLiteral("Find..."));
        auto *bar = window.findChild<FindBar *>();
        QVERIFY(bar);
        bar->findChild<QLineEdit *>(QStringLiteral("findField"))->setText(QStringLiteral("one"));
        QCOMPARE(bar->counterText(), QStringLiteral("3"));
        bar->next();
        QCOMPARE(bar->counterText(), QStringLiteral("1 / 3"));
        bar->next();
        bar->next();
        QCOMPARE(bar->counterText(), QStringLiteral("3 / 3"));
        QVERIFY(!bar->isReplacing());
    }

    void wordCountPopover()
    {
        Settings::instance().setValue(pref::ReadingSpeed, 2);
        MainWindow window;
        window.show();
        window.editor()->setMarkdown(QStringLiteral("one two three\n\nfour five\n"));
        window.editor()->setCaret({0, 7}, {0, 0}); // "one two"
        triggerAction(window, QStringLiteral("Toggle Word Count Popover"));
        auto *popover = window.findChild<WordCountPopover *>();
        QVERIFY(popover);
        QVERIFY(popover->isVisible());
        QCOMPARE(popover->value(QStringLiteral("Words")), QStringLiteral("5"));
        QCOMPARE(popover->value(QStringLiteral("Minutes")), QStringLiteral("3")); // 5 words at 2 a minute
        QCOMPARE(popover->value(QStringLiteral("Words"), true), QStringLiteral("2"));
        triggerAction(window, QStringLiteral("Toggle Word Count Popover"));
        QVERIFY(!popover->isVisible());
        Settings::instance().reset(pref::ReadingSpeed);
    }

    void insertTableDialog()
    {
        MainWindow window;
        window.editor()->setMarkdown(QString());
        QTimer::singleShot(0, &window, [&window] {
            InWindowDialog *dialog = InWindowDialog::current(&window);
            QVERIFY(dialog);
            const QList<QLineEdit *> fields = dialog->findChildren<QLineEdit *>();
            QCOMPARE(fields.size(), 2);
            fields[0]->setText(QStringLiteral("2")); // columns
            fields[1]->setText(QStringLiteral("3")); // rows, the header among them
            dialog->done(1);
        });
        triggerAction(window, QStringLiteral("Insert Table..."));
        const QString markdown = window.editor()->markdown();
        QCOMPARE(markdown.count(QLatin1Char('\n')), 4); // header, delimiter and two rows
        QCOMPARE(markdown.section(QLatin1Char('\n'), 0, 0).count(QLatin1Char('|')), 3);
        QVERIFY(!InWindowDialog::current(&window));
    }

    void outlineFollowsCaret()
    {
        MainWindow window;
        QString markdown;
        for (int i = 0; i < 3000; ++i)
            markdown += QStringLiteral("# Part %1\n\ntext\n\n## Section %1\n\nmore\n\n").arg(i);
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("long.md"));
        writeFile(path, markdown);
        QVERIFY(window.openFile(path));
        MarkdownEditor *e = window.editor();
        auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("outline"));
        QVERIFY(outline);

        e->setCaret({4 * 1234 + 3, 0}); // the paragraph under "Section 1234"
        QVERIFY(outline->currentItem());
        QCOMPARE(outline->currentItem()->text(0), QStringLiteral("Section 1234"));
        e->setCaret({4 * 2000, 0}); // the heading itself
        QCOMPARE(outline->currentItem()->text(0), QStringLiteral("Part 2000"));

        // Moving about under one heading keeps it selected; the lookup is a
        // binary search, so there is no timing to test here.
        for (int i = 0; i < 16; ++i)
            e->setCaret({8000 + i, 0});
        QCOMPARE(outline->currentItem()->text(0), QStringLiteral("Section 2003"));
    }

    void menusMatchTyporaSet()
    {
        MainWindow window;
        QStringList view;
        QMenu *viewMenu = nullptr;
        bool autoSave = false;
        for (QAction *top : window.menuBar()->actions()) {
            if (!top->menu())
                continue;
            const QString title = top->text().remove(QLatin1Char('&'));
            if (title == QLatin1String("View")) {
                viewMenu = top->menu();
                for (QAction *action : top->menu()->actions()) {
                    if (!action->isSeparator())
                        view.append(action->text().remove(QLatin1Char('&')).section(QLatin1Char('\t'), 0, 0));
                }
            }
            const auto walk = [&](auto &&self, QMenu *menu) -> void {
                for (QAction *action : menu->actions()) {
                    if (action->text().remove(QLatin1Char('&')).contains(QLatin1String("Auto Save")))
                        autoSave = true;
                    if (action->menu())
                        self(self, action->menu());
                }
            };
            walk(walk, top->menu());
        }
        QVERIFY(!autoSave);
        QCOMPARE(view.indexOf(QStringLiteral("Show Sidebar")) < view.indexOf(QStringLiteral("Source Code Mode")), true);
        QVERIFY(view.contains(QStringLiteral("Always on Top")));
        QVERIFY(view.contains(QStringLiteral("Switch Between Opened Documents")));

        window.editor()->setMarkdown(QStringLiteral("hello\n"));
        window.editor()->setCaret({0, 0}, {0, 5});
        triggerAction(window, QStringLiteral("Comment"));
        QCOMPARE(window.editor()->markdown(), QStringLiteral("<!-- hello -->\n"));
        window.editor()->setMarkdown(QStringLiteral("hello\n"));
        triggerAction(window, QStringLiteral("NOTE"));
        QVERIFY(window.editor()->markdown().contains(QStringLiteral("> [!NOTE]")));
        QVERIFY(window.editor()->markdown().contains(QStringLiteral("> hello")));

        window.editor()->setMarkdown(QStringLiteral("buy milk\n"));
        triggerAction(window, QStringLiteral("Checked"));
        QCOMPARE(window.editor()->markdown(), QStringLiteral("- [x] buy milk\n"));

        window.editor()->setMarkdown(QStringLiteral("see [hi](http://example.com) now\n"));
        window.editor()->setCaret({0, 6});
        triggerAction(window, QStringLiteral("Copy Address"));
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("http://example.com"));
        triggerAction(window, QStringLiteral("Remove Link"));
        QCOMPARE(window.editor()->markdown(), QStringLiteral("see hi now\n"));
        Q_UNUSED(viewMenu);
    }

    void lineEndingFromMenu()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("endings.md"));
        writeFile(path, QStringLiteral("a\n"));
        MainWindow window;
        QVERIFY(window.openFile(path));
        triggerAction(window, QStringLiteral("CRLF"));
        triggerAction(window, QStringLiteral("Save"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("a\r\n"));
    }

    void reopenEncoding()
    {
        QStringEncoder encoder(QStringLiteral("GBK"));
        QVERIFY(encoder.isValid());
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("zh.md"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray bytes = encoder.encode(QStringLiteral("中文\n"));
        file.write(bytes);
        file.close();
        MainWindow window;
        QVERIFY(window.openFile(path));
        QVERIFY(!window.editor()->markdown().contains(QStringLiteral("中文")));
        triggerAction(window, QStringLiteral("GBK"));
        QVERIFY(window.editor()->markdown().contains(QStringLiteral("中文")));
        triggerAction(window, QStringLiteral("Save"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
    }

    void fileThatIsNotUtf8SavesBackUnchanged()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("latin.md"));
        const QByteArray bytes("caf\xE9\n");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(bytes);
        file.close();
        MainWindow window;
        QVERIFY(window.openFile(path));
        QCOMPARE(window.editor()->markdown(), QStringLiteral("caf\u00E9\n"));
        triggerAction(window, QStringLiteral("Save"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
    }

    void deleteConfirmsBeforeTrashing()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("gone.md"));
        writeFile(path, QStringLiteral("x\n"));
        MainWindow window;
        window.show();
        QVERIFY(window.openFile(path));
        QTimer::singleShot(0, &window, [&window] {
            InWindowDialog *dialog = InWindowDialog::current(&window);
            QVERIFY(dialog);
            dialog->done(0); // Cancel
        });
        triggerAction(window, QStringLiteral("Delete..."));
        QVERIFY(QFileInfo::exists(path));
        QCOMPARE(window.filePath(), path);
    }

    void moveToTrashRemovesTheFile()
    {
        // Test mode points the trash at a throwaway data dir, where the move
        // can fail. The real location is the desktop's trash.
        const bool testMode = QStandardPaths::isTestModeEnabled();
        QStandardPaths::setTestModeEnabled(false);
        const QString folder = QDir::home().filePath(QStringLiteral(".cache/open-typora-tests"));
        QDir().mkpath(folder);
        const QString path = QDir(folder).filePath(QStringLiteral("gone.md"));
        writeFile(path, QStringLiteral("x\n"));
        const bool ok = QFile::moveToTrash(path);
        QStandardPaths::setTestModeEnabled(testMode);
        QVERIFY(ok);
        QVERIFY(!QFileInfo::exists(path));
        QDir(folder).removeRecursively();
    }

    void quickOpenListsFolder()
    {
        QTemporaryDir dir;
        writeFile(dir.filePath(QStringLiteral("alpha.md")), QStringLiteral("a\n"));
        writeFile(dir.filePath(QStringLiteral("beta.md")), QStringLiteral("b\n"));
        MainWindow window;
        window.show();
        window.openPath(dir.path());
        triggerAction(window, QStringLiteral("Open Quickly..."));
        auto *popup = window.findChild<QuickOpenPopup *>();
        QVERIFY(popup);
        QVERIFY(popup->isVisible());
        auto *query = popup->findChild<QLineEdit *>(QStringLiteral("quickOpenQuery"));
        auto *list = popup->findChild<QListWidget *>(QStringLiteral("quickOpenList"));
        QVERIFY(query);
        QVERIFY(list);
        QVERIFY(list->count() >= 2);
        query->setText(QStringLiteral("alp"));
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), QStringLiteral("alpha.md"));
        popup->hide();
    }

    void sourceModeHidesSidebarAndKeepsCaret()
    {
        Settings::instance().setValue(pref::Sidebar, true);
        MainWindow window;
        window.show();
        window.editor()->setMarkdown(QStringLiteral("# Title\n\nhello world\n"));
        window.editor()->setCaretOffset(12);
        const int offset = window.editor()->caretOffset();
        auto *sidebar = window.findChild<QWidget *>(QStringLiteral("sidebar"));
        QVERIFY(sidebar->isVisible());
        triggerAction(window, QStringLiteral("Source Code Mode"));
        QVERIFY(window.isSourceMode());
        QVERIFY(!sidebar->isVisible());
        auto *source = window.findChild<SourceEditor *>(QStringLiteral("sourceEditor"));
        QVERIFY(source);
        QCOMPARE(source->caretOffset(), offset);
        auto *exit = window.findChild<QToolButton *>(QStringLiteral("exitSource"));
        QVERIFY(exit);
        QVERIFY(exit->isVisible());
        exit->click();
        QVERIFY(!window.isSourceMode());
        QCOMPARE(window.editor()->caretOffset(), offset);
        QVERIFY(sidebar->isVisible());
    }

    void alwaysOnTopAndCycle()
    {
        MainWindow first;
        MainWindow second;
        first.show();
        second.show();
        triggerAction(first, QStringLiteral("Always on Top"));
        QVERIFY(first.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
        // Offscreen has no active window to report; cycling must still run.
        triggerAction(first, QStringLiteral("Switch Between Opened Documents"));
        QVERIFY(second.isVisible());
    }

    void openPathAcceptsLocalAndFileUri()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString file = dir.filePath(QStringLiteral("My Note.md"));
        {
            QFile out(file);
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write("# Hello Markdown\n");
        }
        MainWindow viaPath;
        viaPath.openPath(file);
        QCOMPARE(viaPath.filePath(), QFileInfo(file).absoluteFilePath());
        QVERIFY(viaPath.editor()->markdown().contains(QStringLiteral("Hello Markdown")));

        MainWindow viaUri;
        viaUri.openPath(QUrl::fromLocalFile(file).toString());
        QCOMPARE(viaUri.filePath(), QFileInfo(file).absoluteFilePath());
        QVERIFY(viaUri.editor()->markdown().contains(QStringLiteral("Hello Markdown")));
    }

    void noHelpMenuInMenuBar()
    {
        MainWindow window;
        QStringList titles;
        for (QAction *top : window.menuBar()->actions()) {
            if (top->menu())
                titles.append(top->text().remove(QLatin1Char('&')));
        }
        QCOMPARE(titles,
                 (QStringList{QStringLiteral("File"), QStringLiteral("Edit"), QStringLiteral("Paragraph"),
                              QStringLiteral("Format"), QStringLiteral("View"), QStringLiteral("Themes")}));
    }

    void sidebarFileTreeContextMenu()
    {
        const auto actionNamed = [](const QMenu &menu, const QString &label) -> QAction * {
            for (QAction *a : menu.actions()) {
                if (!a->isSeparator() && a->text().remove(QLatin1Char('&')) == label)
                    return a;
            }
            return nullptr;
        };

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MainWindow window;
        window.show();
        window.openPath(dir.path());

        // Root folder menu: create/reveal/copy actions, no rename/delete/open-in-new-window.
        QMenu rootMenu;
        window.fillFileTreeContextMenu(&rootMenu, dir.path());
        QVERIFY(!actionNamed(rootMenu, QStringLiteral("Open in New Window")));
        QVERIFY(actionNamed(rootMenu, QStringLiteral("New File...")));
        QVERIFY(actionNamed(rootMenu, QStringLiteral("New Folder...")));
        QVERIFY(actionNamed(rootMenu, QStringLiteral("Copy File Path")));
        QVERIFY(actionNamed(rootMenu, QStringLiteral("Open File Location")));
        QVERIFY(!actionNamed(rootMenu, QStringLiteral("Rename...")));
        QVERIFY(!actionNamed(rootMenu, QStringLiteral("Delete...")));

        // Create a subfolder via New Folder...
        QTimer::singleShot(0, &window, [&window] {
            InWindowDialog *dialog = InWindowDialog::current(&window);
            QVERIFY(dialog);
            auto *edit = dialog->findChild<QLineEdit *>();
            QVERIFY(edit);
            edit->setText(QStringLiteral("notes"));
            dialog->done(1);
        });
        actionNamed(rootMenu, QStringLiteral("New Folder..."))->trigger();
        const QString subDir = dir.filePath(QStringLiteral("notes"));
        QVERIFY(QFileInfo(subDir).isDir());

        // Create a new file inside the subfolder via New File...
        QMenu subMenu;
        window.fillFileTreeContextMenu(&subMenu, subDir);
        QVERIFY(actionNamed(subMenu, QStringLiteral("Rename...")));
        QVERIFY(actionNamed(subMenu, QStringLiteral("Delete...")));
        QTimer::singleShot(0, &window, [&window] {
            InWindowDialog *dialog = InWindowDialog::current(&window);
            QVERIFY(dialog);
            auto *edit = dialog->findChild<QLineEdit *>();
            QVERIFY(edit);
            edit->setText(QStringLiteral("draft"));
            dialog->done(1);
        });
        actionNamed(subMenu, QStringLiteral("New File..."))->trigger();
        const QString draftPath = QDir(subDir).filePath(QStringLiteral("draft.md"));
        QVERIFY(QFileInfo(draftPath).isFile());
        QCOMPARE(window.filePath(), QFileInfo(draftPath).absoluteFilePath());

        // File menu: includes Open in New Window, Copy File Path, Rename..., Delete...
        QMenu fileMenu;
        window.fillFileTreeContextMenu(&fileMenu, draftPath);
        QVERIFY(actionNamed(fileMenu, QStringLiteral("Open in New Window")));
        actionNamed(fileMenu, QStringLiteral("Copy File Path"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QDir::toNativeSeparators(QFileInfo(draftPath).absoluteFilePath()));

        // Renaming the open file updates disk and window.filePath().
        QTimer::singleShot(0, &window, [&window] {
            InWindowDialog *dialog = InWindowDialog::current(&window);
            QVERIFY(dialog);
            auto *edit = dialog->findChild<QLineEdit *>();
            QVERIFY(edit);
            edit->setText(QStringLiteral("renamed.md"));
            dialog->done(1);
        });
        actionNamed(fileMenu, QStringLiteral("Rename..."))->trigger();
        const QString renamedPath = QDir(subDir).filePath(QStringLiteral("renamed.md"));
        QVERIFY(!QFileInfo::exists(draftPath));
        QVERIFY(QFileInfo::exists(renamedPath));
        QCOMPARE(window.filePath(), QFileInfo(renamedPath).absoluteFilePath());

        // Renaming the parent folder updates window.filePath() for the open child file too.
        QTimer::singleShot(0, &window, [&window] {
            InWindowDialog *dialog = InWindowDialog::current(&window);
            QVERIFY(dialog);
            auto *edit = dialog->findChild<QLineEdit *>();
            QVERIFY(edit);
            edit->setText(QStringLiteral("archive"));
            dialog->done(1);
        });
        actionNamed(subMenu, QStringLiteral("Rename..."))->trigger();
        const QString archivedFile = dir.filePath(QStringLiteral("archive/renamed.md"));
        QVERIFY(QFileInfo::exists(archivedFile));
        QCOMPARE(window.filePath(), QFileInfo(archivedFile).absoluteFilePath());
    }
};

QTEST_MAIN(TestApp)
#include "tst_app.moc"
