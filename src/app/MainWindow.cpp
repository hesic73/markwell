#include "MainWindow.h"

#include "Exporter.h"
#include "FindBar.h"
#include "Icons.h"
#include "ImageStore.h"
#include "InWindowDialog.h"
#include "MarkdownEditor.h"
#include "MenuStyle.h"
#include "NotificationBar.h"
#include "Highlighter.h"
#include "PreferencesPage.h"
#include "Settings.h"
#include "SidebarViews.h"
#include "WordCountPopover.h"
#include "SourceEditor.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QGridLayout>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QAbstractFileIconProvider>
#include <QFileSystemModel>
#include <QFileSystemWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QPushButton>
#include <QIntValidator>
#include <QLineEdit>
#include <QPrintDialog>
#include <QPdfWriter>
#include <QPrinter>
#include <QSaveFile>
#include <QScreen>
#include <QSet>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QStyleHints>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QUrl>
#include <QUrlQuery>
#include <QWidgetAction>
#include <QVBoxLayout>

namespace ot {

namespace {

constexpr int MaxRecent = 12;

QList<MainWindow *> &openWindows()
{
    static QList<MainWindow *> windows;
    return windows;
}

QString decodeBytes(const QByteArray &data, const QString &encoding, bool *ok)
{
    if (encoding.isEmpty()) {
        QStringDecoder decoder(QStringDecoder::Utf8);
        QString text = decoder(data);
        if (decoder.hasError())
            text = QString::fromLatin1(data);
        *ok = true;
        return text;
    }
    QStringDecoder decoder(encoding);
    if (!decoder.isValid()) {
        *ok = false;
        return {};
    }
    *ok = true;
    return decoder(data);
}

QString readText(const QString &path, bool *ok, const QString &encoding = QString())
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *ok = false;
        return {};
    }
    return decodeBytes(file.readAll(), encoding, ok);
}

QString colorName(const QColor &color)
{
    return color.name(QColor::HexArgb);
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    MenuStyle::install();
    Settings &settings = Settings::instance();
    m_theme = effectiveTheme();
    m_zoom = settings.real(pref::Zoom);
    m_crlf = settings.text(pref::LineEnding) == QLatin1String("crlf");
    openWindows().append(this);

    m_editor = new MarkdownEditor;
    m_editor->setPreferRelativeImagePaths(settings.flag(pref::ImageRelative));
    m_editor->setAutoNumberMath(settings.flag(pref::MathNumbering));
    m_editor->setTheme(m_theme);
    m_editor->setZoom(m_zoom);
    m_source = new SourceEditor;
    m_source->setTheme(m_theme);
    m_source->setZoom(m_zoom);
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_editor);
    m_stack->addWidget(m_source);

    m_find = new FindBar(m_editor);
    m_find->hide();

    auto *content = new QWidget;
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);
    m_notice = new NotificationBar;
    contentLayout->addWidget(m_notice);
    contentLayout->addWidget(m_find);
    contentLayout->addWidget(m_stack, 1);
    buildFooter();
    contentLayout->addWidget(m_footer);

    buildSidebar();
    m_splitter = new QSplitter;
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setHandleWidth(1);
    m_splitter->addWidget(m_sidebar);
    m_splitter->addWidget(content);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes({269, 1000});
    // The Preferences page takes the document's place, as in Typora.
    m_central = new QStackedWidget;
    m_central->addWidget(m_splitter);
    setCentralWidget(m_central);

    buildMenus();

    m_editor->setImageSaver([this](const QImage &image) { return savePastedImage(image); });
    m_editor->setImagePathMapper([this](const QString &path) { return imagePathFor(path); });
    m_editor->setContextMenuBuilder([this](QMenu *menu, const QPoint &point) { fillContextMenu(menu, point); });
    // The table toolbar's "More Actions" shows the Table menu's commands, as Typora's.
    m_editor->setTableMenuBuilder([this](QMenu *menu) {
        MenuStyle::markContextMenu(menu);
        const QList<QAction *> actions = m_tableMenu->actions();
        // Not "Insert Table..." and the line under it: the toolbar belongs to a table already.
        for (qsizetype i = 2; i < actions.size(); ++i)
            menu->addAction(actions[i]);
    });
    m_editor->setHtmlForCopy([this](const QString &markdown) {
        return markdownToHtml(markdown, m_theme, Settings::instance().flag(pref::MathNumbering));
    });
    connect(m_editor, &MarkdownEditor::modificationChanged, this, &MainWindow::updateTitle);
    connect(m_editor, &MarkdownEditor::contentChanged, this, [this] {
        m_outlineTimer.start();
        m_countTimer.start();
        if (m_autosaveAction->isChecked() && !m_path.isEmpty())
            m_autosaveTimer.start();
    });
    connect(m_editor, &MarkdownEditor::linkActivated, this, &MainWindow::openLink);
    connect(m_editor, &MarkdownEditor::zoomRequested, this, [this](int steps) {
        if (Settings::instance().flag(pref::WheelZoom))
            zoom(steps);
    });
    connect(m_editor, &MarkdownEditor::openFileRequested, this, [this](const QString &path) {
        if (!m_editor->isModified() && m_path.isEmpty() && m_editor->markdown().trimmed().isEmpty())
            openFile(path);
        else {
            auto *window = new MainWindow;
            window->openFile(path);
            window->show();
        }
    });
    connect(m_editor, &MarkdownEditor::caretMoved, this, [this] {
        m_countTimer.start();
        followCaretInOutline();
    });
    connect(m_source, &SourceEditor::modificationChanged, this, &MainWindow::updateTitle);
    connect(m_source, &SourceEditor::textChanged, this, [this] {
        m_countTimer.start();
        m_outlineTimer.start();
        if (m_autosaveAction->isChecked() && !m_path.isEmpty())
            m_autosaveTimer.start();
    });

    m_outlineTimer.setSingleShot(true);
    m_outlineTimer.setInterval(300);
    connect(&m_outlineTimer, &QTimer::timeout, this, &MainWindow::updateOutline);
    m_countTimer.setSingleShot(true);
    m_countTimer.setInterval(400);
    connect(&m_countTimer, &QTimer::timeout, this, &MainWindow::updateCounts);
    m_autosaveTimer.setSingleShot(true);
    m_autosaveTimer.setInterval(1500);
    connect(&m_autosaveTimer, &QTimer::timeout, this, [this] {
        if (!m_path.isEmpty())
            save();
    });

    m_watcher = new QFileSystemWatcher(this);
    connect(m_watcher, &QFileSystemWatcher::fileChanged, this, [this](const QString &path) {
        if (path != m_path || m_writing)
            return;
        // Editors that save by replacing the file drop it from the watch list.
        QTimer::singleShot(200, this, [this] {
            if (!m_path.isEmpty() && QFileInfo::exists(m_path) && !m_watcher->files().contains(m_path))
                m_watcher->addPath(m_path);
            reloadFromDisk();
        });
    });

    connect(&settings, &Settings::changed, this, &MainWindow::applySetting);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] { updateTheme(); });
    updateTheme();
    applySetting(QString::fromLatin1(pref::StatusBar));
    applySetting(QString::fromLatin1(pref::CollapsibleOutline));
    // Focus and typewriter mode stay as they were last left, without the tips.
    m_editor->setFocusMode(settings.flag(pref::FocusMode));
    m_focusAction->setChecked(settings.flag(pref::FocusMode));
    m_editor->setTypewriterMode(settings.flag(pref::TypewriterMode));
    m_typewriterAction->setChecked(settings.flag(pref::TypewriterMode));
    setSidebarVisible(settings.flag(pref::Sidebar));
    setOutlineShown(settings.flag(pref::SidebarOutline));
    if (!restoreGeometry(settings.value(pref::Geometry).toByteArray())) {
        const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
        resize(std::min(1280, screen.width() * 4 / 5), std::min(860, screen.height() * 4 / 5));
    }
    updateTitle();
    updateOutline();
    updateCounts();
    m_editor->setFocus();
}

MainWindow::~MainWindow()
{
    openWindows().removeAll(this);
}

QAction *MainWindow::action(QMenu *menu, const QString &text, const QKeySequence &shortcut, std::function<void()> slot)
{
    QAction *a = menu->addAction(text);
    if (!shortcut.isEmpty())
        a->setShortcut(shortcut);
    connect(a, &QAction::triggered, this, [slot = std::move(slot)] { slot(); });
    return a;
}

bool MainWindow::isSourceMode() const
{
    return m_stack->currentWidget() == m_source;
}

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

// ---- Sidebar and footer -----------------------------------------------------------------------

namespace {

/// The file tree's icons: Typora's outline document and filled folder.
class SidebarIcons : public QAbstractFileIconProvider
{
public:
    QColor color{0x77, 0x77, 0x77};
    QIcon icon(IconType type) const override
    {
        return menuIcon(type == Folder ? QStringLiteral("folder") : QStringLiteral("file"), color);
    }
    QIcon icon(const QFileInfo &info) const override { return icon(info.isDir() ? Folder : File); }
};

} // namespace

