#pragma once

#include "EditorTheme.h"

#include <QFrame>

class QGridLayout;

namespace markwell {

/// The word count popover: the document's minutes of reading, lines,
/// words and characters, and the words and characters of the selection.
class WordCountPopover : public QFrame
{
    Q_OBJECT

public:
    struct Counts {
        int minutes = 0;
        int lines = 0;
        int words = 0;
        int characters = 0;
        bool selection = false;
        int selectedWords = 0;
        int selectedCharacters = 0;
    };

    explicit WordCountPopover(QWidget *parent);
    void setTheme(const EditorTheme &theme);
    void setCounts(const Counts &counts);
    /// Opens above `anchor`, its right edge on the anchor's.
    void popUp(QWidget *anchor);
    /// The numbers as shown, "Words" → "240", for tests.
    QString value(const QString &label, bool selection = false) const;

private:
    void rebuild();

    Counts m_counts;
    QGridLayout *m_grid;
    EditorTheme m_theme;
};

} // namespace markwell
