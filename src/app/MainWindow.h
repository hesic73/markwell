#pragma once

#include "EditorTheme.h"
#include "MarkdownEditor.h"
#include "QuickOpen.h"
#include "WordCountPopover.h"

#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QTimer>

class QAbstractFileIconProvider;
class QAction;
class QActionGroup;
class QFileSystemModel;
class QLabel;
class QMenu;
class QSplitter;
class QStackedWidget;
class QToolButton;
class QTreeView;
class QTreeWidget;
class QTreeWidgetItem;
class QFileSystemWatcher;

namespace ot {

class FileTree;
class FindBar;
class OutlineTree;
class NotificationBar;
class PreferencesPage;
class MarkdownEditor;
class SourceEditor;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    /// Opens a file in this window, or a folder in its sidebar.
    void openPath(const QString &path);
    bool openFile(const QString &path);
    QString filePath() const { return m_path; }
    MarkdownEditor *editor() const { return m_editor; }
    bool isSourceMode() const;
    /// Populates the sidebar file tree's right-click menu for `targetPath` (empty = root folder).
    void fillFileTreeContextMenu(QMenu *menu, const QString &targetPath);
    /// What a window opened without files shows: see Preferences › Files › On Launch.
    void restoreOnLaunch();
    void showPreferences(const QString &pane = {});
    void hidePreferences();

protected:
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void buildMenus();
    void buildSidebar();
    void buildFooter();
    void updateFolderRow();
    void updateFooterIcons();
    void newFileInFolder(const QString &dir = {});
    void newSubfolderIn(const QString &dir);
    void renameSidebarItem(const QString &path);
    void deleteSidebarItem(const QString &path);
    void showFileTreeContextMenu(const QPoint &globalPos, const QString &targetPath);
    void toggleWordCount();
    WordCountPopover::Counts counts() const;
    QAction *action(QMenu *menu, const QString &text, const QKeySequence &shortcut, std::function<void()> slot);

    // Files
    void newFile();
    void open();
    void openFolder();
    void openFolderPath(const QString &path);
    void openQuickly();
    void openQuickPath(const QString &path);
    QList<QuickOpenCandidate> quickOpenCandidates() const;
    void reopenWithEncoding(const QString &codec);
    void moveTo();
    void saveAll();
    void deleteDocument();
    void revealInSidebar();
    void openFileLocation();
    bool save();
    bool saveAs();
    bool writeFile(const QString &path);
    bool maybeSave();
    void reloadFromDisk();
    void addRecent(const QString &path);
    void rebuildRecent();
    QString suggestedSavePath() const;
    /// Asks where, then exports: "pdf", "html" or "html-plain".
    void exportAs(const QString &format);
    bool exportTo(const QString &format, const QString &path);
    void exportWithPrevious(bool overwrite);
    static QString exportSuffix(const QString &format);
    void print();
    QString savePastedImage(const QImage &image);
    QString imagePathFor(const QString &path);
    /// Where inserted pictures are copied to, by the preferences; empty to leave them.
    QString imageFolder() const;
    /// How a picture file is written in the Markdown, by the preferences.
    QString imageReference(const QString &file) const;