void MainWindow::buildSidebar()
{
    m_sidebar = new QWidget;
    m_sidebar->setObjectName(QStringLiteral("sidebar"));
    m_sidebar->setAttribute(Qt::WA_StyledBackground);
    m_sidebar->setMinimumWidth(160);
    auto *layout = new QVBoxLayout(m_sidebar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Two tabs, each centred in half the width, underlined about as wide as its label.
    auto *tabs = new QWidget;
    tabs->setObjectName(QStringLiteral("sidebarTabs"));
    auto *tabLayout = new QHBoxLayout(tabs);
    tabLayout->setContentsMargins(0, 10, 0, 8);
    tabLayout->setSpacing(0);
    m_filesTab = new QToolButton;
    m_filesTab->setText(tr("Files"));
    m_outlineTab = new QToolButton;
    m_outlineTab->setText(tr("Outline"));
    for (QToolButton *tab : {m_filesTab, m_outlineTab}) {
        tab->setCheckable(true);
        tab->setAutoRaise(true);
        tab->setObjectName(QStringLiteral("sidebarTab"));
        tab->setFocusPolicy(Qt::NoFocus);
        tab->setCursor(Qt::PointingHandCursor);
        QFont bold = tab->font();
        bold.setPixelSize(14);
        bold.setBold(true);
        tab->setFixedWidth(QFontMetrics(bold).horizontalAdvance(tab->text()) + 34);
        tabLayout->addStretch(1);
        tabLayout->addWidget(tab);
        tabLayout->addStretch(1);
    }
    connect(m_filesTab, &QToolButton::clicked, this, [this] { setOutlineShown(false); });
    connect(m_outlineTab, &QToolButton::clicked, this, [this] { setOutlineShown(true); });
    layout->addWidget(tabs);

    m_sidebarStack = new QStackedWidget;

    auto *filesPage = new QWidget;
    auto *filesLayout = new QVBoxLayout(filesPage);
    filesLayout->setContentsMargins(0, 0, 0, 0);
    filesLayout->setSpacing(0);
    // The folder itself heads the tree, as Typora's root node.
    m_folderButton = new QToolButton;
    m_folderButton->setObjectName(QStringLiteral("folderRow"));
    m_folderButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_folderButton->setAutoRaise(true);
    m_folderButton->setFocusPolicy(Qt::NoFocus);
    m_folderButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_folderButton->setFixedHeight(29);
    connect(m_folderButton, &QToolButton::clicked, this, [this] { m_files->collapseAll(); });
    m_folderButton->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_folderButton, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        showFileTreeContextMenu(m_folderButton->mapToGlobal(pos), m_folder);
    });
    filesLayout->addWidget(m_folderButton);
    m_fileModel = new QFileSystemModel(this);
    // One for all windows: the model does not own it, and it only holds a colour.
    static SidebarIcons icons;
    m_fileIcons = &icons;
    m_fileModel->setIconProvider(m_fileIcons);
    m_fileModel->setNameFilters({QStringLiteral("*.md"), QStringLiteral("*.markdown"), QStringLiteral("*.mdown"),
                                 QStringLiteral("*.mkd"), QStringLiteral("*.mkdn"), QStringLiteral("*.txt")});
    m_fileModel->setNameFilterDisables(false);
    m_fileModel->setFilter(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot);
    m_files = new FileTree;
    m_files->setModel(m_fileModel);
    for (int column = 1; column < 4; ++column)
        m_files->hideColumn(column);
    m_files->setIndentation(22);
    const auto switchTo = [this](const QModelIndex &index) {
        const QString path = m_fileModel->filePath(index);
        if (!QFileInfo(path).isFile() || path == m_path)
            return;
        const bool modified = m_editor->isModified() || m_source->document()->isModified();
        // "Save without asking when switch files on side panel".
        if (modified && !m_path.isEmpty() && Settings::instance().flag(pref::SaveOnSwitch)) {
            if (!save())
                return;
        } else if (!maybeSave()) {
            return;
        }
        openFile(path);
    };
    connect(m_files, &QTreeView::activated, this, switchTo);
    connect(m_files, &QTreeView::clicked, this, switchTo);
    m_files->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_files, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const QPoint viewportPos = m_files->viewport()->mapFrom(m_files, pos);
        const QModelIndex index = m_files->indexAt(viewportPos);
        const QString target = index.isValid() ? m_fileModel->filePath(index) : m_folder;
        showFileTreeContextMenu(m_files->mapToGlobal(pos), target);
    });
    filesLayout->addWidget(m_files, 1);
    filesPage->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(filesPage, &QWidget::customContextMenuRequested, this, [this, filesPage](const QPoint &pos) {
        showFileTreeContextMenu(filesPage->mapToGlobal(pos), m_folder);
    });
    auto *openFolderButton = new QToolButton;
    openFolderButton->setText(tr("Open Folder…"));
    openFolderButton->setAutoRaise(true);
    openFolderButton->setObjectName(QStringLiteral("openFolder"));
    connect(openFolderButton, &QToolButton::clicked, this, &MainWindow::openFolder);
    filesLayout->addWidget(openFolderButton, 0, Qt::AlignHCenter);
    filesLayout->addStretch(0);
    m_openFolderButton = openFolderButton;
    m_sidebarStack->addWidget(filesPage);

    m_outline = new OutlineTree;
    connect(m_outline, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
        const int block = item->data(0, Qt::UserRole).toInt();
        if (isSourceMode())
            setSourceMode(false);
        m_editor->goToBlock(block);
    });
    m_sidebarStack->addWidget(m_outline);
    layout->addWidget(m_sidebarStack, 1);

    // The sidebar's own footer: "+" makes a new file in the folder.
    auto *footer = new QWidget;
    footer->setObjectName(QStringLiteral("sidebarFooter"));
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(6, 0, 6, 0);
    m_newFileButton = new QToolButton;
    m_newFileButton->setObjectName(QStringLiteral("footerButton"));
    m_newFileButton->setAutoRaise(true);
    m_newFileButton->setFocusPolicy(Qt::NoFocus);
    m_newFileButton->setToolTip(tr("New File"));
    connect(m_newFileButton, &QToolButton::clicked, this, [this] { newFileInFolder(); });
    footerLayout->addWidget(m_newFileButton);
    footerLayout->addStretch(1);
    footer->setFixedHeight(32);
    layout->addWidget(footer);
    updateFolderRow();
}

void MainWindow::updateFolderRow()
{
    const bool open = !m_folder.isEmpty();
    m_folderButton->setVisible(open);
    m_files->setVisible(open);
    m_openFolderButton->setVisible(!open);
    m_newFileButton->setEnabled(open);
    if (open) {
        m_folderButton->setText(QFileInfo(m_folder).fileName());
        m_folderButton->setToolTip(QDir::toNativeSeparators(m_folder));
    }
}

void MainWindow::newFileInFolder(const QString &dir)
{
    const QString baseDir = dir.isEmpty() ? m_folder : dir;
    if (baseDir.isEmpty() || !QFileInfo(baseDir).isDir())
        return;
    InWindowDialog dialog(this, tr("New File"));
    auto *name = new QLineEdit(tr("Untitled.md"));
    dialog.body()->addWidget(name);
    dialog.setButtonsRight(true);
    dialog.addButton(tr("Cancel"), 0, InWindowDialog::Role::Cancel);
    dialog.addButton(tr("Create"), 1, InWindowDialog::Role::Primary);
    name->setSelection(0, int(name->text().lastIndexOf(QLatin1Char('.'))));
    if (dialog.exec(0) != 1 || name->text().trimmed().isEmpty())
        return;
    QString file = name->text().trimmed();
    if (file.contains(QLatin1Char('/')) || file.contains(QLatin1Char('\\'))) {
        alert(tr("New File"), tr("A file name cannot contain path separators."));
        return;
    }
    if (QFileInfo(file).suffix().isEmpty())
        file += QStringLiteral(".md");
    const QString path = QDir(baseDir).filePath(file);
    if (QFileInfo::exists(path)) {
        alert(tr("New File"), tr("“%1” already exists.").arg(file));
        return;
    }
    QFile created(path);
    if (!created.open(QIODevice::WriteOnly)) {
        alert(tr("New File"), tr("Could not create %1.").arg(QDir::toNativeSeparators(path)));
        return;
    }
    created.close();
    if (m_fileModel && baseDir != m_folder)
        m_files->expand(m_fileModel->index(baseDir));
    if (maybeSave())
        openFile(path);
}

void MainWindow::newSubfolderIn(const QString &dir)
{
    const QString baseDir = dir.isEmpty() ? m_folder : dir;
    if (baseDir.isEmpty() || !QFileInfo(baseDir).isDir())
        return;
    InWindowDialog dialog(this, tr("New Folder"));
    auto *name = new QLineEdit(tr("Untitled"));
    dialog.body()->addWidget(name);
    dialog.setButtonsRight(true);
    dialog.addButton(tr("Cancel"), 0, InWindowDialog::Role::Cancel);
    dialog.addButton(tr("Create"), 1, InWindowDialog::Role::Primary);
    name->selectAll();
    if (dialog.exec(0) != 1 || name->text().trimmed().isEmpty())
        return;
    const QString folderName = name->text().trimmed();
    if (folderName.contains(QLatin1Char('/')) || folderName.contains(QLatin1Char('\\'))) {
        alert(tr("New Folder"), tr("A folder name cannot contain path separators."));
        return;
    }
    const QString path = QDir(baseDir).filePath(folderName);
    if (QFileInfo::exists(path)) {
        alert(tr("New Folder"), tr("“%1” already exists.").arg(folderName));
        return;
    }
    if (!QDir(baseDir).mkdir(folderName)) {
        alert(tr("New Folder"), tr("Could not create %1.").arg(QDir::toNativeSeparators(path)));
        return;
    }
    if (m_fileModel) {
        if (baseDir != m_folder)
            m_files->expand(m_fileModel->index(baseDir));
        m_files->expand(m_fileModel->index(path));
    }
}

