#include "MainWindow.h"

#include "FindBar.h"
#include "Highlighter.h"
#include "Settings.h"
#include "SourceEditor.h"

#include <QActionGroup>
#include <QApplication>
#include <QFileDialog>
#include <QMenuBar>

namespace ot {

// ---- Menus -------------------------------------------------------------------------------

void MainWindow::buildMenus()
{
    QMenuBar *bar = menuBar();
    MarkdownEditor *e = m_editor;
    // Commands that change the document go to whichever view is showing; in
    // source mode the formatted view is brought up to date first.
    const auto rich = [this](std::function<void()> slot) {
        return [this, slot] {
            if (isSourceMode())
                setSourceMode(false);
            slot();
        };
    };

    QMenu *file = bar->addMenu(tr("&File"));
    action(file, tr("&New"), QKeySequence::New, [this] { newFile(); });
    action(file, tr("New &Window"), QKeySequence(tr("Ctrl+Shift+N")), [] {
        auto *window = new MainWindow;
        window->show();
    });
    file->addSeparator();
    action(file, tr("&Open..."), QKeySequence::Open, [this] { open(); });
    action(file, tr("Open &Folder..."), {}, [this] { openFolder(); });
    file->addSeparator();
    action(file, tr("Open &Quickly..."), QKeySequence(tr("Ctrl+P")), [this] { openQuickly(); });
    m_recentMenu = file->addMenu(tr("Open &Recent"));
    rebuildRecent();
    QMenu *encodings = file->addMenu(tr("Reopen with &Encoding"));
    auto *encodingGroup = new QActionGroup(this);
    encodingGroup->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    struct EncodingChoice {
        const char *label;
        const char *codec;
    };
    // The names QStringConverter accepts (ICU). The menu shows Typora's labels.
    static constexpr EncodingChoice encodingChoices[] = {
        {"UTF-8", "UTF-8"},       {"UTF-16 LE", "UTF-16LE"}, {"UTF-16 BE", "UTF-16BE"},
        {"GB18030", "GB18030"},   {"GBK", "GBK"},             {"Big5", "Big5"},
        {"Shift-JIS", "Shift_JIS"}, {"Latin-1", "ISO-8859-1"}, {"Windows-1252", "windows-1252"},
    };
    for (const EncodingChoice &choice : encodingChoices) {
        QAction *encoding = encodings->addAction(QString::fromLatin1(choice.label));
        encoding->setCheckable(true);
        encoding->setData(QString::fromLatin1(choice.codec));
        encodingGroup->addAction(encoding);
        connect(encoding, &QAction::triggered, this, [this, codec = QString::fromLatin1(choice.codec)] {
            reopenWithEncoding(codec);
        });
    }
    connect(encodings, &QMenu::aboutToShow, this, [this, encodings] {
        for (QAction *encoding : encodings->actions())
            encoding->setChecked(encoding->data().toString() == m_encoding);
        encodings->setEnabled(!m_path.isEmpty());
    });
    file->addSeparator();
    action(file, tr("&Save"), QKeySequence::Save, [this] { save(); });
    action(file, tr("Save &As..."), QKeySequence(tr("Ctrl+Shift+S")), [this] { saveAs(); });
    action(file, tr("&Move To..."), {}, [this] { moveTo(); });
    action(file, tr("Save &All"), {}, [this] { saveAll(); });
    // Auto Save lives in Preferences now; the action stays so every window follows the setting.
    m_autosaveAction = new QAction(tr("Auto Save"), this);
    m_autosaveAction->setCheckable(true);
    m_autosaveAction->setChecked(Settings::instance().flag(pref::AutoSave));
    connect(m_autosaveAction, &QAction::toggled, this,
            [](bool on) { Settings::instance().setValue(pref::AutoSave, on); });
    file->addSeparator();
    action(file, tr("Re&load from Disk"), {}, [this] { reloadFromDisk(); });
    action(file, tr("Open File &Location..."), {}, [this] { openFileLocation(); });
    action(file, tr("Reveal in &Sidebar"), {}, [this] { revealInSidebar(); });
    action(file, tr("&Delete..."), {}, [this] { deleteDocument(); });
    file->addSeparator();
    QMenu *exportMenu = file->addMenu(tr("&Export"));
    action(exportMenu, tr("&PDF"), {}, [this] { exportAs(QStringLiteral("pdf")); });
    action(exportMenu, tr("&HTML"), {}, [this] { exportAs(QStringLiteral("html")); });
    action(exportMenu, tr("HTML (without styles)"), {}, [this] { exportAs(QStringLiteral("html-plain")); });
    exportMenu->addSeparator();
    QAction *previous = action(exportMenu, tr("Export with Previous"), QKeySequence(tr("Ctrl+Shift+E")),
                               [this] { exportWithPrevious(false); });
    QAction *overwrite = action(exportMenu, tr("Export and Overwrite with Previous"), {},
                                [this] { exportWithPrevious(true); });
    connect(exportMenu, &QMenu::aboutToShow, this, [this, previous, overwrite] {
        previous->setEnabled(!Settings::instance().text(pref::ExportPrevious).isEmpty());
        overwrite->setEnabled(!m_lastExport.isEmpty());
    });
    exportMenu->addSeparator();
    action(exportMenu, tr("Export Setting..."), {}, [this] { showPreferences(tr("Export")); });
    action(file, tr("&Print..."), QKeySequence(tr("Alt+Shift+P")), [this] { print(); });
    file->addSeparator();
    action(file, tr("Pr&eferences..."), QKeySequence(tr("Ctrl+,")), [this] { showPreferences(); });
    file->addSeparator();
    action(file, tr("&Close"), QKeySequence(tr("Ctrl+W")), [this] { close(); });
    action(file, tr("&Quit"), QKeySequence::Quit, [] { QApplication::closeAllWindows(); });

    QMenu *edit = bar->addMenu(tr("&Edit"));
    const auto routed = [this](std::function<void()> richSlot, std::function<void()> sourceSlot) {
        return [this, richSlot, sourceSlot] {
            if (isSourceMode())
                sourceSlot();
            else
                richSlot();
        };
    };
    // Table commands do nothing outside a table, and never leave source mode.
    const auto inTable = [this](std::function<void()> slot) {
        return [this, slot] {
            if (!isSourceMode() && m_editor->inTable())
                slot();
        };
    };
    const auto keep = [this](const QString &name, QAction *a) {
        m_actions.insert(name, a);
        return a;
    };

    keep(QStringLiteral("undo"), action(edit, tr("&Undo"), QKeySequence::Undo,
                                        routed([e] { e->undo(); }, [this] { m_source->undo(); })));
    keep(QStringLiteral("redo"), action(edit, tr("&Redo"), QKeySequence(tr("Ctrl+Y")),
                                        routed([e] { e->redo(); }, [this] { m_source->redo(); })))
        ->setShortcuts({QKeySequence(tr("Ctrl+Y")), QKeySequence(tr("Ctrl+Shift+Z"))});
    edit->addSeparator();
    keep(QStringLiteral("cut"), action(edit, tr("Cu&t"), QKeySequence::Cut, routed([e] { e->cut(); }, [this] { m_source->cut(); })));
    keep(QStringLiteral("copy"), action(edit, tr("&Copy"), QKeySequence::Copy, routed([e] { e->copy(); }, [this] { m_source->copy(); })));
    keep(QStringLiteral("paste"), action(edit, tr("&Paste"), QKeySequence::Paste, routed([e] { e->paste(); }, [this] { m_source->paste(); })));
    keep(QStringLiteral("copyMarkdown"), action(edit, tr("Copy as &Markdown"), QKeySequence(tr("Ctrl+Shift+C")),
                                                routed([e] { e->copyAsMarkdown(); }, [this] { m_source->copy(); })));
    keep(QStringLiteral("pastePlain"), action(edit, tr("Paste as Plain &Text"), QKeySequence(tr("Ctrl+Shift+V")),
                                              routed([e] { e->pastePlain(); }, [this] { m_source->paste(); })));
    edit->addSeparator();
    action(edit, tr("Copy as Plain &Text"), {}, [this] { copyAsPlainText(); });
    action(edit, tr("Copy as &HTML Code"), {}, [this] { copyAsHtmlCode(); });
    edit->addSeparator();
    QMenu *selection = edit->addMenu(tr("Se&lection"));
    action(selection, tr("Select &Line"), {}, routed([e] { e->selectLine(); }, [this] { m_source->selectLine(); }));
    action(selection, tr("Select &Block"), {}, routed([e] { e->selectBlock(); }, [this] { m_source->selectBlock(); }));
    action(selection, tr("Select &Word"), {}, routed([e] { e->selectWord(); }, [this] { m_source->selectWord(); }));
    action(selection, tr("Select &All"), QKeySequence::SelectAll,
           routed([e] { e->selectAll(); }, [this] { m_source->selectAll(); }));
    QMenu *deleteRange = edit->addMenu(tr("Delete Ran&ge"));
    action(deleteRange, tr("Delete &Line"), {}, routed([e] { e->deleteLine(); }, [this] { m_source->deleteLine(); }));
    action(deleteRange, tr("Delete &Block"), {}, routed([e] { e->deleteBlock(); }, [this] { m_source->deleteBlock(); }));
    action(deleteRange, tr("Delete &Word"), {}, routed([e] { e->deleteWord(); }, [this] { m_source->deleteWord(); }));
    QMenu *endings = edit->addMenu(tr("Line En&dings"));
    auto *endingGroup = new QActionGroup(this);
    QAction *lf = endings->addAction(tr("LF"));
    QAction *crlf = endings->addAction(tr("CRLF"));
    for (QAction *ending : {lf, crlf}) {
        ending->setCheckable(true);
        endingGroup->addAction(ending);
    }
    connect(lf, &QAction::triggered, this, [this] { setLineEnding(false); });
    connect(crlf, &QAction::triggered, this, [this] { setLineEnding(true); });
    connect(endings, &QMenu::aboutToShow, this, [this, lf, crlf] {
        lf->setChecked(!m_crlf);
        crlf->setChecked(m_crlf);
    });
    edit->addSeparator();
    action(edit, tr("&Find..."), QKeySequence::Find, [this] { showFind(false); });
    action(edit, tr("Find &Next"), QKeySequence(Qt::Key_F3), [this] { m_find->next(); });
    action(edit, tr("Find Pre&vious"), QKeySequence(tr("Shift+F3")), [this] { m_find->previous(); });
    action(edit, tr("&Replace..."), QKeySequence(tr("Ctrl+H")), [this] { showFind(true); });

    // Paragraph, in Typora's order.
    QMenu *paragraph = bar->addMenu(tr("&Paragraph"));
    for (int level = 1; level <= 6; ++level) {
        QAction *heading = action(paragraph, tr("Heading %1").arg(level), QKeySequence(tr("Ctrl+%1").arg(level)),
                                  rich([e, level] { e->setHeading(level); }));
        heading->setCheckable(true);
        keep(QStringLiteral("heading%1").arg(level), heading);
    }
    paragraph->addSeparator();
    QAction *plain = keep(QStringLiteral("heading0"), action(paragraph, tr("&Paragraph"), QKeySequence(tr("Ctrl+0")),
                                                             rich([e] { e->setHeading(0); })));
    plain->setCheckable(true);
    paragraph->addSeparator();
    action(paragraph, tr("Increase Heading Level"), QKeySequence(tr("Ctrl+=")), rich([e] { e->promoteHeading(1); }));
    action(paragraph, tr("Decrease Heading Level"), QKeySequence(tr("Ctrl+-")), rich([e] { e->promoteHeading(-1); }));
    paragraph->addSeparator();

    QMenu *table = paragraph->addMenu(tr("&Table"));
    m_tableMenu = table;
    keep(QStringLiteral("table"), action(table, tr("&Insert Table..."), QKeySequence(tr("Ctrl+T")),
                                         rich([this] { insertTableDialog(); })));
    table->addSeparator();
    keep(QStringLiteral("rowAbove"), action(table, tr("Add Row Above"), {}, inTable([e] { e->tableInsertRow(false); })));
    // Ctrl+Enter is the editor's own key: shown here, handled there.
    keep(QStringLiteral("rowBelow"), action(table, tr("Add Row Below\tCtrl+Enter"), {}, inTable([e] { e->tableInsertRow(true); })));
    keep(QStringLiteral("columnBefore"), action(table, tr("Add Column Before"), {}, inTable([e] { e->tableInsertColumn(false); })));
    keep(QStringLiteral("columnAfter"), action(table, tr("Add Column After"), {}, inTable([e] { e->tableInsertColumn(true); })));
    table->addSeparator();
    keep(QStringLiteral("rowUp"), action(table, tr("Move Row Up"), QKeySequence(tr("Alt+Up")), inTable([e] { e->tableMoveRow(-1); })));
    keep(QStringLiteral("rowDown"), action(table, tr("Move Row Down"), QKeySequence(tr("Alt+Down")), inTable([e] { e->tableMoveRow(1); })));
    keep(QStringLiteral("columnLeft"), action(table, tr("Move Column Left"), QKeySequence(tr("Alt+Left")), inTable([e] { e->tableMoveColumn(-1); })));
    keep(QStringLiteral("columnRight"), action(table, tr("Move Column Right"), QKeySequence(tr("Alt+Right")), inTable([e] { e->tableMoveColumn(1); })));
    table->addSeparator();
    keep(QStringLiteral("deleteRow"), action(table, tr("Delete Row"), QKeySequence(tr("Ctrl+Shift+Backspace")),
                                             inTable([e] { e->tableDeleteRow(); })));
    keep(QStringLiteral("deleteColumn"), action(table, tr("Delete Column"), {}, inTable([e] { e->tableDeleteColumn(); })));
    table->addSeparator();
    QMenu *align = table->addMenu(tr("Align Column"));
    keep(QStringLiteral("alignLeft"), action(align, tr("Left"), {}, inTable([e] { e->tableAlign(Align::Left); })));
    keep(QStringLiteral("alignCenter"), action(align, tr("Center"), {}, inTable([e] { e->tableAlign(Align::Center); })));
    keep(QStringLiteral("alignRight"), action(align, tr("Right"), {}, inTable([e] { e->tableAlign(Align::Right); })));
    m_actions.insert(QStringLiteral("alignMenu"), align->menuAction());
    keep(QStringLiteral("copyTable"), action(table, tr("Copy Table"), {}, inTable([e] { e->copyTable(); })));
    keep(QStringLiteral("prettifyTable"), action(table, tr("Prettify Source Code"), {},
                                                 inTable([e] { e->formatTable(e->caretBlock()); })));
    table->addSeparator();
    keep(QStringLiteral("deleteTable"), action(table, tr("Delete Table"), {}, inTable([e] { e->tableDelete(); })));

    keep(QStringLiteral("codeFences"), action(paragraph, tr("Code &Fences"), QKeySequence(tr("Ctrl+Shift+K")),
                                              rich([e] { e->insertCodeBlock(); })));
    keep(QStringLiteral("mathBlock"), action(paragraph, tr("&Math Block"), QKeySequence(tr("Ctrl+Shift+M")),
                                             rich([e] { e->insertMathBlock(); })));
    QMenu *codeTools = paragraph->addMenu(tr("Code &Tools"));
    auto *languageGroup = new QActionGroup(this);
    languageGroup->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    for (const QString &language : codeLanguageNames()) {
        QAction *choice = codeTools->addAction(language);
        choice->setCheckable(true);
        languageGroup->addAction(choice);
        connect(choice, &QAction::triggered, this, rich([e, language] {
            if (e->caretKind() == BlockKind::CodeFence)
                e->setCodeLanguage(language);
            else
                e->insertCodeBlock(language);
        }));
    }
    connect(codeTools, &QMenu::aboutToShow, this, [this, codeTools] {
        QString current;
        if (!isSourceMode() && m_editor->caretKind() == BlockKind::CodeFence)
            current = fenceInfo(m_editor->blocks().at(m_editor->caretBlock()).text).language;
        for (QAction *choice : codeTools->actions())
            choice->setChecked(choice->text().compare(current, Qt::CaseInsensitive) == 0);
    });
    QMenu *alert = paragraph->addMenu(tr("A&lert"));
    for (const char *kind : {"NOTE", "TIP", "IMPORTANT", "WARNING", "CAUTION"}) {
        const QString name = QString::fromLatin1(kind);
        action(alert, name, {}, rich([e, name] { e->insertAlert(name); }));
    }
    paragraph->addSeparator();
    keep(QStringLiteral("quote"), action(paragraph, tr("&Quote"), QKeySequence(tr("Ctrl+Shift+Q")), rich([e] { e->toggleQuote(); })));
    paragraph->addSeparator();
    keep(QStringLiteral("orderedList"), action(paragraph, tr("&Ordered List"), QKeySequence(tr("Ctrl+Shift+[")),
                                               rich([e] { e->toggleList(true); })))
        ->setShortcuts({QKeySequence(tr("Ctrl+Shift+[")), QKeySequence(tr("Ctrl+{"))});
    keep(QStringLiteral("unorderedList"), action(paragraph, tr("&Unordered List"), QKeySequence(tr("Ctrl+Shift+]")),
                                                 rich([e] { e->toggleList(false); })))
        ->setShortcuts({QKeySequence(tr("Ctrl+Shift+]")), QKeySequence(tr("Ctrl+}"))});
    keep(QStringLiteral("taskList"), action(paragraph, tr("Task &List"), QKeySequence(tr("Ctrl+Shift+X")),
                                            rich([e] { e->toggleList(false, true); })));
    QMenu *taskStatus = paragraph->addMenu(tr("Task Stat&us"));
    action(taskStatus, tr("&Toggle"), {}, rich([e] { e->setTaskStatus(-1); }));
    action(taskStatus, tr("&Checked"), {}, rich([e] { e->setTaskStatus(1); }));
    action(taskStatus, tr("&Unchecked"), {}, rich([e] { e->setTaskStatus(0); }));
    QMenu *indentation = paragraph->addMenu(tr("List &Indentation"));
    action(indentation, tr("&Indent"), QKeySequence(tr("Ctrl+]")), rich([e] { e->indentList(true); }));
    action(indentation, tr("&Outdent"), QKeySequence(tr("Ctrl+[")), rich([e] { e->indentList(false); }));
    paragraph->addSeparator();
    keep(QStringLiteral("paragraphBefore"), action(paragraph, tr("Insert Paragraph &Before"), {},
                                                   rich([e] { e->insertParagraph(false); })));
    keep(QStringLiteral("paragraphAfter"), action(paragraph, tr("Insert Paragraph &After"), {},
                                                  rich([e] { e->insertParagraph(true); })));
    paragraph->addSeparator();
    keep(QStringLiteral("linkReference"), action(paragraph, tr("Link &Reference"), {}, rich([e] { e->insertLinkReference(); })));
    keep(QStringLiteral("footnote"), action(paragraph, tr("Foot&notes"), {}, rich([e] { e->insertFootnote(); })));
    paragraph->addSeparator();
    keep(QStringLiteral("rule"), action(paragraph, tr("&Horizontal Line"), {}, rich([e] { e->insertRule(); })));
    keep(QStringLiteral("toc"), action(paragraph, tr("Table of &Contents"), {}, rich([e] { e->insertTableOfContents(); })));
    keep(QStringLiteral("frontMatter"), action(paragraph, tr("&YAML Front Matter"), {}, rich([e] { e->insertFrontMatter(); })));
    connect(paragraph, &QMenu::aboutToShow, this, &MainWindow::updateParagraphChecks);

    QMenu *format = bar->addMenu(tr("F&ormat"));
    keep(QStringLiteral("strong"), action(format, tr("&Strong"), QKeySequence::Bold, rich([e] { e->toggleBold(); })));
    keep(QStringLiteral("emphasis"), action(format, tr("&Emphasis"), QKeySequence::Italic, rich([e] { e->toggleItalic(); })));
    keep(QStringLiteral("underline"), action(format, tr("&Underline"), QKeySequence::Underline, rich([e] { e->toggleUnderline(); })));
    keep(QStringLiteral("code"), action(format, tr("&Code"), QKeySequence(tr("Ctrl+Shift+`")), rich([e] { e->toggleCode(); })))
        ->setShortcuts({QKeySequence(tr("Ctrl+Shift+`")), QKeySequence(tr("Ctrl+~"))});
    keep(QStringLiteral("strike"), action(format, tr("S&trike"), QKeySequence(tr("Alt+Shift+5")), rich([e] { e->toggleStrike(); })))
        ->setShortcuts({QKeySequence(tr("Alt+Shift+5")), QKeySequence(tr("Alt+%"))});
    keep(QStringLiteral("highlight"), action(format, tr("&Highlight"), QKeySequence(tr("Ctrl+Shift+H")), rich([e] { e->toggleHighlight(); })));
    keep(QStringLiteral("inlineMath"), action(format, tr("Inline &Math"), {}, rich([e] { e->toggleInlineMath(); })));
    action(format, tr("Co&mment"), {}, routed([e] { e->toggleComment(); }, [this] { m_source->toggleComment(); }));
    format->addSeparator();
    keep(QStringLiteral("link"), action(format, tr("&Hyperlink"), QKeySequence(tr("Ctrl+K")), rich([e] { e->insertLink(); })));
    QMenu *linkActions = format->addMenu(tr("Hyperlink Act&ions"));
    action(linkActions, tr("&Open"), {}, [this] { openLinkAtCaret(); });
    action(linkActions, tr("&Copy Address"), {}, [this] { copyLinkAddress(); });
    action(linkActions, tr("&Remove Link"), {}, [this] { removeLinkAtCaret(); });
    QMenu *image = format->addMenu(tr("&Image"));
    keep(QStringLiteral("image"), action(image, tr("Insert Image..."), QKeySequence(tr("Ctrl+Shift+I")), rich([this, e] {
             const QString start = m_path.isEmpty() ? QDir::homePath() : QFileInfo(m_path).absolutePath();
             const QString path = QFileDialog::getOpenFileName(
                 this, tr("Insert Image"), start, tr("Images (*.png *.jpg *.jpeg *.gif *.svg *.webp *.bmp)"));
             if (!path.isEmpty())
                 e->insertImage(path);
         })));
    action(image, tr("Insert Image Syntax"), {}, rich([e] { e->insertImage(); }));
    format->addSeparator();
    action(format, tr("C&lear Format"), QKeySequence(tr("Ctrl+\\")), rich([e] { e->clearFormat(); }));
    keep(QStringLiteral("blockToParagraph"), new QAction(tr("&Paragraph"), this));
    m_actions.value(QStringLiteral("blockToParagraph"))->setShortcut(QKeySequence(tr("Ctrl+0")));
    m_actions.value(QStringLiteral("blockToParagraph"))->setShortcutContext(Qt::WidgetShortcut);
    connect(m_actions.value(QStringLiteral("blockToParagraph")), &QAction::triggered, e, &MarkdownEditor::blockToParagraph);

    QMenu *view = bar->addMenu(tr("&View"));
    // Sidebar entries come before Source Code Mode, as in Typora.
    m_sidebarAction = action(view, tr("Show Si&debar"), QKeySequence(tr("Ctrl+Shift+L")), [this] {
        setSidebarVisible(!m_sidebar->isVisible());
    });
    m_sidebarAction->setCheckable(true);
    m_outlineAction = action(view, tr("&Outline"), QKeySequence(tr("Ctrl+Shift+1")), [this] {
        setSidebarVisible(true);
        setOutlineShown(true);
    });
    m_outlineAction->setCheckable(true);
    m_filesAction = action(view, tr("&Files"), QKeySequence(tr("Ctrl+Shift+3")), [this] {
        setSidebarVisible(true);
        setOutlineShown(false);
    });
    m_filesAction->setCheckable(true);
    view->addSeparator();
    m_sourceAction = action(view, tr("&Source Code Mode"), QKeySequence(tr("Ctrl+/")), [this] {
        setSourceMode(!isSourceMode());
    });
    m_sourceAction->setCheckable(true);
    view->addSeparator();
    m_focusAction = action(view, tr("&Focus Mode"), QKeySequence(Qt::Key_F8), [this] {
        setFocusMode(m_focusAction->isChecked());
    });
    m_focusAction->setCheckable(true);
    m_typewriterAction = action(view, tr("&Typewriter Mode"), QKeySequence(Qt::Key_F9), [this] {
        setTypewriterMode(m_typewriterAction->isChecked());
    });
    m_typewriterAction->setCheckable(true);
    view->addSeparator();
    m_statusAction = action(view, tr("Show Status &Bar"), {}, [this] {
        Settings::instance().setValue(pref::StatusBar, m_statusAction->isChecked());
    });
    m_statusAction->setCheckable(true);
    action(view, tr("Toggle &Word Count Popover"), {}, [this] { toggleWordCount(); });
    view->addSeparator();
    action(view, tr("Toggle F&ullscreen"), QKeySequence(Qt::Key_F11), [this] {
        if (isFullScreen())
            showNormal();
        else
            showFullScreen();
    });
    m_onTopAction = action(view, tr("Always on &Top"), {}, [this] { setAlwaysOnTop(m_onTopAction->isChecked()); });
    m_onTopAction->setCheckable(true);
    view->addSeparator();
    action(view, tr("&Actual Size"), QKeySequence(tr("Ctrl+Shift+0")), [this] { setZoom(1.0); });
    action(view, tr("Zoom &In"), QKeySequence(tr("Ctrl+Shift+=")), [this] { zoom(1); })
        ->setShortcuts({QKeySequence(tr("Ctrl+Shift+=")), QKeySequence(tr("Ctrl++"))});
    action(view, tr("Zoom &Out"), QKeySequence(tr("Ctrl+Shift+-")), [this] { zoom(-1); })
        ->setShortcuts({QKeySequence(tr("Ctrl+Shift+-")), QKeySequence(tr("Ctrl+_"))});
    view->addSeparator();
    action(view, tr("Switch Between Opened &Documents"), QKeySequence(tr("Ctrl+Tab")), [this] { cycleWindow(1); });

    QMenu *themes = bar->addMenu(tr("&Themes"));
    m_themeGroup = new QActionGroup(this);
    for (const QString &name : EditorTheme::names()) {
        QAction *a = themes->addAction(name);
        a->setCheckable(true);
        a->setChecked(name == m_theme.name);
        m_themeGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, name] { setTheme(name); });
    }
}

void MainWindow::updateParagraphChecks()
{
    const int level = isSourceMode() ? -1 : m_editor->caretHeadingLevel();
    for (int i = 0; i <= 6; ++i)
        m_actions.value(QStringLiteral("heading%1").arg(i))->setChecked(i == level);
}

} // namespace ot
