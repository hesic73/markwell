#pragma once

#include "EditorTheme.h"

#include <QTimer>
#include <QWidget>

#include <functional>

class QCheckBox;
class QHBoxLayout;
class QLabel;
class QToolButton;

namespace markwell {

/// An in-window notice under the menu bar: a bell, a message with a
/// line of detail, optional actions, "Do not show again" and Dismiss.
class NotificationBar : public QWidget
{
    Q_OBJECT

public:
    struct Action {
        QString text;
        std::function<void()> slot;
    };

    explicit NotificationBar(QWidget *parent = nullptr);

    void setTheme(const EditorTheme &theme);
    /// Shows a notice. With an id, it offers "Do not show again" and stays
    /// away once the user ticks that (see Settings::resetNotices()). Returns
    /// false when the notice is not shown for that reason.
    bool notify(const QString &id, const QString &title, const QString &detail = {},
                const QList<Action> &actions = {}, int timeoutMs = 0);
    void dismiss();
    QString currentId() const { return m_id; }
    QString title() const;

private:
    QString m_id;
    QLabel *m_icon;
    QLabel *m_title;
    QLabel *m_detail;
    QHBoxLayout *m_actions;
    QCheckBox *m_hide;
    QToolButton *m_dismiss;
    QTimer m_timer;
    EditorTheme m_theme;
};

} // namespace markwell