void MainWindow::renameSidebarItem(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists())
        return;
    const QString oldPath = QDir::cleanPath(info.absoluteFilePath());
    InWindowDialog dialog(this, tr("Rename"));
    auto *name = new QLineEdit(info.fileName());
    dialog.body()->addWidget(name);
    dialog.setButtonsRight(true);
    dialog.addButton(tr("Cancel"), 0, InWindowDialog::Role::Cancel);
    dialog.addButton(tr("Rename"), 1, InWindowDialog::Role::Primary);
    const qsizetype dot = info.isFile() ? info.fileName().lastIndexOf(QLatin1Char('.')) : -1;
    if (dot > 0)
        name->setSelection(0, int(dot));
    else
        name->selectAll();
    if (dialog.exec(0) != 1)
        return;
    const QString newName = name->text().trimmed();
    if (newName.isEmpty() || newName == info.fileName())
        return;
    if (newName.contains(QLatin1Char('/')) || newName.contains(QLatin1Char('\\'))) {
        alert(tr("Rename"), tr("A file or folder name cannot contain path separators."));
        return;
    }
    const QString newPath = QDir::cleanPath(QDir(info.absolutePath()).filePath(newName));
    if (QFileInfo::exists(newPath)) {
        alert(tr("Rename"), tr("“%1” already exists.").arg(newName));
        return;
    }

    const QString prefix = oldPath + QLatin1Char('/');
    QList<QPair<MainWindow *, QString>> affected;
    for (MainWindow *window : openWindows()) {
        if (!window || window->m_path.isEmpty())
            continue;
        const QString winPath = QDir::cleanPath(window->m_path);
        if (winPath == oldPath || winPath.startsWith(prefix)) {
            affected.append({window, winPath});
            if (window->m_watcher->files().contains(window->m_path))
                window->m_watcher->removePath(window->m_path);
        }
    }

    if (!QFile::rename(oldPath, newPath)) {
        for (const auto &pair : affected) {
            if (QFileInfo::exists(pair.first->m_path))
                pair.first->m_watcher->addPath(pair.first->m_path);
        }
        alert(tr("Rename"), tr("Could not rename %1.").arg(info.fileName()));
        return;
    }

    for (const auto &pair : affected) {
        MainWindow *window = pair.first;
        const QString updated = (pair.second == oldPath) ? newPath : (newPath + pair.second.mid(oldPath.size()));
        window->m_path = updated;
        window->m_editor->setBaseDir(QFileInfo(updated).absolutePath());
        if (QFileInfo::exists(updated))
            window->m_watcher->addPath(updated);
        if (window->m_fileModel)
            window->m_files->setCurrentIndex(window->m_fileModel->index(updated));
        window->updateTitle();
    }

    Settings &settings = Settings::instance();
    QStringList recent = settings.list(pref::Recent);
    bool recentChanged = false;
    for (QString &entry : recent) {
        const QString cleaned = QDir::cleanPath(entry);
        if (cleaned == oldPath) {
            entry = newPath;
            recentChanged = true;
        } else if (cleaned.startsWith(prefix)) {
            entry = newPath + cleaned.mid(oldPath.size());
            recentChanged = true;
        }
    }
    if (recentChanged)
        settings.setValue(pref::Recent, recent);
    const QString lastFile = QDir::cleanPath(settings.text(pref::LastFile));
    if (lastFile == oldPath)
        settings.setValue(pref::LastFile, newPath);
    else if (lastFile.startsWith(prefix))
        settings.setValue(pref::LastFile, newPath + lastFile.mid(oldPath.size()));
}

void MainWindow::deleteSidebarItem(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists())
        return;
    const QString target = QDir::cleanPath(info.absoluteFilePath());
    InWindowDialog dialog(this, tr("Delete"));
    auto *label = new QLabel(tr("Move “%1” to the trash?").arg(info.fileName()));
    label->setWordWrap(true);
    dialog.body()->addWidget(label);
    dialog.setButtonsRight(true);
    dialog.addButton(tr("Cancel"), 0, InWindowDialog::Role::Cancel);
    dialog.addButton(tr("Delete"), 1, InWindowDialog::Role::Primary);
    if (dialog.exec(0) != 1)
        return;

    const QString prefix = target + QLatin1Char('/');
    QList<QPair<MainWindow *, QString>> affected;
    for (MainWindow *window : openWindows()) {
        if (!window || window->m_path.isEmpty())
            continue;
        const QString winPath = QDir::cleanPath(window->m_path);
        if (winPath == target || winPath.startsWith(prefix)) {
            affected.append({window, window->m_path});
            if (window->m_watcher->files().contains(window->m_path))
                window->m_watcher->removePath(window->m_path);
            // Clear first so the watcher's notice of the move does not reload it.
            window->m_path.clear();
        }
    }

    if (!QFile::moveToTrash(target)) {
        for (const auto &pair : affected) {
            pair.first->m_path = pair.second;
            if (QFileInfo::exists(pair.second))
                pair.first->m_watcher->addPath(pair.second);
        }
        alert(tr("Delete"), tr("Could not move %1 to the trash.").arg(QDir::toNativeSeparators(target)));
        return;
    }

    Settings &settings = Settings::instance();
    QStringList recent = settings.list(pref::Recent);
    bool recentChanged = false;
    for (qsizetype i = recent.size() - 1; i >= 0; --i) {
        const QString cleaned = QDir::cleanPath(recent[i]);
        if (cleaned == target || cleaned.startsWith(prefix)) {
            recent.removeAt(i);
            recentChanged = true;
        }
    }
    if (recentChanged)
        settings.setValue(pref::Recent, recent);

    for (const auto &pair : affected) {
        MainWindow *window = pair.first;
        window->m_editor->setBaseDir(QString());
        window->m_editor->setMarkdown(QString());
        window->m_source->setMarkdown(QString());
        window->m_crlf = settings.text(pref::LineEnding) == QLatin1String("crlf");
        window->m_encoding = QStringLiteral("UTF-8");
        window->updateTitle();
        window->updateOutline();
        window->updateCounts();
    }
}

void MainWindow::fillFileTreeContextMenu(QMenu *menu, const QString &targetPath)
{
    MenuStyle::markContextMenu(menu);
    if (m_folder.isEmpty()) {
        menu->addAction(tr("Open Folder..."), this, &MainWindow::openFolder);
        return;
    }

    const QString cleanRoot = QDir::cleanPath(QFileInfo(m_folder).absoluteFilePath());
    const QString resolved = targetPath.isEmpty() ? cleanRoot : QDir::cleanPath(QFileInfo(targetPath).absoluteFilePath());
    const QFileInfo info(resolved);
    const bool exists = info.exists();
    const bool isFile = exists && info.isFile();
    const bool isRoot = !exists || resolved == cleanRoot;
    const QString targetDir = isFile ? info.absolutePath() : (exists ? resolved : cleanRoot);

    if (isFile) {
        menu->addAction(tr("Open in New Window"), this, [resolved] {
            auto *window = new MainWindow;
            window->openFile(resolved);
            window->show();
        });
        menu->addSeparator();
    }

    menu->addAction(tr("New File..."), this, [this, targetDir] { newFileInFolder(targetDir); });
    menu->addAction(tr("New Folder..."), this, [this, targetDir] { newSubfolderIn(targetDir); });
    menu->addSeparator();
    menu->addAction(tr("Copy File Path"), this, [resolved] {
        QApplication::clipboard()->setText(QDir::toNativeSeparators(resolved));
    });
    menu->addAction(tr("Open File Location"), this, [targetDir] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(targetDir));
    });

    if (!isRoot && exists) {
        menu->addSeparator();
        menu->addAction(tr("Rename..."), this, [this, resolved] { renameSidebarItem(resolved); });
        menu->addAction(tr("Delete..."), this, [this, resolved] { deleteSidebarItem(resolved); });
    }
}

void MainWindow::showFileTreeContextMenu(const QPoint &globalPos, const QString &targetPath)
{
    QMenu menu(this);
    fillFileTreeContextMenu(&menu, targetPath);
    if (!menu.isEmpty())
        menu.exec(globalPos);
}

void MainWindow::buildFooter()
{
    m_footer = new QWidget;
    m_footer->setObjectName(QStringLiteral("footer"));
    m_footer->setFixedHeight(32);
    auto *layout = new QHBoxLayout(m_footer);
    layout->setContentsMargins(8, 0, 14, 0);
    layout->setSpacing(2);
    m_sidebarButton = new QToolButton;
    m_sidebarButton->setToolTip(tr("Toggle Sidebar (Ctrl+Shift+L)"));
    m_sourceButton = new QToolButton;
    m_sourceButton->setToolTip(tr("Source Code Mode (Ctrl+/)"));
    m_sourceButton->setCheckable(true);
    m_exitSource = new QToolButton;
    m_exitSource->setObjectName(QStringLiteral("exitSource"));
    m_exitSource->setText(tr("Exit Source Code Mode"));
    m_exitSource->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_exitSource->setToolTip(tr("Exit Source Code Mode (Ctrl+/)"));
    m_exitSource->hide();
    m_countButton = new QToolButton;
    m_countButton->setToolTip(tr("Word Count"));
    for (QToolButton *button : {m_sidebarButton, m_sourceButton, m_exitSource, m_countButton}) {
        button->setAutoRaise(true);
        if (button != m_exitSource)
            button->setObjectName(QStringLiteral("footerButton"));
        button->setFocusPolicy(Qt::NoFocus);
        button->setIconSize(QSize(14, 14));
    }
    connect(m_sidebarButton, &QToolButton::clicked, this, [this] { setSidebarVisible(!m_sidebar->isVisible()); });
    connect(m_sourceButton, &QToolButton::clicked, this, [this] { setSourceMode(!isSourceMode()); });
    connect(m_exitSource, &QToolButton::clicked, this, [this] { setSourceMode(false); });
    connect(m_countButton, &QToolButton::clicked, this, [this] { toggleWordCount(); });
    layout->addWidget(m_exitSource);
    layout->addWidget(m_sidebarButton);
    layout->addWidget(m_sourceButton);
    layout->addStretch(1);
    layout->addWidget(m_countButton);
}

