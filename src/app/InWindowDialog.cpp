#include "InWindowDialog.h"

#include <QEvent>
#include <QEventLoop>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMainWindow>
#include <QMenuBar>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace markwell {

namespace {

constexpr char CurrentProperty[] = "inWindowDialog";

/// Dims the window under the card.
class Shade : public QWidget
{
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(0, 0, 0, 38));
    }
};

QString hex(const QColor &color)
{
    return color.name(QColor::HexArgb);
}

} // namespace

InWindowDialog::InWindowDialog(QWidget *window, const QString &title)
    : QFrame(nullptr)
    , m_window(window ? window->window() : nullptr)
{
    setObjectName(QStringLiteral("inWindowDialog"));
    setAttribute(Qt::WA_StyledBackground);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 14, 16, 16);
    layout->setSpacing(18);
    auto *heading = new QLabel(title);
    heading->setObjectName(QStringLiteral("dialogTitle"));
    heading->setVisible(!title.isEmpty());
    layout->addWidget(heading);
    m_body = new QVBoxLayout;
    m_body->setSpacing(10);
    layout->addLayout(m_body);
    m_buttons = new QHBoxLayout;
    m_buttons->setSpacing(6);
    layout->addLayout(m_buttons);

    // Colours from the window's palette, which follows the theme.
    const QPalette palette = m_window ? m_window->palette() : this->palette();
    const QColor base = palette.color(QPalette::Base);
    const QColor text = palette.color(QPalette::Text);
    const bool dark = base.lightness() < 128;
    const QColor line = dark ? QColor(255, 255, 255, 40) : QColor(0xdd, 0xdd, 0xdd);
    const QColor button = dark ? QColor(255, 255, 255, 30) : QColor(0xe9, 0xe9, 0xe9);
    setStyleSheet(QStringLiteral(
                      "#inWindowDialog { background: %1; color: %2; border: 1px solid %3; border-radius: 3px; }"
                      "#inWindowDialog QLabel { color: %2; font-size: 13px; background: transparent; }"
                      "#inWindowDialog #dialogTitle { font-size: 16px; }"
                      "#inWindowDialog QLineEdit, #inWindowDialog QSpinBox { background: %1; color: %2; border: 1px solid %3;"
                      " border-radius: 3px; padding: 5px 8px; min-height: 22px; font-size: 13px; }"
                      "#inWindowDialog QLineEdit:focus, #inWindowDialog QSpinBox:focus { border: 1px solid #4a90d9; }"
                      "#inWindowDialog QSpinBox::up-button, #inWindowDialog QSpinBox::down-button { width: 0; border: none; }"
                      "#inWindowDialog QPushButton { background: %4; color: %2; border: none; border-radius: 2px;"
                      " padding: 7px 14px; min-width: 40px; font-size: 13px; }"
                      "#inWindowDialog QPushButton:hover { background: %5; }"
                      "#inWindowDialog QPushButton[primary=\"true\"] { background: #428bca; color: white; min-width: 52px; }"
                      "#inWindowDialog QPushButton[primary=\"true\"]:hover { background: #3a7cb8; }"
                      "#inWindowDialog QPushButton:focus { outline: none; }")
                      .arg(base.name(), text.name(), hex(line), hex(button), hex(button.darker(110))));
}

InWindowDialog::~InWindowDialog()
{
    if (m_loop)
        m_loop->quit();
    delete m_overlay;
}

QPushButton *InWindowDialog::addButton(const QString &text, int result, Role role)
{
    auto *button = new QPushButton(text);
    button->setCursor(Qt::PointingHandCursor);
    button->setAutoDefault(false);
    if (role == Role::Primary) {
        button->setProperty("primary", true);
        if (!m_default)
            m_default = button;
    }
    if (role == Role::Cancel)
        m_hasCancel = true;
    connect(button, &QPushButton::clicked, this, [this, result] { done(result); });
    if (m_buttonsRight) {
        if (m_buttons->count() == 0)
            m_buttons->addStretch(1);
        m_buttons->addWidget(button);
    } else if (role == Role::Cancel) {
        m_buttons->addStretch(1);
        m_buttons->addWidget(button);
    } else {
        // Before the stretch, if a Cancel button is already on the right.
        int at = m_buttons->count();
        for (int i = 0; i < m_buttons->count(); ++i) {
            if (m_buttons->itemAt(i)->spacerItem()) {
                at = i;
                break;
            }
        }
        m_buttons->insertWidget(at, button);
    }
    return button;
}

InWindowDialog *InWindowDialog::current(QWidget *window)
{
    return window ? window->window()->property(CurrentProperty).value<InWindowDialog *>() : nullptr;
}

int InWindowDialog::exec(int rejectResult)
{
    m_reject = rejectResult;
    m_result = rejectResult;
    if (!m_window)
        return m_result;
    m_overlay = new Shade(m_window);
    setParent(m_overlay);
    m_window->installEventFilter(this);
    place();

    // Everything else in the window is out of reach until the dialog closes,
    // shortcuts included: they do not fire for disabled widgets.
    QList<QPointer<QWidget>> disabled;
    for (QWidget *child : m_window->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) {
        if (child != m_overlay && child->isEnabled() && !child->isWindow()) {
            child->setEnabled(false);
            disabled.append(child);
        }
    }
    m_overlay->show();
    m_overlay->raise();
    show();
    if (m_default)
        m_default->setFocus();
    QWidget *first = nextInFocusChain();
    for (int i = 0; i < 50 && first && first != this; ++i, first = first->nextInFocusChain()) {
        // Fields come before buttons.
        if (isAncestorOf(first) && first->focusPolicy() & Qt::TabFocus && !qobject_cast<QPushButton *>(first)) {
            first->setFocus();
            break;
        }
    }
    m_window->setProperty(CurrentProperty, QVariant::fromValue(this));

    QEventLoop loop;
    m_loop = &loop;
    connect(m_window, &QObject::destroyed, &loop, &QEventLoop::quit);
    loop.exec();
    m_loop = nullptr;

    if (m_window) {
        m_window->setProperty(CurrentProperty, QVariant());
        m_window->removeEventFilter(this);
    }
    for (const QPointer<QWidget> &child : disabled) {
        if (child)
            child->setEnabled(true);
    }
    hide();
    setParent(nullptr);
    delete m_overlay;
    m_overlay = nullptr;
    return m_result;
}

void InWindowDialog::done(int result)
{
    m_result = result;
    if (m_loop)
        m_loop->quit();
}

void InWindowDialog::place()
{
    if (!m_window || !m_overlay)
        return;
    int top = 0;
    if (auto *main = qobject_cast<QMainWindow *>(m_window.data()); main && main->menuWidget() && main->menuWidget()->isVisible())
        top = main->menuWidget()->geometry().bottom() + 1;
    m_overlay->setGeometry(0, top, m_window->width(), m_window->height() - top);
    adjustSize();
    const int width = std::max(sizeHint().width(), 420);
    resize(width, sizeHint().height());
    move((m_overlay->width() - width) / 2, std::min(62, std::max(0, (m_overlay->height() - height()) / 2)));
}

bool InWindowDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window && event->type() == QEvent::Resize)
        place();
    return QFrame::eventFilter(watched, event);
}

void InWindowDialog::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        done(m_reject);
        return;
    }
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && m_default) {
        m_default->click();
        return;
    }
    QFrame::keyPressEvent(event);
}

} // namespace markwell
