#pragma once

#include <QFrame>
#include <QPointer>

class QEventLoop;
class QHBoxLayout;
class QPushButton;
class QVBoxLayout;

namespace ot {

/// A dialog drawn inside the window, as Typora does: the window dims and a
/// card with a title, some content and a row of buttons appears near its
/// top. exec() blocks like QDialog::exec(), but nothing leaves the window, so
/// there is no title bar, no minimise or maximise buttons, and no separate
/// window for the compositor to place.
class InWindowDialog : public QFrame
{
    Q_OBJECT

public:
    enum class Role { Primary, Normal, Cancel };

    InWindowDialog(QWidget *window, const QString &title);
    ~InWindowDialog() override;

    /// Where the content goes.
    QVBoxLayout *body() const { return m_body; }
    /// Adds a button that closes the dialog with `result`. Cancel buttons go
    /// to the far right, the others to the left, primary first, as in Typora.
    QPushButton *addButton(const QString &text, int result, Role role = Role::Normal);
    /// A button on the right, after the stretch (Typora's Save prompt puts Cancel there).
    void setButtonsRight(bool right) { m_buttonsRight = right; }

    /// Shows the dialog and waits. Escape gives `rejectResult`.
    int exec(int rejectResult = 0);
    void done(int result);
    bool isOpen() const { return m_loop != nullptr; }

    /// The dialog open in a window, if any (for tests).
    static InWindowDialog *current(QWidget *window);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void place();

    QPointer<QWidget> m_window;
    QWidget *m_overlay = nullptr;
    QVBoxLayout *m_body;
    QHBoxLayout *m_buttons;
    QPushButton *m_default = nullptr;
    QEventLoop *m_loop = nullptr;
    int m_result = 0;
    int m_reject = 0;
    bool m_buttonsRight = false;
    bool m_hasCancel = false;
};

} // namespace ot
