#include "EditorOverlays.h"

#include "Highlighter.h"

#include <QAbstractItemView>
#include <QCompleter>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QSpinBox>
#include <QStringListModel>

#include <cmath>

namespace ot {

namespace {

/// The grey of icons and their pressed background, from the theme.
QColor iconColor(const EditorTheme &theme)
{
    return theme.dark ? theme.text : QColor(0x77, 0x77, 0x77);
}

QColor activeBackground(const EditorTheme &theme)
{
    return theme.dark ? theme.background.lighter(150) : QColor(0xe5, 0xe5, 0xe5);
}

} // namespace

// ---- Code language ------------------------------------------------------------------------------

CodeLanguageField::CodeLanguageField(QWidget *parent)
    : QLineEdit(parent)
{
    setAlignment(Qt::AlignCenter);
    setPlaceholderText(tr("Select a language"));
    setFrame(false);
    setAttribute(Qt::WA_MacShowFocusRect, false);
    auto *languages = new QCompleter(codeLanguageNames(), this);
    languages->setCaseSensitivity(Qt::CaseInsensitive);
    languages->setCompletionMode(QCompleter::PopupCompletion);
    languages->setFilterMode(Qt::MatchStartsWith);
    languages->setMaxVisibleItems(8);
    setCompleter(languages);
    connect(languages, qOverload<const QString &>(&QCompleter::activated), this, [this](const QString &language) {
        setText(language);
        emit committed(language.trimmed());
    });
    connect(this, &QLineEdit::returnPressed, this, [this] {
        // The completer's popup takes Enter itself when it is open.
        if (!completer() || !completer()->popup()->isVisible())
            emit committed(text().trimmed());
    });
}

void CodeLanguageField::setTheme(const EditorTheme &theme, qreal zoom)
{
    // Typora's field: small, monospaced, centred, a light border that turns blue with focus.
    const QColor border = theme.dark ? theme.border.lighter(160) : QColor(0xdd, 0xdd, 0xdd);
    setStyleSheet(QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 2px;"
                                 " padding: 0 4px; }"
                                 "QLineEdit:focus { border-color: #4a90d9; }")
                      .arg(theme.background.name(), theme.text.name(), border.name()));
    QFont font = theme.monoFont(1.0);
    font.setPixelSize(std::max(9, qRound(12 * zoom)));
    setFont(font);
    if (completer() && completer()->popup())
        completer()->popup()->setFont(theme.bodyFont(1.0));
}

void CodeLanguageField::setLanguage(const QString &language)
{
    if (hasFocus() && m_shown == language)
        return;
    m_shown = language;
    if (!hasFocus())
        setText(language);
}

void CodeLanguageField::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && !(completer() && completer()->popup()->isVisible())) {
        setText(m_shown);
        emit cancelled();
        return;
    }
    QLineEdit::keyPressEvent(event);
    // QLineEdit passes Enter on, to press a dialog's default button; here it would reach the editor.
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        event->accept();
}

void CodeLanguageField::focusOutEvent(QFocusEvent *event)
{
    QLineEdit::focusOutEvent(event);
    // Clicking away keeps what was typed, as in Typora; the popup taking focus does not count.
    if (completer() && completer()->popup()->isVisible())
        return;
    if (text().trimmed() != m_shown)
        emit committed(text().trimmed());
}

// ---- Table tools --------------------------------------------------------------------------------

TableToolBar::TableToolBar(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setCursor(Qt::ArrowCursor);
    setFocusPolicy(Qt::NoFocus);
}

void TableToolBar::setTheme(const EditorTheme &theme, qreal zoom)
{
    m_theme = theme;
    m_zoom = zoom;
    update();
}

void TableToolBar::setState(Align align, int rows, int columns)
{
    if (align == m_align && rows == m_rows && columns == m_columns)
        return;
    m_align = align;
    m_rows = rows;
    m_columns = columns;
    update();
}

QRect TableToolBar::buttonRect(Button button) const
{
    const int size = height();
    const int gap = qRound(2 * m_zoom);
    switch (button) {
    case Size: return QRect(0, 0, size, size);
    case AlignLeft: return QRect(size + 3 * gap, 0, size, size);
    case AlignCenter: return QRect(2 * size + 4 * gap, 0, size, size);
    case AlignRight: return QRect(3 * size + 5 * gap, 0, size, size);
    case More: return QRect(width() - 2 * size - gap, 0, size, size);
    case Delete: return QRect(width() - size, 0, size, size);
    case None: break;
    }
    return {};
}

TableToolBar::Button TableToolBar::buttonAt(const QPoint &point) const
{
    for (Button button : {Size, AlignLeft, AlignCenter, AlignRight, More, Delete}) {
        if (buttonRect(button).contains(point))
            return button;
    }
    return None;
}

