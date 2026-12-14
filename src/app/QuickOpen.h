#pragma once

#include "EditorTheme.h"

#include <QFrame>
#include <QList>
#include <QString>

class QLineEdit;
class QListWidget;

namespace markwell {

/// One file Quick Open can offer: a recent file, or one from the open folder.
struct QuickOpenCandidate {
    QString path;
    bool recent = false;
};

/// A row of the popover, after filtering.
struct QuickOpenMatch {
    QString path;
    QString name;
    /// The parent folder, shown under the name ("doc/").
    QString directory;
    bool recent = false;
    int score = 0;
};

/// Fuzzy and substring match on the file name. An empty query keeps every
/// candidate: recent files in the order given, then the others by name.
/// A query matches when its characters appear in order; a contiguous
/// substring ranks above a scattered one. The same path is listed once,
/// as a recent file when it was one. `limit` caps the rows.
QList<QuickOpenMatch> filterQuickOpen(const QList<QuickOpenCandidate> &candidates, const QString &query,
                                       int limit = 80);

/// Quick Open: a field, and the files whose names match it.
class QuickOpenPopup : public QFrame
{
    Q_OBJECT

public:
    explicit QuickOpenPopup(QWidget *parent = nullptr);
    void setTheme(const EditorTheme &theme);
    void setCandidates(const QList<QuickOpenCandidate> &candidates);
    /// Opens over `anchor`, the query cleared and focused.
    void open(QWidget *anchor);

signals:
    void fileChosen(const QString &path);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void applyTheme();
    void rebuild();
    void chooseCurrent();

    QList<QuickOpenCandidate> m_candidates;
    EditorTheme m_theme = EditorTheme::github();
    QLineEdit *m_query = nullptr;
    QListWidget *m_list = nullptr;
};

} // namespace markwell