    // View
    void setTheme(const QString &name);
    /// The theme to show: the dark-mode one while the system is dark, if one is set.
    static EditorTheme effectiveTheme();
    static bool usesDarkTheme();
    void updateTheme();
    /// Brings this window in line with a preference that changed.
    void applySetting(const QString &key);
    void applyChrome();
    void setSidebarVisible(bool visible);
    void setOutlineShown(bool outline);
    void setSourceMode(bool on);
    void setLineEnding(bool crlf);
    void setAlwaysOnTop(bool on);
    void cycleWindow(int delta);
    void openLinkAtCaret();
    void copyLinkAddress();
    void removeLinkAtCaret();
    void updateTitle();
    void updateOutline();
    /// Selects the heading the caret is under.
    void followCaretInOutline();
    void updateCounts();
    void showFind(bool replace);
    void zoom(int steps);
    void setZoom(qreal zoom);
    void openLink(const QString &href);
    /// A message in the window, with OK.
    void alert(const QString &title, const QString &text);
    void insertTableDialog();
    void setFocusMode(bool on);
    void setTypewriterMode(bool on);
    // The context menu (ContextMenu.cpp)
    struct MenuButton {
        QString icon;
        QString tip;
        std::function<void()> slot;
        bool enabled = true;
    };
    void fillContextMenu(QMenu *menu, const QPoint &point);
    /// A row of icon buttons in a menu, as Typora's.
    void addButtonRow(QMenu *menu, const QList<MenuButton> &buttons, int columns);
    void copyAsPlainText();
    void copyAsHtmlCode();
    void saveMathAs(const QString &latex);
    void updateParagraphChecks();

    QString m_path;
    QString m_folder;
    EditorTheme m_theme;
    qreal m_zoom = 1.0;

    MarkdownEditor *m_editor = nullptr;
    SourceEditor *m_source = nullptr;
    QStackedWidget *m_stack = nullptr;
    FindBar *m_find = nullptr;
    NotificationBar *m_notice = nullptr;
    WordCountPopover *m_wordCount = nullptr;
    QStackedWidget *m_central = nullptr;
    PreferencesPage *m_prefs = nullptr;
    QSplitter *m_splitter = nullptr;
    QWidget *m_sidebar = nullptr;
    QToolButton *m_filesTab = nullptr;
    QToolButton *m_outlineTab = nullptr;
    QStackedWidget *m_sidebarStack = nullptr;
    FileTree *m_files = nullptr;
    QToolButton *m_folderButton = nullptr;
    QToolButton *m_openFolderButton = nullptr;
    QToolButton *m_newFileButton = nullptr;
    QAbstractFileIconProvider *m_fileIcons = nullptr;
    QFileSystemModel *m_fileModel = nullptr;
    OutlineTree *m_outline = nullptr;
    // What the outline shows, in document order, for finding the caret's heading quickly.
    QList<MarkdownEditor::Heading> m_outlineHeadings;
    QList<QTreeWidgetItem *> m_outlineItems;
    QList<int> m_outlineBlocks;
    int m_outlineFollowed = -2;
    QWidget *m_footer = nullptr;
    QToolButton *m_sidebarButton = nullptr;
    QToolButton *m_sourceButton = nullptr;
    QToolButton *m_exitSource = nullptr;
    QToolButton *m_countButton = nullptr;
    QuickOpenPopup *m_quickOpen = nullptr;
    QMenu *m_recentMenu = nullptr;
    QMenu *m_tableMenu = nullptr;
    QHash<QString, QAction *> m_actions;
    QActionGroup *m_themeGroup = nullptr;
    QAction *m_sidebarAction = nullptr;
    QAction *m_outlineAction = nullptr;
    QAction *m_filesAction = nullptr;
    QAction *m_sourceAction = nullptr;
    QAction *m_focusAction = nullptr;
    QAction *m_typewriterAction = nullptr;
    QAction *m_autosaveAction = nullptr;
    QAction *m_statusAction = nullptr;
    QAction *m_onTopAction = nullptr;
    QTimer m_outlineTimer;
    QTimer m_countTimer;
    QTimer m_autosaveTimer;
    QFileSystemWatcher *m_watcher = nullptr;
    bool m_writing = false;
    QString m_lastExport;
    QString m_lastExportFormat;
    /// The document's line endings, kept when saving.
    bool m_crlf = false;
    /// Codec last used to read the file; the Reopen menu checks it.
    QString m_encoding = QStringLiteral("UTF-8");
    /// Sidebar visibility to put back when source mode ends. Source mode hides it.
    bool m_sidebarBeforeSource = true;
};

} // namespace ot
