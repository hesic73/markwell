#include "MainWindow.h"

#include "InWindowDialog.h"
#include "MainWindow_p.h"
#include "MenuStyle.h"
#include "Settings.h"
#include "SidebarViews.h"
#include "SourceEditor.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileSystemModel>
#include <QFileSystemWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace ot {

// ---- Sidebar and footer -----------------------------------------------------------------------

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
        window->m_encoding = Utf8;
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

} // namespace ot
