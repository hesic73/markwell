#pragma once

#include "Document.h"
#include "EditorTheme.h"

#include <QString>

class QPagedPaintDevice;

namespace markwell {

class MarkdownEditor;

/// What Preferences › Export says about HTML.
struct HtmlOptions {
    /// Without styles the page has no style sheet at all ("HTML (without styles)").
    bool styled = true;
    /// A fixed sidebar listing the headings.
    bool outline = false;
    /// Automatic equation numbering for unstarred display environments.
    bool autoNumberMath = false;
    /// Appended to <head> and <body>.
    QString head;
    QString body;
};

/// A standalone HTML page: styles from the theme, formulas as inline SVG.
QString exportToHtml(const QList<Block> &blocks, const EditorTheme &theme, const QString &title, const QString &baseDir,
                     const HtmlOptions &options = {});

/// The body of an HTML page for some Markdown, for the clipboard.
QString markdownToHtml(const QString &markdown, const EditorTheme &theme, bool autoNumberMath = false);

/// What Preferences › Export says about PDF and printing.
struct PrintOptions {
    /// Printed in the top and bottom margins; "${title}", "${author}",
    /// "${date}", "${pageNo}" and "${pageCount}" are filled in, and "|"
    /// splits the text into left, centre and right parts.
    QString header;
    QString footer;
    QString title;
    QString author;
    /// Each heading of the document's top level starts a page.
    bool pageBreakOnTopHeadings = false;
};

/// Paints the document onto pages (a printer, or a PDF writer).
bool printDocument(const MarkdownEditor *editor, QPagedPaintDevice *device, const EditorTheme &theme,
                   const PrintOptions &options = {});

/// "${title}" and friends in a page header or footer.
QString expandPageText(const QString &text, const PrintOptions &options, int page, int pageCount);

/// A document that shows the Markdown this editor understands.
QString markdownReference();

} // namespace markwell
