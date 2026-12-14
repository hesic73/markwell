#include "MainWindow.h"

#include "Exporter.h"
#include "InWindowDialog.h"
#include "MainWindow_p.h"
#include "NotificationBar.h"
#include "Settings.h"
#include "SidebarViews.h"
#include "SourceEditor.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileSystemModel>
#include <QFileSystemWatcher>
#include <QLabel>
#include <QMenuBar>
#include <QPdfWriter>
#include <QPrintDialog>
#include <QPrinter>
#include <QSaveFile>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace ot {

namespace {

constexpr int MaxRecent = 12;

/// The text of a file read as `encoding`. False when the file cannot be read
/// or its bytes are not in that encoding.
bool readText(const QString &path, const QString &encoding, QString *text)
{
    QFile file(path);
    QStringDecoder decoder(encoding);
    if (!decoder.isValid() || !file.open(QIODevice::ReadOnly))
        return false;
    *text = decoder(file.readAll());
    return !decoder.hasError();
}

} // namespace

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
        if (!m_path.isEmpty())
            m_watcher->removePath(m_path);
        m_path = info.absoluteFilePath();
        m_encoding = Utf8;
        m_crlf = Settings::instance().text(pref::LineEnding) == QLatin1String("crlf");
        m_editor->setBaseDir(info.absolutePath());
        m_editor->setMarkdown(QString());
        updateTitle();
        return true;
    }
    QString text;
    QString encoding = Utf8;
    if (!readText(path, encoding, &text)) {
        encoding = Latin1;
        if (!readText(path, encoding, &text)) {
            alert(tr("Open"), tr("Could not read %1.").arg(QDir::toNativeSeparators(path)));
            return false;
        }
        m_notice->notify(QString(), tr("<b>%1</b> is not UTF-8.").arg(info.fileName().toHtmlEscaped()),
                         tr("It is shown as Latin-1. Choose its encoding under `File` › `Reopen with Encoding`."));
    }
    if (!m_path.isEmpty())
        m_watcher->removePath(m_path);
    m_path = info.absoluteFilePath();
    m_encoding = encoding;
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
    QString text;
    if (!readText(m_path, codec, &text)) {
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
    QStringEncoder encoder(m_encoding);
    QByteArray bytes = encoder(text);
    if (encoder.hasError()) {
        InWindowDialog dialog(this, tr("Save"));
        dialog.body()->addWidget(new QLabel(tr("The document has characters that %1 cannot hold.").arg(m_encoding)));
        dialog.addButton(tr("Save as UTF-8"), 1, InWindowDialog::Role::Primary);
        dialog.addButton(tr("Cancel"), 0, InWindowDialog::Role::Cancel);
        if (dialog.exec(0) != 1)
            return false;
        m_encoding = Utf8;
        bytes = text.toUtf8();
    }
    m_writing = true;
    QSaveFile file(path);
    bool ok = file.open(QIODevice::WriteOnly);
    if (ok) {
        file.write(bytes);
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
    QString text;
    if (!readText(m_path, m_encoding, &text))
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

} // namespace ot
