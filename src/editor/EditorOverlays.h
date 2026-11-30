#pragma once

#include "Document.h"
#include "EditorTheme.h"

#include <QFrame>
#include <QLineEdit>
#include <QWidget>

class QSpinBox;

namespace ot {

// Small widgets the editor shows over the document, next to the block being
// edited, as Typora does: the language of a code block, and a table's tools.

/// The language of the code block being edited, under its bottom right
/// corner, with the known languages offered as one types.
class CodeLanguageField : public QLineEdit
{
    Q_OBJECT

public:
    explicit CodeLanguageField(QWidget *parent = nullptr);
    void setTheme(const EditorTheme &theme, qreal zoom);
    /// Shows a language, unless one is being typed.
    void setLanguage(const QString &language);

signals:
    /// Enter, or a language picked from the list.
    void committed(const QString &language);
    /// Escape: back to the code, the language unchanged.
    void cancelled();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    QString m_shown;
};

/// A strip above the table being edited: its size, the alignment of the
/// caret's column, more actions and delete.
class TableToolBar : public QWidget
{
    Q_OBJECT

public:
    enum Button { Size, AlignLeft, AlignCenter, AlignRight, More, Delete, None };

    explicit TableToolBar(QWidget *parent = nullptr);
    void setTheme(const EditorTheme &theme, qreal zoom);
    void setState(Align align, int rows, int columns);
    /// Where a button is drawn, for menus and tests.
    QRect buttonRect(Button button) const;

signals:
    void resizeRequested(int rows, int columns);
    void alignRequested(Align align);
    /// The point is where the menu should open, in global coordinates.
    void moreRequested(const QPoint &globalPos);
    void deleteRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    Button buttonAt(const QPoint &point) const;
    void paintIcon(QPainter &painter, Button button, const QRectF &rect) const;

    EditorTheme m_theme;
    qreal m_zoom = 1.0;
    Align m_align = Align::None;
    int m_rows = 0;
    int m_columns = 0;
    Button m_hover = None;
};

/// The grid that sets a table's size: pointing at a cell shows the size,
/// clicking it sets it; the boxes below take numbers.
class TableSizePopup : public QFrame
{
    Q_OBJECT

public:
    TableSizePopup(int rows, int columns, const EditorTheme &theme, QWidget *parent = nullptr);

    static constexpr int GridColumns = 6;
    static constexpr int GridRows = 10;

signals:
    void sizeChosen(int rows, int columns);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QRect gridRect() const;
    QRect cellRect(int row, int column) const;
    bool cellAt(const QPoint &point, int &row, int &column) const;

    EditorTheme m_theme;
    int m_rows;
    int m_columns;
    int m_hoverRows = 0;
    int m_hoverColumns = 0;
    QSpinBox *m_columnBox = nullptr;
    QSpinBox *m_rowBox = nullptr;
};

} // namespace ot