WordCountPopover::Counts MainWindow::counts() const
{
    WordCountPopover::Counts counts;
    const QList<Block> sourceBlocks = isSourceMode() ? blocksFromMarkdown(m_source->markdown()) : QList<Block>();
    const QList<Block> &blocks = isSourceMode() ? sourceBlocks : m_editor->blocks();
    counts.words = MarkdownEditor::wordCountOf(blocks);
    counts.characters = MarkdownEditor::characterCountOf(blocks);
    counts.lines = MarkdownEditor::lineCountOf(blocks);
    // Typora rounds reading time up, at the speed set in Preferences › Appearance.
    const int speed = std::max(1, Settings::instance().number(pref::ReadingSpeed));
    counts.minutes = counts.words == 0 ? 0 : (counts.words + speed - 1) / speed;
    if (!isSourceMode() && m_editor->hasSelection()) {
        const QList<Block> selected = blocksFromMarkdown(m_editor->selectedMarkdown());
        counts.selection = true;
        counts.selectedWords = MarkdownEditor::wordCountOf(selected);
        counts.selectedCharacters = MarkdownEditor::characterCountOf(selected);
    }
    return counts;
}

void MainWindow::toggleWordCount()
{
    if (!m_wordCount) {
        m_wordCount = new WordCountPopover(this);
        m_wordCount->setTheme(m_theme);
    }
    if (m_wordCount->isVisible()) {
        m_wordCount->hide();
        return;
    }
    m_wordCount->setCounts(counts());
    m_wordCount->popUp(m_countButton);
}

void MainWindow::updateFooterIcons()
{
    const QColor faint = m_theme.dark ? m_theme.muted : QColor(0x77, 0x77, 0x77);
    m_sidebarButton->setIcon(menuIcon(m_sidebar->isVisibleTo(this) ? QStringLiteral("left") : QStringLiteral("right"), faint, 14));
    m_sourceButton->setIcon(menuIcon(QStringLiteral("source"), faint, 14));
    m_exitSource->setIcon(menuIcon(QStringLiteral("source"), faint, 14));
    m_newFileButton->setIcon(menuIcon(QStringLiteral("plus"), faint, 14));
    m_folderButton->setIcon(menuIcon(QStringLiteral("folder"), faint, 16));
}

void MainWindow::setSidebarVisible(bool visible)
{
    m_sidebar->setVisible(visible);
    // Remembered separately while source mode is hiding the sidebar, so leaving
    // source mode puts back what the user last asked for rather than the hide.
    if (isSourceMode())
        m_sidebarBeforeSource = visible;
    m_sidebarAction->setChecked(visible);
    updateFooterIcons();
    if (!isSourceMode())
        Settings::instance().setValue(pref::Sidebar, visible);
}

void MainWindow::setOutlineShown(bool outline)
{
    m_sidebarStack->setCurrentIndex(outline ? 1 : 0);
    m_outlineTab->setChecked(outline);
    m_filesTab->setChecked(!outline);
    m_outlineAction->setChecked(outline);
    m_filesAction->setChecked(!outline);
    Settings::instance().setValue(pref::SidebarOutline, outline);
}

void MainWindow::updateOutline()
{
    const QList<MarkdownEditor::Heading> headings =
        isSourceMode() ? MarkdownEditor::headingsOf(blocksFromMarkdown(m_source->markdown())) : m_editor->headings();
    // Typing in a long document changes the outline rarely: when only the
    // headings' places moved, the tree is kept and just told where they are.
    const auto sameTitles = [&] {
        if (headings.size() != m_outlineHeadings.size())
            return false;
        for (qsizetype i = 0; i < headings.size(); ++i) {
            if (headings[i].level != m_outlineHeadings[i].level || headings[i].title != m_outlineHeadings[i].title)
                return false;
        }
        return true;
    };
    if (!m_outlineItems.isEmpty() && sameTitles()) {
        for (qsizetype i = 0; i < headings.size(); ++i) {
            m_outlineItems[i]->setData(0, Qt::UserRole, headings[i].block);
            m_outlineBlocks[i] = headings[i].block;
        }
        m_outlineHeadings = headings;
        m_outlineFollowed = -2;
        followCaretInOutline();
        return;
    }

    m_outline->clear();
    m_outlineHeadings = headings;
    m_outlineItems.clear();
    m_outlineBlocks.clear();
    m_outlineItems.reserve(headings.size());
    m_outlineBlocks.reserve(headings.size());
    QList<QPair<int, QTreeWidgetItem *>> stack;
    for (const MarkdownEditor::Heading &heading : headings) {
        while (!stack.isEmpty() && stack.last().first >= heading.level)
            stack.removeLast();
        auto *item = stack.isEmpty() ? new QTreeWidgetItem(m_outline) : new QTreeWidgetItem(stack.last().second);
        item->setText(0, heading.title.isEmpty() ? tr("(untitled)") : heading.title);
        item->setToolTip(0, heading.title);
        item->setData(0, Qt::UserRole, heading.block);
        stack.append({heading.level, item});
        m_outlineItems.append(item);
        m_outlineBlocks.append(heading.block);
    }
    m_outline->expandAll();
    m_outlineFollowed = -2;
    followCaretInOutline();
}

void MainWindow::followCaretInOutline()
{
    // Called on every caret move: a binary search over the headings' blocks
    // (kept in document order) instead of a walk over the whole tree.
    const int block = isSourceMode() ? -1 : m_editor->caretBlock();
    if (block == m_outlineFollowed)
        return;
    m_outlineFollowed = block;
    const auto after = std::upper_bound(m_outlineBlocks.cbegin(), m_outlineBlocks.cend(), block);
    if (after == m_outlineBlocks.cbegin())
        return;
    QTreeWidgetItem *best = m_outlineItems.at(after - m_outlineBlocks.cbegin() - 1);
    if (m_outline->currentItem() != best) {
        const QSignalBlocker blocker(m_outline);
        m_outline->setCurrentItem(best);
    }
}

void MainWindow::updateCounts()
{
    const int words = isSourceMode() ? MarkdownEditor::wordCountOf(blocksFromMarkdown(m_source->markdown()))
                                     : m_editor->wordCount();
    // With a selection, as in Typora: "3 / 120 Words".
    const int selected = isSourceMode() || !m_editor->hasSelection() ? 0 : m_editor->selectionWordCount();
    if (selected > 0)
        m_countButton->setText(tr("%1 / %n Words", nullptr, words).arg(selected));
    else
        m_countButton->setText(tr("%n Words", nullptr, words));
    if (m_wordCount && m_wordCount->isVisible())
        m_wordCount->setCounts(counts());
}

// ---- Theme -------------------------------------------------------------------------------------

void MainWindow::setTheme(const QString &name)
{
    // While the system is dark and a separate theme is kept for it, the menu chooses that one.
    Settings::instance().setValue(usesDarkTheme() ? pref::DarkTheme : pref::Theme, name);
}

bool MainWindow::usesDarkTheme()
{
    return Settings::instance().flag(pref::SeparateDarkTheme)
        && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
}

EditorTheme MainWindow::effectiveTheme()
{
    const Settings &settings = Settings::instance();
    EditorTheme theme = EditorTheme::byName(settings.text(usesDarkTheme() ? pref::DarkTheme : pref::Theme));
    if (!settings.flag(pref::FontSizeAuto))
        theme.fontSize = std::clamp(settings.number(pref::FontSize), 8, 48);
    return theme;
}

void MainWindow::updateTheme()
{
    m_theme = effectiveTheme();
    m_editor->setTheme(m_theme);
    m_source->setTheme(m_theme);
    for (QAction *a : m_themeGroup->actions())
        a->setChecked(a->text() == m_theme.name);
    applyChrome();
}

void MainWindow::applySetting(const QString &key)
{
    using namespace pref;
    const Settings &settings = Settings::instance();
    const auto is = [&key](const char *name) { return key == QLatin1StringView(name); };
    if (is(Theme) || is(DarkTheme) || is(SeparateDarkTheme) || is(FontSizeAuto) || is(FontSize)) {
        updateTheme();
    } else if (is(StatusBar)) {
        m_footer->setVisible(settings.flag(StatusBar));
        m_statusAction->setChecked(settings.flag(StatusBar));
    } else if (is(AutoSave)) {
        const QSignalBlocker blocker(m_autosaveAction);
        m_autosaveAction->setChecked(settings.flag(AutoSave));
    } else if (is(Recent) || is(RecordRecent)) {
        rebuildRecent();
    } else if (is(Zoom)) {
        if (!qFuzzyCompare(settings.real(Zoom), m_zoom))
            setZoom(settings.real(Zoom));
    } else if (is(FocusMode)) {
        m_editor->setFocusMode(settings.flag(FocusMode));
        m_focusAction->setChecked(settings.flag(FocusMode));
    } else if (is(TypewriterMode)) {
        m_editor->setTypewriterMode(settings.flag(TypewriterMode));
        m_typewriterAction->setChecked(settings.flag(TypewriterMode));
    } else if (is(CollapsibleOutline)) {
        // Typora's outline is flat unless asked to fold.
        m_outline->setCollapsible(settings.flag(CollapsibleOutline));
    } else if (is(ImageRelative)) {
        m_editor->setPreferRelativeImagePaths(settings.flag(ImageRelative));
    } else if (is(MathNumbering)) {
        m_editor->setAutoNumberMath(settings.flag(MathNumbering));
    }
}