void TableToolBar::paintIcon(QPainter &painter, Button button, const QRectF &rect) const
{
    const QColor color = button == Delete && m_hover == Delete ? QColor(0xd9, 0x53, 0x4f) : iconColor(m_theme);
    const qreal unit = rect.height() / 20.0;
    const QRectF box = rect.adjusted(5 * unit, 5 * unit, -5 * unit, -5 * unit);
    painter.setPen(QPen(color, std::max(1.0, 1.2 * unit), Qt::SolidLine, Qt::RoundCap));
    painter.setBrush(Qt::NoBrush);
    switch (button) {
    case Size: {
        const qreal half = box.width() / 2;
        for (int r = 0; r < 2; ++r) {
            for (int c = 0; c < 2; ++c)
                painter.drawRect(QRectF(box.left() + c * half, box.top() + r * half, half - unit, half - unit));
        }
        break;
    }
    case AlignLeft:
    case AlignCenter:
    case AlignRight: {
        const qreal lengths[] = {1.0, 0.6, 1.0, 0.6};
        for (int i = 0; i < 4; ++i) {
            const qreal y = box.top() + i * box.height() / 3.0;
            const qreal length = box.width() * lengths[i];
            const qreal x = button == AlignLeft ? box.left()
                : button == AlignRight          ? box.right() - length
                                                : box.center().x() - length / 2;
            painter.drawLine(QPointF(x, y), QPointF(x + length, y));
        }
        break;
    }
    case More: {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        for (int i = -1; i <= 1; ++i)
            painter.drawEllipse(QPointF(rect.center().x(), rect.center().y() + i * 4 * unit), 1.4 * unit, 1.4 * unit);
        break;
    }
    case Delete: {
        const QRectF can(box.left() + unit, box.top() + 2.5 * unit, box.width() - 2 * unit, box.height() - 2.5 * unit);
        painter.drawLine(QPointF(box.left(), box.top() + 1.5 * unit), QPointF(box.right(), box.top() + 1.5 * unit));
        painter.drawLine(QPointF(box.center().x() - 1.5 * unit, box.top()), QPointF(box.center().x() + 1.5 * unit, box.top()));
        painter.drawRect(can);
        for (const qreal f : {0.35, 0.65})
            painter.drawLine(QPointF(can.left() + can.width() * f, can.top() + 2 * unit),
                             QPointF(can.left() + can.width() * f, can.bottom() - 2 * unit));
        break;
    }
    case None: break;
    }
}

void TableToolBar::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const Align active[] = {Align::None, Align::Left, Align::Center, Align::Right};
    for (Button button : {Size, AlignLeft, AlignCenter, AlignRight, More, Delete}) {
        const QRectF rect = QRectF(buttonRect(button)).adjusted(0.5, 0.5, -0.5, -0.5);
        const bool on = button >= AlignLeft && button <= AlignRight && m_align == active[button];
        if (on || m_hover == button) {
            painter.setPen(on ? QPen(m_theme.dark ? m_theme.border.lighter(200) : QColor(0xcc, 0xcc, 0xcc), 1) : Qt::NoPen);
            painter.setBrush(on ? activeBackground(m_theme) : activeBackground(m_theme).lighter(105));
            painter.drawRoundedRect(rect, 2 * m_zoom, 2 * m_zoom);
        }
        paintIcon(painter, button, rect);
    }
}

void TableToolBar::mousePressEvent(QMouseEvent *event)
{
    switch (buttonAt(event->position().toPoint())) {
    case Size: {
        auto *popup = new TableSizePopup(m_rows, m_columns, m_theme, this);
        popup->setAttribute(Qt::WA_DeleteOnClose);
        connect(popup, &TableSizePopup::sizeChosen, this, &TableToolBar::resizeRequested);
        popup->move(mapToGlobal(buttonRect(Size).bottomLeft() + QPoint(-qRound(12 * m_zoom), qRound(6 * m_zoom))));
        popup->show();
        break;
    }
    case AlignLeft: emit alignRequested(m_align == Align::Left ? Align::None : Align::Left); break;
    case AlignCenter: emit alignRequested(m_align == Align::Center ? Align::None : Align::Center); break;
    case AlignRight: emit alignRequested(m_align == Align::Right ? Align::None : Align::Right); break;
    case More: emit moreRequested(mapToGlobal(buttonRect(More).bottomRight())); break;
    case Delete: emit deleteRequested(); break;
    case None: break;
    }
}

void TableToolBar::mouseMoveEvent(QMouseEvent *event)
{
    const Button hover = buttonAt(event->position().toPoint());
    if (hover != m_hover) {
        m_hover = hover;
        static const QString tips[] = {tr("Resize Table"), tr("Align Left"), tr("Align Center"), tr("Align Right"),
                                       tr("More Actions"), tr("Delete Table"), QString()};
        setToolTip(tips[hover]);
        update();
    }
}

void TableToolBar::leaveEvent(QEvent *)
{
    m_hover = None;
    update();
}

// ---- Table size ---------------------------------------------------------------------------------

namespace {
constexpr int Cell = 12;
constexpr int Pitch = 15;
constexpr int Margin = 20;
} // namespace

