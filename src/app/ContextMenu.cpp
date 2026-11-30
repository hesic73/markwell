// The editor's context menu, as Typora builds it. Part of MainWindow.

#include "Exporter.h"
#include "Icons.h"
#include "ImageStore.h"
#include "InWindowDialog.h"
#include "Inline.h"
#include "MainWindow.h"
#include "MarkdownEditor.h"
#include "SourceEditor.h"
#include "MathRenderer.h"
#include "MenuStyle.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgGenerator>
#include <QTextDocument>
#include <QToolButton>
#include <QUrl>
#include <QWidgetAction>

namespace ot {

namespace {

/// A picture in a block: where its Markdown (or <img> tag) is, and what it says.
struct ImageAt {
    int block = -1;
    int start = 0; // in the block's text
    int end = 0;
    QString source;
    QString alt;
    bool html = false;
    QString zoom; // "50%" from style="zoom:50%"
};

void findImages(const QList<InlineNode> &nodes, int at, const ContentMap &map, ImageAt *found)
{
    for (const InlineNode &node : nodes) {
        if (at < node.start || at > node.end)
            continue;
        if (node.type == InlineType::Image) {
            found->start = map.map(node.start);
            found->end = map.map(node.end);
            found->source = node.target;
            found->alt = plainText(map.text.mid(node.innerStart, node.innerEnd - node.innerStart),
                                   parseInline(map.text.mid(node.innerStart, node.innerEnd - node.innerStart)));
            found->html = false;
            return;
        }
        if (node.type == InlineType::HtmlTag && node.target == QLatin1String("img")) {
            found->start = map.map(node.start);
            found->end = map.map(node.end);
            found->source = htmlAttribute(node.title, QStringLiteral("src"));
            found->alt = htmlAttribute(node.title, QStringLiteral("alt"));
            static const QRegularExpression zoom(QStringLiteral("zoom\\s*:\\s*(\\d+%)"));
            found->zoom = zoom.match(htmlAttribute(node.title, QStringLiteral("style"))).captured(1);
            found->html = true;
            return;
        }
        findImages(node.children, at, map, found);
    }
}

/// The picture the caret stands in or next to, if any. A right click moves
/// the caret to where it was made, so this is the picture under the pointer.
ImageAt imageAtCaret(const MarkdownEditor *editor)
{
    ImageAt found;
    const Pos caret = editor->caret();
    const Block &block = editor->blocks().at(caret.block);
    if (block.kind != BlockKind::Paragraph && block.kind != BlockKind::ListItem && block.kind != BlockKind::Quote
        && block.kind != BlockKind::Heading && block.kind != BlockKind::Table && block.kind != BlockKind::Html)
        return found;
    const ContentMap map = contentMap(block);
    const int at = map.fromSource(caret.offset);
    if (at < 0)
        return found;
    findImages(parseInline(map.text), at, map, &found);
    if (!found.source.isEmpty() || found.end > found.start)
        found.block = caret.block;
    return found;
}

QString imageMarkdown(const ImageAt &image, const QString &source, bool html, const QString &zoom)
{
    if (!html)
        return QStringLiteral("![%1](%2)").arg(image.alt, source);
    // Typora's form, so that files read the same in both.
    QString tag = QStringLiteral("<img src=\"%1\" alt=\"%2\"").arg(source.toHtmlEscaped(), image.alt.toHtmlEscaped());
    if (!zoom.isEmpty())
        tag += QStringLiteral(" style=\"zoom:%1;\"").arg(zoom);
    return tag + QStringLiteral(" />");
}

QString codeOf(const Block &block)
{
    if (block.kind == BlockKind::CodeFence) {
        const FenceInfo info = fenceInfo(block.text);
        return block.text.mid(info.code.start, info.code.end - info.code.start);
    }
    QStringList lines = block.text.split(QLatin1Char('\n'));
    for (QString &line : lines)
        line = line.mid(std::min<qsizetype>(4, line.size() - line.trimmed().size()));
    return lines.join(QLatin1Char('\n'));
}

QString latexOf(const Block &block)
{
    const MathInfo info = mathInfo(block.text);
    return block.text.mid(info.latex.start, info.latex.end - info.latex.start).trimmed();
}

QString blockMenuTitle(const MarkdownEditor *editor)
{
    // Named after the block, as Typora's: "Heading 2", "Code Fences", ...
    switch (editor->caretKind()) {
    case BlockKind::Heading:
        return QObject::tr("Heading %1").arg(editor->caretHeadingLevel());
    case BlockKind::CodeFence:
    case BlockKind::IndentedCode:
        return QObject::tr("Code Fences");
    case BlockKind::MathBlock:
        return QObject::tr("Math Block");
    case BlockKind::Table:
        return QObject::tr("Table");
    default:
        return QObject::tr("Paragraph");
    }
}

} // namespace

void MainWindow::addButtonRow(QMenu *menu, const QList<MenuButton> &buttons, int columns)
{
    auto *action = new QWidgetAction(menu);
    auto *grid = new QWidget;
    grid->setObjectName(QStringLiteral("menuButtons"));
    auto *layout = new QGridLayout(grid);
    layout->setContentsMargins(20, 4, 20, 4);
    layout->setHorizontalSpacing(4);
    layout->setVerticalSpacing(3);
    const QColor color = m_theme.dark ? QColor(0xdd, 0xdd, 0xdd) : QColor(0x33, 0x33, 0x33);
    for (int i = 0; i < buttons.size(); ++i) {
        const MenuButton &item = buttons[i];
        auto *button = new QToolButton;
        button->setIcon(menuIcon(item.icon, color));
        button->setIconSize(QSize(16, 16));
        button->setFixedHeight(24);
        button->setMinimumWidth(42);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setFocusPolicy(Qt::NoFocus);
        button->setToolTip(item.tip);
        button->setObjectName(item.icon);
        button->setEnabled(item.enabled);
        connect(button, &QToolButton::clicked, menu, [menu, slot = item.slot] {
            menu->close();
            slot();
        });
        layout->addWidget(button, i / columns, i % columns);
    }
    action->setDefaultWidget(grid);
    menu->addAction(action);
}

void MainWindow::fillContextMenu(QMenu *menu, const QPoint &point)
{
    // Typora's menu: what is under the pointer first, then the edit buttons,
    // Copy / Paste As, the formatting buttons, and the block's own submenu.
    MarkdownEditor *e = m_editor;
    MenuStyle::markContextMenu(menu);
    const auto shared = [this](const char *name) { return m_actions.value(QString::fromLatin1(name)); };
    const auto tipFor = [](QAction *a) {
        QString tip = a->text().remove(QLatin1Char('&')).section(QLatin1Char('\t'), 0, 0);
        if (!a->shortcut().isEmpty())
            tip += QStringLiteral(" (%1)").arg(a->shortcut().toString(QKeySequence::NativeText));
        return tip;
    };
    const auto button = [&](const char *icon, const char *name) {
        QAction *target = shared(name);
        return MenuButton{QString::fromLatin1(icon), tipFor(target), [target] { target->trigger(); }, true};
    };
    const BlockKind kind = e->caretKind();
    const Block &block = e->blocks().at(e->caret().block);
    const bool code = kind == BlockKind::CodeFence || kind == BlockKind::IndentedCode;
    const bool math = kind == BlockKind::MathBlock;
    const QString link = e->linkAt(point);
    const ImageAt image = imageAtCaret(e);
    const QString imageFile =
        image.block >= 0 && !image.source.isEmpty() ? ImageStore::localPath(QUrl::fromPercentEncoding(image.source.toUtf8()), e->baseDir())
                                                    : QString();
    const bool localImage = !imageFile.isEmpty() && QFileInfo(imageFile).isFile();

    if (!link.isEmpty() && image.block < 0) {
        menu->addAction(tr("Open Link") + QStringLiteral("\tCtrl+Click"), this, [this, link] { openLink(link); });
        menu->addAction(tr("Copy Link Address"), this, [link] { QApplication::clipboard()->setText(link); });
        menu->addSeparator();
    }

    if (image.block >= 0) {
        const auto rewrite = [this, image](const QString &markdown) {
            m_editor->setCaret({image.block, image.end}, {image.block, image.start});
            m_editor->insertMarkdown(markdown);
        };
        QAction *reveal = menu->addAction(tr("Open Image Location…"), this, [imageFile] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(imageFile).absolutePath()));
        });
        QAction *copyTo = menu->addAction(tr("Copy Image to…"), this, [this, image, imageFile, rewrite] {
            const QString folder = QFileDialog::getExistingDirectory(this, tr("Copy Image to"), QFileInfo(imageFile).absolutePath());
            if (folder.isEmpty())
                return;
            const QString target = QDir(folder).filePath(QFileInfo(imageFile).fileName());
            if (QFileInfo(target) != QFileInfo(imageFile) && !QFile::copy(imageFile, target)) {
                alert(tr("Copy Image"), tr("Could not copy to %1.").arg(QDir::toNativeSeparators(target)));
                return;
            }
            rewrite(imageMarkdown(image, imageReference(target), image.html, image.zoom));
        });
        QAction *move = menu->addAction(tr("Rename or Move Image to…"), this, [this, image, imageFile, rewrite] {
            const QString target = QFileDialog::getSaveFileName(this, tr("Rename or Move Image"), imageFile);
            if (target.isEmpty() || QFileInfo(target) == QFileInfo(imageFile))
                return;
            QDir().mkpath(QFileInfo(target).absolutePath());
            if (!QFile::rename(imageFile, target)) {
                alert(tr("Move Image"), tr("Could not move the picture to %1.").arg(QDir::toNativeSeparators(target)));
                return;
            }
            rewrite(imageMarkdown(image, imageReference(target), image.html, image.zoom));
        });
        for (QAction *a : {reveal, copyTo, move})
            a->setEnabled(localImage);
        QMenu *zoom = menu->addMenu(tr("Zoom Image"));
        for (const char *percent : {"25%", "33%", "50%", "67%", "80%", "100%", "150%", "200%"}) {
            const QString value = QString::fromLatin1(percent);
            QAction *a = zoom->addAction(tr("Zoom %1").arg(value), this, [image, value, rewrite] {
                // As Typora: 100% is the plain picture, other sizes an <img> with a zoom style.
                const bool plain = value == QLatin1String("100%");
                rewrite(imageMarkdown(image, image.source, !plain || image.html, plain ? QString() : value));
            });
            a->setCheckable(true);
            a->setChecked(image.zoom.isEmpty() ? value == QLatin1String("100%") : image.zoom == value);
        }
        QMenu *syntax = menu->addMenu(tr("Switch Image Syntax"));
        QAction *asMarkdown = syntax->addAction(tr("Markdown  ![alt](src)"), this,
                                                [image, rewrite] { rewrite(imageMarkdown(image, image.source, false, {})); });
        QAction *asHtml = syntax->addAction(tr("HTML  <img src=\"src\" alt=\"alt\" />"), this,
                                            [image, rewrite] { rewrite(imageMarkdown(image, image.source, true, image.zoom)); });
        asMarkdown->setCheckable(true);
        asMarkdown->setChecked(!image.html);
        asHtml->setCheckable(true);
        asHtml->setChecked(image.html);
        QAction *trash = menu->addAction(tr("Delete Image File"), this, [this, image, imageFile, rewrite] {
            InWindowDialog dialog(this, tr("Delete Image File"));
            dialog.body()->addWidget(new QLabel(tr("Move “%1” to the trash and remove it from the document?")
                                                    .arg(QFileInfo(imageFile).fileName())));
            dialog.addButton(tr("Delete"), 1, InWindowDialog::Role::Primary);
            dialog.addButton(tr("Cancel"), 0, InWindowDialog::Role::Cancel);
            if (dialog.exec(0) != 1)
                return;
            if (!QFile::moveToTrash(imageFile) && !QFile::remove(imageFile)) {
                alert(tr("Delete Image File"), tr("Could not delete %1.").arg(QDir::toNativeSeparators(imageFile)));
                return;
            }
            rewrite(QString());
        });
        trash->setEnabled(localImage);
        menu->addSeparator();
    }

    if (math) {
        menu->addAction(tr("Edit") + QStringLiteral("\t") + tr("Click"), this, [e, block] {
            const MathInfo info = mathInfo(block.text);
            e->setCaret({e->caret().block, info.latex.start});
            e->setFocus();
        });
    }

    // Cut, Copy, Paste and Delete as a row of buttons, enabled for a selection only.
    const bool selection = e->hasSelection();
    addButtonRow(menu,
                 {{QStringLiteral("cut"), tr("Cut (%1)").arg(QKeySequence(QKeySequence::Cut).toString(QKeySequence::NativeText)),
                   [e] { e->cut(); }, selection},
                  {QStringLiteral("copy"), tr("Copy (%1)").arg(QKeySequence(QKeySequence::Copy).toString(QKeySequence::NativeText)),
                   [e] { e->copy(); }, selection},
                  {QStringLiteral("paste"), tr("Paste (%1)").arg(QKeySequence(QKeySequence::Paste).toString(QKeySequence::NativeText)),
                   [e] { e->paste(); }, true},
                  {QStringLiteral("delete"), tr("Delete"), [e] { e->deleteSelection(); }, selection}},
                 4);

    if (image.block >= 0) {
        QAction *copyImage = menu->addAction(tr("Copy Image Content"), this, [imageFile] {
            QApplication::clipboard()->setImage(QImage(imageFile));
        });
        copyImage->setEnabled(localImage);
    }
    QMenu *as = menu->addMenu(tr("Copy / Paste As…"));
    if (math) {
        as->addAction(tr("Copy TeX Source"), this, [block] { QApplication::clipboard()->setText(latexOf(block)); });
        as->addSeparator();
    }
    QAction *plainText = as->addAction(tr("Copy as Plain Text"), this, [this] { copyAsPlainText(); });
    QAction *copyMarkdown = as->addAction(shared("copyMarkdown")->text().remove(QLatin1Char('&')), e,
                                          &MarkdownEditor::copyAsMarkdown);
    copyMarkdown->setShortcut(shared("copyMarkdown")->shortcut());
    QAction *htmlCode = as->addAction(tr("Copy as HTML Code"), this, [this] { copyAsHtmlCode(); });
    for (QAction *a : {plainText, copyMarkdown, htmlCode})
        a->setEnabled(selection);
    as->addSeparator();
    as->addAction(shared("pastePlain"));
    if (code)
        menu->addAction(tr("Copy Code Content"), this, [block] { QApplication::clipboard()->setText(codeOf(block)); });

    if (image.block >= 0) {
        QAction *saveAs = menu->addAction(tr("Save Image As…"), this, [this, imageFile] {
            const QString target = QFileDialog::getSaveFileName(this, tr("Save Image As"),
                                                                QDir::home().filePath(QFileInfo(imageFile).fileName()));
            if (!target.isEmpty() && !QFile::copy(imageFile, target))
                alert(tr("Save Image As"), tr("Could not write %1.").arg(QDir::toNativeSeparators(target)));
        });
        saveAs->setEnabled(localImage);
    }
    if (math)
        menu->addAction(tr("Save Math As…"), this, [this, block] { saveMathAs(latexOf(block)); });
    menu->addSeparator();

    // The formatting buttons: inline styles (not in code), blocks (not in math).
    if (!code) {
        addButtonRow(menu, {button("bold", "strong"), button("italic", "emphasis"), button("code", "code"),
                            button("link", "link")},
                     4);
    }
    if (!math) {
        addButtonRow(menu, {button("quote", "quote"), button("ordered", "orderedList"), button("bullets", "unorderedList"),
                            button("task", "taskList")},
                     4);
    }
    if (kind == BlockKind::ListItem) {
        // Typora's extra row for lists: outdent and indent, two wide buttons.
        addButtonRow(menu, {{QStringLiteral("outdent"), tr("Outdent (%1)").arg(QStringLiteral("Ctrl+[")),
                             [e] { e->indentList(false); }, true},
                            {QStringLiteral("indent"), tr("Indent (%1)").arg(QStringLiteral("Ctrl+]")),
                             [e] { e->indentList(true); }, true}},
                     2);
    }
    menu->addSeparator();

    if (e->inTable()) {
        menu->addMenu(m_tableMenu)->setText(blockMenuTitle(e));
    } else if (code || math) {
        QMenu *submenu = menu->addMenu(blockMenuTitle(e));
        submenu->addAction(shared("blockToParagraph"));
    } else {
        QMenu *paragraph = menu->addMenu(blockMenuTitle(e));
        updateParagraphChecks();
        for (int level = 1; level <= 6; ++level)
            paragraph->addAction(m_actions.value(QStringLiteral("heading%1").arg(level)));
        paragraph->addSeparator();
        paragraph->addAction(shared("heading0"));
    }

    QMenu *insert = menu->addMenu(tr("Insert"));
    insert->addAction(shared("image"));
    insert->addSeparator();
    for (const char *name : {"footnote", "linkReference", "rule", "table", "codeFences", "mathBlock", "toc", "frontMatter"})
        insert->addAction(shared(name));
    insert->addSeparator();
    insert->addAction(shared("paragraphBefore"));
    insert->addAction(shared("paragraphAfter"));
}