void MainWindow::applyChrome()
{
    const EditorTheme &t = m_theme;
    const QColor sideText = t.sidebarText;
    const QColor faint = t.dark ? t.muted : QColor(0x77, 0x77, 0x77);
    QPalette palette = QApplication::palette();
    palette.setColor(QPalette::Window, t.background);
    palette.setColor(QPalette::Base, t.background);
    palette.setColor(QPalette::Text, t.text);
    palette.setColor(QPalette::WindowText, t.text);
    palette.setColor(QPalette::Button, t.sidebarBackground);
    palette.setColor(QPalette::ButtonText, t.text);
    palette.setColor(QPalette::Highlight, t.selection);
    palette.setColor(QPalette::HighlightedText, t.dark ? QColor(Qt::white) : t.text);
    palette.setColor(QPalette::PlaceholderText, faint);
    setPalette(palette);

    const QString sheet = QStringLiteral(
        "QMainWindow { background: %1; }"
        "QMenuBar { background: %2; color: %3; border: none; }"
        "QMenuBar::item { padding: 4px 6px; background: transparent; }"
        "QMenuBar::item:selected { background: %4; border-radius: 3px; }"
        "#sidebar, #sidebarTabs, #sidebarFooter, #sidebar QTreeView, #sidebar QTreeWidget,"
        " #sidebar QStackedWidget > QWidget { background: %2; color: %3; }"
        "#sidebar QTreeView, #sidebar QTreeWidget { border: none; outline: 0; }"
        "#fileTree::item { height: 29px; border: none; }"
        "#outline { padding-top: 4px; }"
        "#outline::item { height: 26px; border: none; padding-left: 14px; }"
        "#sidebarTab { border: none; border-bottom: 4px solid transparent; padding: 6px 0 5px 0; color: %6; font-size: 14px; }"
        "#sidebarTab:checked { color: %3; border-bottom: 4px solid %3; font-weight: bold; }"
        "#folderRow { color: %6; font-size: 14px; border: none; padding-left: 10px; text-align: left; }"
        "#folderRow:hover { background: %5; }"
        "#openFolder { color: %6; padding: 30px 6px; border: none; background: transparent; font-size: 13px; }"
        "#openFolder:hover { color: %3; }"
        "#footer { background: %1; }"
        "#footerButton, #exitSource { color: %6; border: none; padding: 3px 6px; font-size: 12px; }"
        "#footerButton:hover, #exitSource:hover { color: %3; background: %5; border-radius: 3px; }"
        "#footerButton:checked { color: %3; }"
        "#menuButtons QToolButton { border: 1px solid %7; border-radius: 3px; background: %1; }"
        "#menuButtons QToolButton:hover { background: %5; }"
        "QSplitter::handle { background: %7; }"
        // Typora's scroll bars: an 8 px grey thumb, no arrows.
        "QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }"
        "QScrollBar::handle:vertical { background: %8; border-radius: 4px; min-height: 30px; margin: 1px; }"
        "QScrollBar::handle:vertical:hover { background: %9; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"
        "QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }"
        "QScrollBar::handle:horizontal { background: %8; border-radius: 4px; min-width: 30px; margin: 1px; }"
        "QScrollBar::handle:horizontal:hover { background: %9; }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }")
                              .arg(t.background.name(), t.sidebarBackground.name(), sideText.name(),
                                   t.sidebarActive.name(), t.sidebarHover.name(), faint.name(), t.border.name(),
                                   colorName(t.dark ? QColor(255, 255, 255, 60) : QColor(0, 0, 0, 77)),
                                   colorName(t.dark ? QColor(255, 255, 255, 100) : QColor(0, 0, 0, 110)));
    // Menus are drawn by MenuStyle, in the theme's colours.
    MenuStyle::Colors menu;
    if (t.dark) {
        menu.panel = t.sidebarBackground;
        menu.text = t.text;
        menu.disabled = t.muted.darker(130);
        menu.shortcut = t.muted;
        menu.hover = QColor(255, 255, 255, 22);
        menu.separator = QColor(255, 255, 255, 28);
        menu.shadow = QColor(0, 0, 0, 160);
    }
    MenuStyle::setColors(menu);
    setStyleSheet(sheet);
    m_find->setTheme(t);
    m_notice->setTheme(t);
    if (m_wordCount)
        m_wordCount->setTheme(t);
    if (m_quickOpen)
        m_quickOpen->setTheme(t);
    // The sidebar's lists draw their own bands, as Typora's.
    SidebarColors side;
    side.text = sideText;
    side.muted = faint;
    side.current = t.dark ? t.sidebarActive : QColor(0xee, 0xee, 0xee);
    side.bar = faint;
    side.hover = t.sidebarHover;
    m_files->setColors(side);
    m_outline->setColors(side);
    static_cast<SidebarIcons *>(m_fileIcons)->color = faint;
    updateFooterIcons();
    if (m_prefs)
        m_prefs->setTheme(t);
}

void MainWindow::showPreferences(const QString &pane)
{
    // Built on first use: most sessions never open it.
    if (!m_prefs) {
        m_prefs = new PreferencesPage;
        m_prefs->setTheme(m_theme);
        m_central->addWidget(m_prefs);
        connect(m_prefs, &PreferencesPage::closeRequested, this, &MainWindow::hidePreferences);
        connect(m_prefs, &PreferencesPage::turnOffModesRequested, this, [this] {
            setFocusMode(false);
            setTypewriterMode(false);
        });
    }
    if (!pane.isEmpty())
        m_prefs->showPane(pane);
    m_central->setCurrentWidget(m_prefs);
    m_prefs->setFocus();
}

void MainWindow::hidePreferences()
{
    m_central->setCurrentWidget(m_splitter);
    if (isSourceMode())
        m_source->setFocus();
    else
        m_editor->setFocus();
}

void MainWindow::restoreOnLaunch()
{
    const Settings &settings = Settings::instance();
    const QString how = settings.text(pref::OnLaunch);
    if (how == QLatin1String("folder")) {
        const QString folder = settings.text(pref::Folder);
        if (!folder.isEmpty() && QFileInfo(folder).isDir())
            openFolderPath(folder);
    } else if (how == QLatin1String("file")) {
        const QString file = settings.text(pref::LastFile);
        if (!file.isEmpty() && QFileInfo(file).isFile())
            openFile(file);
    } else if (how == QLatin1String("custom")) {
        const QString folder = settings.text(pref::LaunchFolder);
        if (!folder.isEmpty() && QFileInfo(folder).isDir()) {
            openFolderPath(folder);
            setSidebarVisible(true);
            setOutlineShown(false);
        }
    }
}

// ---- Files ---------------------------------------------------------------------------------------

void MainWindow::openPath(const QString &path)
{
    QString local = path;
    if (path.startsWith(QLatin1String("file:"), Qt::CaseInsensitive)) {
        const QUrl url(path);
        if (url.isLocalFile())
            local = url.toLocalFile();
    }
    const QFileInfo info(local);
    if (info.isDir()) {
        openFolderPath(info.absoluteFilePath());
        setSidebarVisible(true);
        setOutlineShown(false);
    } else {
        openFile(info.absoluteFilePath());
    }
}

