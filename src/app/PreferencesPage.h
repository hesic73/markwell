#pragma once

#include "EditorTheme.h"

#include <QHash>
#include <QWidget>

#include <functional>

class QBoxLayout;
class QGridLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QStackedWidget;
class QVBoxLayout;

namespace ot {

/// Typora's Preferences: a page that takes the place of the document, with a
/// header and close button, a searchable list of panes on the left and the
/// settings of one pane on the right. Every control is bound to a key of
/// Settings and saves as soon as it changes; settings that the editor does
/// not act on yet are shown disabled.
class PreferencesPage : public QWidget
{
    Q_OBJECT

public:
    explicit PreferencesPage(QWidget *parent = nullptr);

    void setTheme(const EditorTheme &theme);
    /// Shows a pane by its title ("Files", "Editor", ...).
    void showPane(const QString &title);
    QString currentPane() const;
    QStringList paneTitles() const;
    /// Hides what does not match, as Typora's search box does.
    void search(const QString &text);

signals:
    void closeRequested();
    /// For buttons that act on the window rather than on a setting.
    void turnOffModesRequested();

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    struct Row {
        QWidget *widget;
        QString text;
        int pane;
    };
    QWidget *addPane(const QString &title);
    /// A row of the current pane: a bold label (and a grey note under it) on
    /// the left, a column of controls on the right.
    QVBoxLayout *addRow(const QString &label, const QString &note = {});
    void addCheck(QBoxLayout *row, const char *key, const QString &text);
    void addCombo(QBoxLayout *row, const char *key, const QList<QPair<QString, QVariant>> &items,
                  const QString &label = {});
    void addRadios(QBoxLayout *row, const char *key, const QList<QPair<QString, QVariant>> &items);
    QLineEdit *addField(QBoxLayout *row, const char *key, const QString &placeholder, const QString &label = {});
    void addNumber(QBoxLayout *row, const char *key, int minimum, int maximum, const QString &label,
                   const QString &suffix, bool resetButton = false);
    void addText(QBoxLayout *row, const char *key, const QString &label);
    QWidget *addButton(QBoxLayout *row, const QString &text, std::function<void()> slot);
    void addHint(QBoxLayout *row, const QString &text);
    /// Disables a control whose setting is not acted on yet.
    void markSupport(QWidget *control, const char *key);
    void refresh(const QString &key);
    void build();

    QLineEdit *m_search;
    QListWidget *m_nav;
    QStackedWidget *m_panes;
    QVBoxLayout *m_paneLayout = nullptr;
    QList<Row> m_rows;
    QStringList m_titles;
    QString m_rowText;
    QWidget *m_currentRow = nullptr;
    /// How to bring a control up to date when its setting changes elsewhere.
    QMultiHash<QString, std::function<void()>> m_refreshers;
    EditorTheme m_theme;
};

} // namespace ot
