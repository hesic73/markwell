#include "NotificationBar.h"

#include "Icons.h"
#include "Settings.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QVBoxLayout>

namespace markwell {

NotificationBar::NotificationBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("notificationBar"));
    setAttribute(Qt::WA_StyledBackground);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(40, 10, 16, 10);
    layout->setSpacing(14);
    m_icon = new QLabel;
    m_icon->setFixedSize(18, 18);
    layout->addWidget(m_icon, 0, Qt::AlignTop);

    auto *text = new QVBoxLayout;
    text->setSpacing(4);
    m_title = new QLabel;
    m_title->setObjectName(QStringLiteral("noticeTitle"));
    m_title->setTextFormat(Qt::RichText);
    m_detail = new QLabel;
    m_detail->setObjectName(QStringLiteral("noticeDetail"));
    m_detail->setWordWrap(true);
    text->addWidget(m_title);
    text->addWidget(m_detail);
    layout->addLayout(text, 1);

    m_actions = new QHBoxLayout;
    m_actions->setSpacing(6);
    layout->addLayout(m_actions);
    m_hide = new QCheckBox(tr("Do not show again"));
    m_hide->setObjectName(QStringLiteral("noticeHide"));
    layout->addWidget(m_hide, 0, Qt::AlignBottom);
    m_dismiss = new QToolButton;
    m_dismiss->setText(tr("Dismiss"));
    m_dismiss->setObjectName(QStringLiteral("noticeButton"));
    m_dismiss->setCursor(Qt::PointingHandCursor);
    layout->addWidget(m_dismiss, 0, Qt::AlignBottom);
    connect(m_dismiss, &QToolButton::clicked, this, &NotificationBar::dismiss);

    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &NotificationBar::dismiss);
    setTheme(EditorTheme::github());
    hide();
}

void NotificationBar::setTheme(const EditorTheme &theme)
{
    m_theme = theme;
    const QColor muted = theme.dark ? theme.muted : QColor(0x77, 0x77, 0x77);
    const QColor button = theme.dark ? theme.sidebarActive : QColor(0xe9, 0xe9, 0xe9);
    setStyleSheet(QStringLiteral("#notificationBar { background: %1; border-bottom: 1px solid %2; }"
                                 "#notificationBar QLabel { background: transparent; }"
                                 "#noticeTitle { color: %3; font-size: 14px; }"
                                 "#noticeDetail { color: %4; font-size: 12px; }"
                                 "#noticeHide { color: %4; font-size: 12px; }"
                                 "#noticeButton { background: %5; color: %3; border: none; padding: 4px 10px; "
                                 "font-size: 12px; border-radius: 2px; }"
                                 "#noticeButton:hover { background: %6; }")
                      .arg(theme.background.name(), theme.border.name(), theme.text.name(), muted.name(),
                           button.name(), button.darker(110).name()));
    m_icon->setPixmap(menuIcon(QStringLiteral("bell"), muted, 18).pixmap(18, 18));
}

bool NotificationBar::notify(const QString &id, const QString &title, const QString &detail,
                             const QList<Action> &actions, int timeoutMs)
{
    if (!id.isEmpty() && Settings::instance().isNoticeHidden(id))
        return false;
    m_id = id;
    m_title->setText(title);
    m_detail->setText(detail);
    m_detail->setVisible(!detail.isEmpty());
    m_hide->setChecked(false);
    m_hide->setVisible(!id.isEmpty());
    while (QLayoutItem *item = m_actions->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (const Action &action : actions) {
        auto *button = new QToolButton;
        button->setText(action.text);
        button->setObjectName(QStringLiteral("noticeButton"));
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QToolButton::clicked, this, [this, slot = action.slot] {
            dismiss();
            if (slot)
                slot();
        });
        m_actions->addWidget(button, 0, Qt::AlignBottom);
    }
    show();
    if (timeoutMs > 0)
        m_timer.start(timeoutMs);
    else
        m_timer.stop();
    return true;
}

void NotificationBar::dismiss()
{
    if (!m_id.isEmpty() && m_hide->isChecked())
        Settings::instance().setNoticeHidden(m_id, true);
    m_timer.stop();
    m_id.clear();
    hide();
}

QString NotificationBar::title() const
{
    return isHidden() ? QString() : m_title->text();
}

} // namespace markwell