void MainWindow::copyAsPlainText()
{
    QString markdown;
    if (isSourceMode()) {
        if (!m_source->textCursor().hasSelection())
            return;
        markdown = m_source->textCursor().selectedText();
        markdown.replace(QChar(0x2029), QLatin1Char('\n'));
    } else {
        if (!m_editor->hasSelection())
            return;
        markdown = m_editor->selectedMarkdown();
    }
    QTextDocument document;
    document.setHtml(markdownToHtml(markdown, m_theme));
    QApplication::clipboard()->setText(document.toPlainText());
}

void MainWindow::copyAsHtmlCode()
{
    QString markdown;
    if (isSourceMode()) {
        if (!m_source->textCursor().hasSelection())
            return;
        markdown = m_source->textCursor().selectedText();
        markdown.replace(QChar(0x2029), QLatin1Char('\n'));
    } else {
        if (!m_editor->hasSelection())
            return;
        markdown = m_editor->selectedMarkdown();
    }
    // The markup alone, as text to paste into a page's source.
    QString html = markdownToHtml(markdown, m_theme);
    const qsizetype start = html.indexOf(QLatin1String("<body>"));
    const qsizetype end = html.lastIndexOf(QLatin1String("</body>"));
    if (start >= 0 && end > start)
        html = html.mid(start + 6, end - start - 6);
    QApplication::clipboard()->setText(html.trimmed());
}

