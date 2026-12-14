#pragma once

#include "EditorTheme.h"

#include <QPlainTextEdit>

class QPaintEvent;

namespace markwell {

class LineNumberArea;
class MarkdownHighlighter;

/// Source code mode: the Markdown in the editor's column, in the body font,
/// with the syntax coloured and a line number every ten lines.
class SourceEditor : public QPlainTextEdit
{
    Q_OBJECT

public:
    explicit SourceEditor(QWidget *parent = nullptr);

    void setMarkdown(const QString &markdown);
    QString markdown() const;
    void setTheme(const EditorTheme &theme);
    void setZoom(qreal zoom);
    int caretOffset() const;
    void setCaretOffset(int offset);

    void selectWord();
    void selectLine();
    /// The paragraph the caret is in: the lines up to the surrounding blank lines.
    void selectBlock();
    void deleteWord();
    void deleteLine();
    void deleteBlock();
    void toggleComment();
    /// The address of a Markdown or autolink on the caret's line, empty when none.
    QString linkAddressAtCursor() const;
    void removeLink();

    void setSearch(const QString &text, bool caseSensitive, bool wholeWord, bool regex);
    bool findNext(bool backwards);
    void replaceCurrent(const QString &replacement);
    int replaceAll(const QString &replacement);
    int matchCount() const;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    friend class LineNumberArea;
    void updateMargins();
    void updateExtraSelections();
    void paintGutter(QPaintEvent *event);
    int gutterWidth() const;
    QColor activeLineColor() const;
    QRegularExpression searchExpression() const;

    EditorTheme m_theme;
    qreal m_zoom = 1.0;
    MarkdownHighlighter *m_highlighter = nullptr;
    LineNumberArea *m_gutter = nullptr;
    QString m_search;
    bool m_caseSensitive = false;
    bool m_wholeWord = false;
    bool m_regex = false;
};

} // namespace markwell