bool MainWindow::openFile(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists()) {
        // A new file: it is created on the first save.
        m_path = info.absoluteFilePath();
        m_crlf = Settings::instance().text(pref::LineEnding) == QLatin1String("crlf");
        m_editor->setBaseDir(info.absolutePath());
        m_editor->setMarkdown(QString());
        updateTitle();
        return true;
    }
    bool ok = false;
    const QString text = readText(path, &ok);
    if (!ok) {
        alert(tr("Open"), tr("Could not read %1.").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    if (!m_path.isEmpty())
        m_watcher->removePath(m_path);
    m_path = info.absoluteFilePath();
    m_encoding = QStringLiteral("UTF-8");
    m_crlf = text.contains(QLatin1String("\r\n"));
    m_watcher->addPath(m_path);
    m_editor->setBaseDir(info.absolutePath());
    m_editor->setMarkdown(text);
    if (isSourceMode())
        m_source->setMarkdown(m_editor->markdown());
    addRecent(m_path);
    Settings::instance().setValue(pref::LastFile, m_path);
    if (m_folder.isEmpty())
        openFolderPath(info.absolutePath());
    else if (m_fileModel)
        m_files->setCurrentIndex(m_fileModel->index(m_path));
    updateTitle();
    updateOutline();
    updateCounts();
    return true;
}

void MainWindow::openFolderPath(const QString &path)
{
    m_folder = path;
    m_fileModel->setRootPath(path);
    m_files->setRootIndex(m_fileModel->index(path));
    updateFolderRow();
    if (!m_path.isEmpty())
        m_files->setCurrentIndex(m_fileModel->index(m_path));
    Settings::instance().setValue(pref::Folder, path);
}

void MainWindow::newFile()
{
    if (m_path.isEmpty() && !m_editor->isModified() && !m_source->document()->isModified()) {
        m_editor->setMarkdown(QString());
        m_source->setMarkdown(QString());
        m_crlf = Settings::instance().text(pref::LineEnding) == QLatin1String("crlf");
        return;
    }
    auto *window = new MainWindow;
    window->show();
}

void MainWindow::open()
{
    const QString start = m_path.isEmpty() ? (m_folder.isEmpty() ? QDir::homePath() : m_folder)
                                           : QFileInfo(m_path).absolutePath();
    const QString path = QFileDialog::getOpenFileName(this, tr("Open"), start,
                                                      tr("Markdown (*.md *.markdown *.mdown *.mkd *.mkdn *.txt);;All files (*)"));
    if (path.isEmpty())
        return;
    if (m_path.isEmpty() && !m_editor->isModified()) {
        openFile(path);
    } else {
        auto *window = new MainWindow;
        window->openFile(path);
        window->show();
    }
}

void MainWindow::openFolder()
{
    const QString path = QFileDialog::getExistingDirectory(this, tr("Open Folder"),
                                                           m_folder.isEmpty() ? QDir::homePath() : m_folder);
    if (path.isEmpty())
        return;
    openFolderPath(path);
    setSidebarVisible(true);
    setOutlineShown(false);
}

QList<QuickOpenCandidate> MainWindow::quickOpenCandidates() const
{
    QList<QuickOpenCandidate> candidates;
    QSet<QString> seen;
    const Settings &settings = Settings::instance();
    if (settings.flag(pref::RecordRecent)) {
        for (const QString &path : settings.list(pref::Recent)) {
            const QFileInfo info(path);
            if (!info.isFile())
                continue;
            const QString absolute = info.absoluteFilePath();
            if (seen.contains(absolute))
                continue;
            seen.insert(absolute);
            candidates.append({absolute, true});
        }
    }
    if (!m_folder.isEmpty()) {
        static const QStringList filters = {QStringLiteral("*.md"), QStringLiteral("*.markdown"), QStringLiteral("*.mdown"),
                                            QStringLiteral("*.mkd"), QStringLiteral("*.mkdn"), QStringLiteral("*.txt")};
        QDirIterator it(m_folder, filters, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        int count = 0;
        while (it.hasNext() && count < 2000) {
            const QString path = it.next();
            // Hidden directories (and their files) stay out of the list.
            if (path.contains(QStringLiteral("/.")))
                continue;
            const QString absolute = QFileInfo(path).absoluteFilePath();
            if (seen.contains(absolute))
                continue;
            seen.insert(absolute);
            candidates.append({absolute, false});
            ++count;
        }
    }
    return candidates;
}

void MainWindow::openQuickly()
{
    if (!m_quickOpen) {
        m_quickOpen = new QuickOpenPopup(this);
        connect(m_quickOpen, &QuickOpenPopup::fileChosen, this, &MainWindow::openQuickPath);
    }
    if (m_quickOpen->isVisible()) {
        m_quickOpen->hide();
        return;
    }
    m_quickOpen->setTheme(m_theme);
    m_quickOpen->setCandidates(quickOpenCandidates());
    m_quickOpen->open(m_stack);
}

void MainWindow::openQuickPath(const QString &path)
{
    if (path.isEmpty())
        return;
    if (m_central->currentWidget() != m_splitter)
        hidePreferences();
    if (path == m_path) {
        if (isSourceMode())
            m_source->setFocus();
        else
            m_editor->setFocus();
        return;
    }
    const bool untouched = m_path.isEmpty() && !m_editor->isModified() && !m_source->document()->isModified();
    if (untouched) {
        openFile(path);
    } else {
        auto *window = new MainWindow;
        window->openFile(path);
        window->show();
    }
}

void MainWindow::reopenWithEncoding(const QString &codec)
{
    if (m_path.isEmpty() || !QFileInfo::exists(m_path)) {
        alert(tr("Reopen"), tr("Save the file before reopening it with another encoding."));
        return;
    }
    bool ok = false;
    const QString text = readText(m_path, &ok, codec);
    if (!ok) {
        alert(tr("Reopen"), tr("Could not read %1 as %2.").arg(QDir::toNativeSeparators(m_path), codec));
        return;
    }
    m_encoding = codec;
    m_crlf = text.contains(QLatin1String("\r\n"));
    const int caret = isSourceMode() ? m_source->caretOffset() : m_editor->caretOffset();
    m_editor->setMarkdown(text);
    m_editor->setCaretOffset(std::min(caret, int(m_editor->markdown().size())));
    if (isSourceMode()) {
        m_source->setMarkdown(m_editor->markdown());
        m_source->setCaretOffset(m_editor->caretOffset());
        m_source->document()->setModified(false);
    }
    updateTitle();
    updateOutline();
    updateCounts();
}

void MainWindow::moveTo()
{
    QString path = QFileDialog::getSaveFileName(this, tr("Move To"), suggestedSavePath(),
                                                tr("Markdown (*.md *.markdown);;All files (*)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".md");
    path = QFileInfo(path).absoluteFilePath();
    if (path == m_path)
        return;
    const QString old = m_path;
    if (!old.isEmpty())
        m_watcher->removePath(old);
    m_path = path;
    m_editor->setBaseDir(QFileInfo(path).absolutePath());
    if (!writeFile(path)) {
        m_path = old;
        m_editor->setBaseDir(old.isEmpty() ? QString() : QFileInfo(old).absolutePath());
        if (!old.isEmpty() && QFileInfo::exists(old))
            m_watcher->addPath(old);
        return;
    }
    if (!old.isEmpty() && old != path && QFileInfo::exists(old) && !QFile::remove(old))
        alert(tr("Move To"), tr("Saved %1, but could not remove %2.")
                                 .arg(QDir::toNativeSeparators(path), QDir::toNativeSeparators(old)));
    m_watcher->addPath(m_path);
    addRecent(m_path);
    if (m_folder.isEmpty())
        openFolderPath(QFileInfo(m_path).absolutePath());
    else if (m_fileModel)
        m_files->setCurrentIndex(m_fileModel->index(m_path));
    updateTitle();
}

void MainWindow::saveAll()
{
    const QList<MainWindow *> windows = openWindows();
    for (MainWindow *window : windows) {
        if (window)
            window->save();
    }
}

void MainWindow::deleteDocument()
{
    if (m_path.isEmpty() || !QFileInfo::exists(m_path)) {
        alert(tr("Delete"), tr("This document has not been saved."));
        return;
    }
    deleteSidebarItem(m_path);
}

void MainWindow::revealInSidebar()
{
    if (m_path.isEmpty())
        return;
    if (m_folder.isEmpty() || !m_path.startsWith(m_folder))
        openFolderPath(QFileInfo(m_path).absolutePath());
    setSidebarVisible(true);
    setOutlineShown(false);
    if (m_fileModel) {
        const QModelIndex index = m_fileModel->index(m_path);
        m_files->setCurrentIndex(index);
        m_files->scrollTo(index);
    }
}

void MainWindow::openFileLocation()
{
    if (m_path.isEmpty())
        return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_path).absolutePath()));
}

void MainWindow::setLineEnding(bool crlf)
{
    if (m_crlf == crlf)
        return;
    m_crlf = crlf;
    m_editor->markModified();
    if (isSourceMode())
        m_source->document()->setModified(true);
    updateTitle();
}

void MainWindow::setAlwaysOnTop(bool on)
{
    if (bool(windowFlags() & Qt::WindowStaysOnTopHint) == on)
        return;
    setWindowFlag(Qt::WindowStaysOnTopHint, on);
    show();
}

void MainWindow::cycleWindow(int delta)
{
    const QList<MainWindow *> windows = openWindows();
    if (windows.size() < 2)
        return;
    int index = windows.indexOf(this);
    if (index < 0)
        index = 0;
    const int count = int(windows.size());
    MainWindow *next = windows[(index + delta % count + count) % count];
    next->show();
    next->raise();
    next->activateWindow();
}

void MainWindow::openLinkAtCaret()
{
    const QString href = isSourceMode() ? m_source->linkAddressAtCursor() : m_editor->linkAddressAtCaret();
    if (!href.isEmpty())
        openLink(href);
}

void MainWindow::copyLinkAddress()
{
    const QString href = isSourceMode() ? m_source->linkAddressAtCursor() : m_editor->linkAddressAtCaret();
    if (!href.isEmpty())
        QApplication::clipboard()->setText(href);
}

void MainWindow::removeLinkAtCaret()
{
    if (isSourceMode())
        m_source->removeLink();
    else
        m_editor->removeLink();
}

bool MainWindow::writeFile(const QString &path)
{
    QString text = isSourceMode() ? m_source->markdown() : m_editor->markdown();
    if (m_crlf)
        text.replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
    m_writing = true;
    QSaveFile file(path);
    bool ok = file.open(QIODevice::WriteOnly);
    if (ok) {
        file.write(text.toUtf8());
        ok = file.commit();
    }
    // Let the watcher's notice of our own write pass before listening again.
    QTimer::singleShot(400, this, [this] {
        m_writing = false;
        if (!m_path.isEmpty() && QFileInfo::exists(m_path) && !m_watcher->files().contains(m_path))
            m_watcher->addPath(m_path);
    });
    if (!ok) {
        alert(tr("Save"), tr("Could not write %1.").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    m_editor->markSaved();
    m_source->document()->setModified(false);
    updateTitle();
    return true;
}

bool MainWindow::save()
{
    if (m_path.isEmpty() || !QFileInfo(QFileInfo(m_path).absolutePath()).isDir())
        return saveAs();
    return writeFile(m_path);
}

QString MainWindow::suggestedSavePath() const
{
    if (!m_path.isEmpty())
        return m_path;
    const QList<MarkdownEditor::Heading> headings = isSourceMode()
        ? MarkdownEditor::headingsOf(blocksFromMarkdown(m_source->markdown()))
        : m_editor->headings();
    QString name = headings.isEmpty() ? tr("Untitled") : headings.first().title;
    name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral(" "));
    return QDir(m_folder.isEmpty() ? QDir::homePath() : m_folder).filePath(name.trimmed() + QStringLiteral(".md"));
}

bool MainWindow::saveAs()
{
    QString path = QFileDialog::getSaveFileName(this, tr("Save As"), suggestedSavePath(),
                                                tr("Markdown (*.md *.markdown);;All files (*)"));
    if (path.isEmpty())
        return false;
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".md");
    if (!m_path.isEmpty())
        m_watcher->removePath(m_path);
    m_path = QFileInfo(path).absoluteFilePath();
    m_editor->setBaseDir(QFileInfo(m_path).absolutePath());
    const bool ok = writeFile(m_path);
    if (ok) {
        m_watcher->addPath(m_path);
        addRecent(m_path);
        if (m_folder.isEmpty())
            openFolderPath(QFileInfo(m_path).absolutePath());
    }
    return ok;
}

bool MainWindow::maybeSave()
{
    const bool modified = m_editor->isModified() || m_source->document()->isModified();
    if (!modified)
        return true;
    // Typora's prompt, inside the window: Save and Discard on the left, Cancel on the right.
    enum { Cancel, Save, Discard };
    InWindowDialog dialog(this, tr("Save"));
    auto *text = new QLabel(tr("Do you want to save the changes made to this document?\n"
                               "Your changes will be lost if you don't save them."));
    dialog.body()->addWidget(text);
    dialog.addButton(tr("Save"), Save, InWindowDialog::Role::Primary);
    dialog.addButton(tr("Discard Changes"), Discard);
    dialog.addButton(tr("Cancel"), Cancel, InWindowDialog::Role::Cancel);
    const int answer = dialog.exec(Cancel);
    if (answer == Cancel)
        return false;
    if (answer == Save)
        return save();
    return true;
}

void MainWindow::reloadFromDisk()
{
    if (m_path.isEmpty() || !QFileInfo::exists(m_path))
        return;
    bool ok = false;
    const QString text = readText(m_path, &ok);
    if (!ok)
        return;
    const QString current = isSourceMode() ? m_source->markdown() : m_editor->markdown();
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (normalized == current || serializeBlocks(blocksFromMarkdown(normalized)) == current)
        return;
    if (m_editor->isModified() || m_source->document()->isModified()) {
        InWindowDialog dialog(this, tr("File Changed"));
        dialog.body()->addWidget(new QLabel(tr("“%1” was changed on disk. Load the new version and lose your edits?")
                                                .arg(QFileInfo(m_path).fileName())));
        dialog.addButton(tr("Load"), 1, InWindowDialog::Role::Primary);
        dialog.addButton(tr("Keep My Edits"), 0, InWindowDialog::Role::Cancel);
        if (dialog.exec(0) != 1)
            return;
    }
    const int caret = m_editor->caretOffset();
    m_editor->setMarkdown(text);
    m_editor->setCaretOffset(std::min(caret, int(text.size())));
    if (isSourceMode())
        m_source->setMarkdown(m_editor->markdown());
    updateTitle();
    updateOutline();
}

void MainWindow::addRecent(const QString &path)
{
    Settings &settings = Settings::instance();
    if (!settings.flag(pref::RecordRecent))
        return;
    QStringList recent = settings.list(pref::Recent);
    recent.removeAll(path);
    recent.prepend(path);
    while (recent.size() > MaxRecent)
        recent.removeLast();
    settings.setValue(pref::Recent, recent);
}

void MainWindow::rebuildRecent()
{
    if (!m_recentMenu)
        return;
    m_recentMenu->clear();
    const QStringList recent = Settings::instance().list(pref::Recent);
    for (const QString &path : recent) {
        QAction *a = m_recentMenu->addAction(QDir::toNativeSeparators(path));
        connect(a, &QAction::triggered, this, [this, path] {
            if (m_path.isEmpty() && !m_editor->isModified())
                openFile(path);
            else if (path != m_path) {
                auto *window = new MainWindow;
                window->openFile(path);
                window->show();
            }
        });
    }
    if (!recent.isEmpty()) {
        m_recentMenu->addSeparator();
        m_recentMenu->addAction(tr("Clear Items"), this, [this] {
            Settings::instance().remove(pref::Recent);
        });
    }
    m_recentMenu->setEnabled(!recent.isEmpty());
}

QString MainWindow::imageFolder() const
{
    // Preferences › Image › When Insert…; empty means "leave pictures where they are".
    if (m_path.isEmpty())
        return {};
    const Settings &settings = Settings::instance();
    const QString rule = settings.text(pref::ImageInsert);
    const QFileInfo document(m_path);
    const QDir dir = document.absoluteDir();
    if (rule == QLatin1String("folder"))
        return dir.absolutePath();
    if (rule == QLatin1String("assets"))
        return dir.filePath(QStringLiteral("assets"));
    if (rule == QLatin1String("named"))
        return dir.filePath(document.completeBaseName() + QStringLiteral(".assets"));
    if (rule == QLatin1String("custom")) {
        QString folder = settings.text(pref::ImageFolder).trimmed();
        if (folder.isEmpty())
            return {};
        folder.replace(QLatin1String("${filename}"), document.completeBaseName());
        return QDir::cleanPath(QDir::isAbsolutePath(folder) ? folder : dir.filePath(folder));
    }
    return {};
}

QString MainWindow::imageReference(const QString &file) const
{
    // Preferences › Image › Preferred Image Syntax.
    const Settings &settings = Settings::instance();
    QString out = file;
    if (!m_path.isEmpty() && settings.flag(pref::ImageRelative)) {
        const QString relative = QDir(QFileInfo(m_path).absolutePath()).relativeFilePath(file);
        // Far away pictures read better as absolute paths.
        if (!relative.startsWith(QLatin1String("../../../"))) {
            out = relative;
            if (settings.flag(pref::ImageDotSlash) && !relative.startsWith(QLatin1String("../")))
                out = QStringLiteral("./") + relative;
        }
    }
    if (settings.flag(pref::ImageEscape))
        out = QString::fromUtf8(QUrl::toPercentEncoding(out, "/:.-_~()!*'+,;=@&$#"));
    return out;
}

QString MainWindow::savePastedImage(const QImage &image)
{
    // Where the rules say; otherwise next to the document in "assets", and
    // for unsaved documents in the pictures folder.
    QString folder = imageFolder();
    if (folder.isEmpty() && !m_path.isEmpty())
        folder = QDir(QFileInfo(m_path).absolutePath()).filePath(QStringLiteral("assets"));
    if (folder.isEmpty())
        folder = QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).filePath(QStringLiteral("open-typora"));
    QDir().mkpath(folder);
    const QString name = QStringLiteral("image-%1.png").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMddHHmmsszzz")));
    const QString path = QDir(folder).filePath(name);
    if (!image.save(path, "PNG"))
        return {};
    return imageReference(path);
}