void MainWindow::saveMathAs(const QString &latex)
{
    const QString base = m_path.isEmpty() ? QDir::homePath() : QFileInfo(m_path).absolutePath();
    QString selected;
    QString path = QFileDialog::getSaveFileName(this, tr("Save Math As"), QDir(base).filePath(QStringLiteral("math.svg")),
                                                tr("SVG (*.svg);;PNG (*.png)"), &selected);
    if (path.isEmpty())
        return;
    const bool png = path.endsWith(QLatin1String(".png"), Qt::CaseInsensitive) || selected.startsWith(QLatin1String("PNG"));
    if (QFileInfo(path).suffix().isEmpty())
        path += png ? QStringLiteral(".png") : QStringLiteral(".svg");
    // Dark text on a clear background, whatever the theme.
    const std::shared_ptr<const Formula> formula = math::typeset(latex, true, 24, QColor(0x33, 0x33, 0x33));
    if (!formula) {
        alert(tr("Save Math As"), tr("The formula has an error."));
        return;
    }
    const QSizeF size(formula->width() + 4, formula->ascent() + formula->descent() + 4);
    bool ok = false;
    if (png) {
        constexpr qreal scale = 4;
        QImage image((size * scale).toSize(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.scale(scale, scale);
            formula->draw(&painter, QPointF(2, 2 + formula->ascent()), 1.0);
        }
        ok = image.save(path, "PNG");
    } else {
        QSvgGenerator generator;
        generator.setFileName(path);
        generator.setResolution(96);
        generator.setSize(size.toSize());
        generator.setViewBox(QRectF(QPointF(0, 0), size));
        generator.setTitle(latex);
        QPainter painter;
        ok = painter.begin(&generator);
        if (ok) {
            formula->draw(&painter, QPointF(2, 2 + formula->ascent()), 1.0);
            ok = painter.end();
        }
    }
    if (!ok)
        alert(tr("Save Math As"), tr("Could not write %1.").arg(QDir::toNativeSeparators(path)));
}

} // namespace ot
