#include "MainWindow.h"

#include "Exporter.h"
#include "FindBar.h"
#include "ImageStore.h"
#include "InWindowDialog.h"
#include "MainWindow_p.h"
#include "MenuStyle.h"
#include "NotificationBar.h"
#include "PreferencesPage.h"
#include "Settings.h"
#include "SidebarViews.h"
#include "SourceEditor.h"

#include <QActionGroup>
#include <QApplication>
#include <QDesktopServices>
#include <QFileSystemWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyleHints>
#include <QToolButton>
#include <QVBoxLayout>

namespace ot {

namespace {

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

} // namespace ot