TableSizePopup::TableSizePopup(int rows, int columns, const EditorTheme &theme, QWidget *parent)
    : QFrame(parent, Qt::Popup)
    , m_theme(theme)
    , m_rows(rows)
    , m_columns(columns)
{
    setMouseTracking(true);
    setAttribute(Qt::WA_TranslucentBackground, false);
    const QColor border = theme.dark ? theme.border.lighter(160) : QColor(0xdd, 0xdd, 0xdd);
    setStyleSheet(QStringLiteral("TableSizePopup, ot--TableSizePopup { background: %1; border: 1px solid %2; }"
                                 "QSpinBox { background: %1; color: %3; border: 1px solid %2; }"
                                 "QLabel { color: %3; }")
                      .arg(theme.background.name(), border.name(), theme.text.name()));
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(Margin, gridRect().bottom() + 18, Margin, 10);
    layout->setSpacing(3);
    m_columnBox = new QSpinBox(this);
    m_rowBox = new QSpinBox(this);
    for (QSpinBox *box : {m_columnBox, m_rowBox}) {
        box->setButtonSymbols(QAbstractSpinBox::NoButtons);
        box->setAlignment(Qt::AlignCenter);
        box->setRange(1, 99);
        box->setFixedWidth(28);
        connect(box, &QAbstractSpinBox::editingFinished, this, [this] {
            if (m_rowBox->value() != m_rows || m_columnBox->value() != m_columns) {
                emit sizeChosen(m_rowBox->value(), m_columnBox->value());
                close();
            }
        });
    }
    m_columnBox->setValue(std::max(1, columns));
    m_rowBox->setValue(std::max(1, rows));
    m_columnBox->setToolTip(tr("Columns"));
    m_rowBox->setToolTip(tr("Rows"));
    layout->addStretch();
    layout->addWidget(m_columnBox);
    layout->addWidget(new QLabel(QStringLiteral("x"), this));
    layout->addWidget(m_rowBox);
    layout->addStretch();
    setFixedSize(2 * Margin + GridColumns * Pitch + 13, gridRect().bottom() + 58);
}

QRect TableSizePopup::gridRect() const
{
    return QRect((2 * Margin + GridColumns * Pitch + 13 - GridColumns * Pitch) / 2, Margin, GridColumns * Pitch,
                 GridRows * Pitch);
}

QRect TableSizePopup::cellRect(int row, int column) const
{
    const QRect grid = gridRect();
    return QRect(grid.left() + column * Pitch, grid.top() + row * Pitch, Cell, Cell);
}

bool TableSizePopup::cellAt(const QPoint &point, int &row, int &column) const
{
    const QRect grid = gridRect();
    if (!grid.contains(point))
        return false;
    column = std::min(GridColumns - 1, (point.x() - grid.left()) / Pitch);
    row = std::min(GridRows - 1, (point.y() - grid.top()) / Pitch);
    return true;
}

void TableSizePopup::paintEvent(QPaintEvent *event)
{
    QFrame::paintEvent(event);
    QPainter painter(this);
    const QColor border = m_theme.dark ? m_theme.border.lighter(160) : QColor(0xdd, 0xdd, 0xdd);
    const int rows = m_hoverRows > 0 ? m_hoverRows : m_rows;
    const int columns = m_hoverRows > 0 ? m_hoverColumns : m_columns;
    for (int r = 0; r < GridRows; ++r) {
        for (int c = 0; c < GridColumns; ++c) {
            const QRect cell = cellRect(r, c);
            if (r < rows && c < columns) {
                // The header row darker, as Typora shows it.
                painter.fillRect(cell, r == 0 ? QColor(0x55, 0x55, 0x55) : QColor(0x88, 0x88, 0x88));
            } else {
                painter.fillRect(cell, m_theme.background);
                painter.setPen(border);
                painter.drawRect(cell.adjusted(0, 0, -1, -1));
            }
        }
    }
    painter.setPen(border);
    const int line = gridRect().bottom() + 10;
    painter.drawLine(10, line, width() - 10, line);
}

void TableSizePopup::mouseMoveEvent(QMouseEvent *event)
{
    int row = 0;
    int column = 0;
    if (cellAt(event->position().toPoint(), row, column)) {
        m_hoverRows = row + 1;
        m_hoverColumns = column + 1;
        m_rowBox->setValue(m_hoverRows);
        m_columnBox->setValue(m_hoverColumns);
    } else {
        m_hoverRows = m_hoverColumns = 0;
    }
    update();
}

void TableSizePopup::mousePressEvent(QMouseEvent *event)
{
    int row = 0;
    int column = 0;
    if (cellAt(event->position().toPoint(), row, column)) {
        emit sizeChosen(row + 1, column + 1);
        close();
        return;
    }
    QFrame::mousePressEvent(event);
}

void TableSizePopup::leaveEvent(QEvent *)
{
    m_hoverRows = m_hoverColumns = 0;
    m_rowBox->setValue(std::max(1, m_rows));
    m_columnBox->setValue(std::max(1, m_columns));
    update();
}

} // namespace ot