QString MainWindow::imagePathFor(const QString &path)
{
    const QUrl url(path);
    if (!url.scheme().isEmpty() && url.scheme().size() > 1 && !url.isLocalFile())
        return path; // An online picture: applying the rules to those would mean downloading it.
    QString file = url.isLocalFile() ? url.toLocalFile() : path;
    const QString folder = imageFolder();
    if (!folder.isEmpty() && Settings::instance().flag(pref::ImageApplyLocal)
        && QFileInfo(file).absolutePath() != QDir(folder).absolutePath() && QFileInfo(file).isFile()) {
        QDir().mkpath(folder);
        const QFileInfo source(file);
        QString target = QDir(folder).filePath(source.fileName());
        for (int n = 1; QFileInfo::exists(target); ++n)
            target = QDir(folder).filePath(QStringLiteral("%1-%2.%3").arg(source.completeBaseName()).arg(n).arg(source.suffix()));
        if (QFile::copy(file, target))
            file = target;
    }
    return imageReference(file);
}

QString MainWindow::exportSuffix(const QString &format)
{
    return format == QLatin1String("pdf") ? QStringLiteral(".pdf") : QStringLiteral(".html");
}

void MainWindow::exportAs(const QString &format)
{
    setSourceMode(false);
    const QString base = m_path.isEmpty() ? QDir(QDir::homePath()).filePath(tr("Untitled"))
                                          : QFileInfo(m_path).absolutePath() + QLatin1Char('/') + QFileInfo(m_path).completeBaseName();
    const bool pdf = format == QLatin1String("pdf");
    QString path = QFileDialog::getSaveFileName(this, pdf ? tr("Export PDF") : tr("Export HTML"), base + exportSuffix(format),
                                                pdf ? tr("PDF (*.pdf)") : tr("HTML (*.html *.htm)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += exportSuffix(format);
    exportTo(format, path);
}

bool MainWindow::exportTo(const QString &format, const QString &path)
{
    setSourceMode(false);
    const Settings &settings = Settings::instance();
    const QString title = m_path.isEmpty() ? tr("Untitled") : QFileInfo(m_path).completeBaseName();
    bool ok = false;
    if (format == QLatin1String("pdf")) {
        // Dark themes print badly; the PDF takes the light one unless told otherwise.
        const QString themeName = settings.text(pref::PdfTheme);
        EditorTheme theme = EditorTheme::byName(!themeName.isEmpty() ? themeName
                                                : m_theme.dark ? QStringLiteral("Github") : m_theme.name);
        theme.fontSize = m_theme.fontSize;
        QPdfWriter writer(path);
        writer.setResolution(300);
        writer.setTitle(title);
        writer.setCreator(QStringLiteral("Open Typora"));
        writer.setAuthor(settings.text(pref::PdfAuthor));
        static const QHash<QString, QPageSize::PageSizeId> papers = {
            {QStringLiteral("A3"), QPageSize::A3},         {QStringLiteral("A4"), QPageSize::A4},
            {QStringLiteral("A5"), QPageSize::A5},         {QStringLiteral("B5"), QPageSize::B5},
            {QStringLiteral("Letter"), QPageSize::Letter}, {QStringLiteral("Legal"), QPageSize::Legal}};
        writer.setPageSize(QPageSize(papers.value(settings.text(pref::PdfPaper), QPageSize::A4)));
        const qreal margin = std::clamp(settings.number(pref::PdfMargin), 0, 60);
        writer.setPageMargins(QMarginsF(margin, margin, margin, margin), QPageLayout::Millimeter);
        PrintOptions options;
        options.header = settings.text(pref::PdfHeader);
        options.footer = settings.text(pref::PdfFooter);
        options.title = title;
        options.author = settings.text(pref::PdfAuthor);
        options.pageBreakOnTopHeadings = settings.flag(pref::PdfPageBreak);
        ok = printDocument(m_editor, &writer, theme, options);
    } else {
        const QString themeName = settings.text(pref::HtmlTheme);
        EditorTheme theme = themeName.isEmpty() ? m_theme : EditorTheme::byName(themeName);
        HtmlOptions options;
        options.styled = format != QLatin1String("html-plain");
        options.outline = settings.flag(pref::HtmlOutline);
        options.autoNumberMath = settings.flag(pref::MathNumbering);
        options.head = settings.text(pref::HtmlHead);
        options.body = settings.text(pref::HtmlBody);
        QSaveFile file(path);
        ok = file.open(QIODevice::WriteOnly)
            && file.write(exportToHtml(m_editor->blocks(), theme, title, m_editor->baseDir(), options).toUtf8()) >= 0
            && file.commit();
    }
    if (!ok) {
        alert(tr("Export"), tr("Could not write %1.").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    // Remembered for "Export with Previous".
    Settings::instance().setValue(pref::ExportPrevious, format);
    m_lastExport = path;
    m_lastExportFormat = format;
    const QUrl file = QUrl::fromLocalFile(path);
    const QUrl folder = QUrl::fromLocalFile(QFileInfo(path).absolutePath());
    if (settings.flag(pref::OpenExportedFile))
        QDesktopServices::openUrl(file);
    if (settings.flag(pref::OpenExportedFolder))
        QDesktopServices::openUrl(folder);
    m_notice->notify(QString(), tr("Exported to <b>%1</b>").arg(QFileInfo(path).fileName().toHtmlEscaped()),
                     QDir::toNativeSeparators(QFileInfo(path).absolutePath()),
                     {{tr("Open"), [file] { QDesktopServices::openUrl(file); }},
                      {tr("Reveal"), [folder] { QDesktopServices::openUrl(folder); }}},
                     8000);
    return true;
}

void MainWindow::exportWithPrevious(bool overwrite)
{
    if (overwrite && !m_lastExport.isEmpty()) {
        exportTo(m_lastExportFormat, m_lastExport);
        return;
    }
    const QString format = Settings::instance().text(pref::ExportPrevious);
    exportAs(format.isEmpty() ? QStringLiteral("pdf") : format);
}

void MainWindow::print()
{
    setSourceMode(false);
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageMargins(QMarginsF(18, 18, 18, 18), QPageLayout::Millimeter);
    QPrintDialog dialog(&printer, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    printDocument(m_editor, &printer, EditorTheme::byName(m_theme.dark ? QStringLiteral("Github") : m_theme.name));
}

// ---- View ---------------------------------------------------------------------------------------

void MainWindow::setSourceMode(bool on)
{
    if (on == isSourceMode()) {
        m_sourceAction->setChecked(on);
        m_sourceButton->setChecked(on);
        return;
    }
    if (on) {
        m_sidebarBeforeSource = m_sidebar->isVisible();
        const bool modified = m_editor->isModified();
        m_source->setMarkdown(m_editor->markdown());
        m_source->document()->setModified(modified);
        m_source->setCaretOffset(m_editor->caretOffset());
        m_stack->setCurrentWidget(m_source);
        m_source->setFocus();
        // Typora hides the sidebar for source mode and brings it back on exit.
        m_sidebar->setVisible(false);
        m_sidebarAction->setChecked(false);
    } else {
        const QString text = m_source->markdown();
        const bool modified = m_source->document()->isModified();
        if (text != m_editor->markdown()) {
            // Keep the formatted view's undo history: the switch is one step.
            m_editor->selectAll();
            m_editor->insertMarkdown(text);
        }
        if (!modified)
            m_editor->markSaved();
        m_editor->setCaretOffset(m_source->caretOffset());
        m_stack->setCurrentWidget(m_editor);
        m_editor->setFocus();
        m_sidebar->setVisible(m_sidebarBeforeSource);
        m_sidebarAction->setChecked(m_sidebarBeforeSource);
    }
    m_sourceAction->setChecked(on);
    m_sourceButton->setChecked(on);
    m_exitSource->setVisible(on);
    m_sidebarButton->setVisible(!on);
    m_sourceButton->setVisible(!on);
    m_find->setSourceEditor(on ? m_source : nullptr);
    updateFooterIcons();
    updateTitle();
}

void MainWindow::updateTitle()
{
    const bool modified = isSourceMode() ? m_source->document()->isModified() || m_editor->isModified()
                                         : m_editor->isModified();
    const QString name = m_path.isEmpty() ? tr("Untitled") : QFileInfo(m_path).fileName();
    setWindowTitle(QStringLiteral("%1%2 - Open Typora").arg(name, modified ? QStringLiteral("•") : QString()));
    setWindowFilePath(m_path);
    setWindowModified(modified);
}

void MainWindow::showFind(bool replace)
{
    m_find->setSourceEditor(isSourceMode() ? m_source : nullptr);
    m_find->open(replace);
}

void MainWindow::zoom(int steps)
{
    setZoom(m_zoom + 0.1 * steps);
}

void MainWindow::setZoom(qreal zoom)
{
    m_zoom = std::clamp(std::round(zoom * 10) / 10, 0.5, 3.0);
    m_editor->setZoom(m_zoom);
    m_source->setZoom(m_zoom);
    Settings::instance().setValue(pref::Zoom, m_zoom);
}

void MainWindow::openLink(const QString &href)
{
    if (href.startsWith(QLatin1Char('#'))) {
        // A heading in this document.
        const QString target = href.mid(1).toLower();
        for (const MarkdownEditor::Heading &heading : m_editor->headings()) {
            QString slug = heading.title.toLower();
            slug.replace(QRegularExpression(QStringLiteral("[^\\w\\- ]")), QString());
            slug.replace(QLatin1Char(' '), QLatin1Char('-'));
            if (slug == target || heading.title.toLower() == target) {
                m_editor->goToBlock(heading.block);
                return;
            }
        }
        return;
    }
    QUrl url(href);
    if (url.isRelative()) {
        const QString local = ImageStore::localPath(href.section(QLatin1Char('#'), 0, 0), m_editor->baseDir());
        const QString suffix = QFileInfo(local).suffix().toLower();
        if ((suffix == QLatin1String("md") || suffix == QLatin1String("markdown")
             || suffix == QLatin1String("mdown") || suffix == QLatin1String("mkd")
             || suffix == QLatin1String("mkdn"))
            && QFileInfo::exists(local)) {
            auto *window = new MainWindow;
            window->openFile(local);
            window->show();
            return;
        }
        url = QUrl::fromLocalFile(local);
    }
    QDesktopServices::openUrl(url);
}

void MainWindow::alert(const QString &title, const QString &text)
{
    InWindowDialog dialog(this, title);
    auto *label = new QLabel(text);
    label->setWordWrap(true);
    dialog.body()->addWidget(label);
    dialog.setButtonsRight(true);
    dialog.addButton(tr("OK"), 0, InWindowDialog::Role::Primary);
    dialog.exec();
}

void MainWindow::insertTableDialog()
{
    // Typora's dialog: columns and rows, the header row counted among the rows.
    InWindowDialog dialog(this, tr("Insert Table"));
    auto *fields = new QHBoxLayout;
    fields->setSpacing(10);
    // Plain fields, as Typora's, that take whole numbers only.
    auto *columns = new QLineEdit(QStringLiteral("3"));
    columns->setValidator(new QIntValidator(1, 30, columns));
    auto *rows = new QLineEdit(QStringLiteral("4"));
    rows->setValidator(new QIntValidator(2, 200, rows));
    for (QLineEdit *field : {columns, rows})
        field->setMinimumWidth(110);
    fields->addWidget(new QLabel(tr("Columns")));
    fields->addWidget(columns, 1);
    fields->addSpacing(2);
    fields->addWidget(new QLabel(tr("Rows")));
    fields->addWidget(rows, 1);
    dialog.body()->addLayout(fields);
    dialog.setButtonsRight(true);
    dialog.addButton(tr("Cancel"), 0);
    dialog.addButton(tr("OK"), 1, InWindowDialog::Role::Primary);
    columns->selectAll();
    if (dialog.exec(0) != 1)
        return;
    m_editor->insertTable(std::clamp(rows->text().toInt(), 2, 200) - 1, std::clamp(columns->text().toInt(), 1, 30));
}

void MainWindow::setFocusMode(bool on)
{
    m_editor->setFocusMode(on);
    m_focusAction->setChecked(on);
    Settings::instance().setValue(pref::FocusMode, on);
    if (on)
        m_notice->notify(QStringLiteral("focusMode"), tr("<b>Focus Mode</b> has been turned on."),
                         tr("You could turn it off from `View` menu."));
    else if (m_notice->currentId() == QLatin1String("focusMode"))
        m_notice->dismiss();
}

void MainWindow::setTypewriterMode(bool on)
{
    m_editor->setTypewriterMode(on);
    m_typewriterAction->setChecked(on);
    Settings::instance().setValue(pref::TypewriterMode, on);
    if (on)
        m_notice->notify(QStringLiteral("typewriterMode"), tr("<b>Typewriter Mode</b> has been turned on."),
                         tr("You could turn it off from `View` menu."));
    else if (m_notice->currentId() == QLatin1String("typewriterMode"))
        m_notice->dismiss();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_autosaveAction->isChecked() && !m_path.isEmpty() && (m_editor->isModified() || m_source->document()->isModified()))
        save();
    if (!maybeSave()) {
        event->ignore();
        return;
    }
    Settings::instance().setValue(pref::Geometry, saveGeometry());
    event->accept();
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
}

} // namespace ot
