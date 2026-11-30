#pragma once

#include "EditorTheme.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QToolButton;

namespace ot {

class MarkdownEditor;
class SourceEditor;

/// Find and replace, docked above the document as in Typora: a "Search ▾"
/// switch that opens the replace row, the options inside the search field,
/// ⌃ ⌄ to step through matches, an "i / n" counter and ×.
class FindBar : public QWidget
{
    Q_OBJECT

public:
    explicit FindBar(MarkdownEditor *editor, QWidget *parent = nullptr);

    void setTheme(const EditorTheme &theme);
    /// While set, searches go to the source view instead.
    void setSourceEditor(SourceEditor *source);
    void open(bool replace);
    void next();
    void previous();
    /// "2 / 7", or empty with nothing to find.
    QString counterText() const;
    bool isReplacing() const;

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    void search();
    void find(bool backwards);
    void replaceOne();
    void replaceEvery();
    void close();
    void updateCount();
    void setReplacing(bool on);
    /// Which match the selection is, counting from 1; 0 when it is none.
    int currentMatch() const;

    MarkdownEditor *m_editor;
    SourceEditor *m_source = nullptr;
    QLineEdit *m_find;
    QLineEdit *m_replace;
    // The replace row's three parts, shown and hidden together.
    QWidget *m_replaceRow;
    QWidget *m_replaceButtons;
    QToolButton *m_searchMode;
    QToolButton *m_replaceMode;
    QToolButton *m_case;
    QToolButton *m_word;
    QToolButton *m_regex;
    QToolButton *m_up;
    QToolButton *m_down;
    QToolButton *m_close;
    QLabel *m_count;
    EditorTheme m_theme;
};

} // namespace ot
