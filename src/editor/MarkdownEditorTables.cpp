#include "MarkdownEditor.h"

#include "MarkdownEditor_p.h"

#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QMimeData>

namespace ot {

// ---- Tables ---------------------------------------------------------------------------------

bool MarkdownEditor::inTable() const
{
    return m_blocks[m_caret.block].kind == BlockKind::Table;
}

namespace {

struct TableCells {
    QList<QStringList> rows;
    QList<Align> aligns;
    int row = 0;
    int column = 0;
};

TableCells readTable(const Block &block, int caret)
{
    TableCells out;
    const TableInfo info = tableInfo(block.text);
    out.aligns = info.aligns;
    while (out.aligns.size() < info.columns)
        out.aligns.append(Align::None);
    out.aligns.resize(info.columns);
    for (int r = 0; r < info.rows.size(); ++r) {
        QStringList row;
        for (int c = 0; c < info.columns; ++c) {
            if (c < info.rows[r].cells.size()) {
                const Segment cell = info.rows[r].cells[c];
                row.append(block.text.mid(cell.start, cell.end - cell.start));
                if (caret >= cell.start && caret <= cell.end) {
                    out.row = r;
                    out.column = c;
                }
            } else {
                row.append(QString());
            }
        }
        out.rows.append(row);
    }
    return out;
}

} // namespace

void MarkdownEditor::formatTable(int index)
{
    Block &block = m_blocks[index];
    if (block.kind != BlockKind::Table)
        return;
    TableCells table = readTable(block, m_caret.block == index ? m_caret.offset : -1);
    QList<QList<Segment>> cells;
    beginEdit(EditKind::Other);
    block.text = tableText(table.rows, table.aligns, &cells);
    touch(block);
    if (m_caret.block == index)
        m_caret = m_anchor = {index, cells[table.row][table.column].end};
    endEdit();
}

void MarkdownEditor::tableInsertRow(bool below)
{
    if (!inTable())
        return;
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    TableCells table = readTable(block, m_caret.offset);
    int row = below ? table.row + 1 : std::max(1, table.row);
    table.rows.insert(row, QStringList(table.aligns.size(), QString()));
    QList<QList<Segment>> cells;
    beginEdit(EditKind::Other);
    block.text = tableText(table.rows, table.aligns, &cells);
    touch(block);
    m_caret = m_anchor = {index, cells[row][std::min(table.column, int(cells[row].size()) - 1)].start};
    endEdit();
}

void MarkdownEditor::tableInsertColumn(bool right)
{
    if (!inTable())
        return;
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    TableCells table = readTable(block, m_caret.offset);
    const int column = right ? table.column + 1 : table.column;
    for (QStringList &row : table.rows)
        row.insert(column, QString());
    table.aligns.insert(column, Align::None);
    QList<QList<Segment>> cells;
    beginEdit(EditKind::Other);
    block.text = tableText(table.rows, table.aligns, &cells);
    touch(block);
    m_caret = m_anchor = {index, cells[table.row][column].start};
    endEdit();
}

void MarkdownEditor::tableDeleteRow()
{
    if (!inTable())
        return;
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    TableCells table = readTable(block, m_caret.offset);
    beginEdit(EditKind::Other);
    if (table.rows.size() <= 1) {
        block.text.clear();
        block.kind = BlockKind::Paragraph;
        touch(block);
        m_caret = m_anchor = {index, 0};
        endEdit();
        return;
    }
    table.rows.removeAt(table.row);
    const int row = std::min(table.row, int(table.rows.size()) - 1);
    QList<QList<Segment>> cells;
    block.text = tableText(table.rows, table.aligns, &cells);
    touch(block);
    m_caret = m_anchor = {index, cells[row][table.column].end};
    endEdit();
}

void MarkdownEditor::tableDeleteColumn()
{
    if (!inTable())
        return;
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    TableCells table = readTable(block, m_caret.offset);
    beginEdit(EditKind::Other);
    if (table.aligns.size() <= 1) {
        block.text.clear();
        block.kind = BlockKind::Paragraph;
        touch(block);
        m_caret = m_anchor = {index, 0};
        endEdit();
        return;
    }
    for (QStringList &row : table.rows)
        row.removeAt(table.column);
    table.aligns.removeAt(table.column);
    const int column = std::min(table.column, int(table.aligns.size()) - 1);
    QList<QList<Segment>> cells;
    block.text = tableText(table.rows, table.aligns, &cells);
    touch(block);
    m_caret = m_anchor = {index, cells[table.row][column].end};
    endEdit();
}

void MarkdownEditor::tableAlign(Align align)
{
    if (!inTable())
        return;
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    TableCells table = readTable(block, m_caret.offset);
    table.aligns[table.column] = align;
    QList<QList<Segment>> cells;
    beginEdit(EditKind::Other);
    block.text = tableText(table.rows, table.aligns, &cells);
    touch(block);
    m_caret = m_anchor = {index, cells[table.row][table.column].end};
    endEdit();
}

void MarkdownEditor::tableMoveRow(int delta)
{
    if (!inTable())
        return;
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    TableCells table = readTable(block, m_caret.offset);
    // The header row stays where it is.
    const int target = table.row + delta;
    if (table.row == 0 || target < 1 || target >= table.rows.size())
        return;
    table.rows.swapItemsAt(table.row, target);
    QList<QList<Segment>> cells;
    beginEdit(EditKind::Other);
    block.text = tableText(table.rows, table.aligns, &cells);
    touch(block);
    m_caret = m_anchor = {index, cells[target][table.column].end};
    endEdit();
}

void MarkdownEditor::tableMoveColumn(int delta)
{
    if (!inTable())
        return;
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    TableCells table = readTable(block, m_caret.offset);
    const int target = table.column + delta;
    if (target < 0 || target >= table.aligns.size())
        return;
    for (QStringList &row : table.rows)
        row.swapItemsAt(table.column, target);
    table.aligns.swapItemsAt(table.column, target);
    QList<QList<Segment>> cells;
    beginEdit(EditKind::Other);
    block.text = tableText(table.rows, table.aligns, &cells);
    touch(block);
    m_caret = m_anchor = {index, cells[table.row][target].end};
    endEdit();
}

void MarkdownEditor::tableDelete()
{
    if (!inTable())
        return;
    beginEdit(EditKind::Other);
    Block &block = m_blocks[m_caret.block];
    block.text.clear();
    block.kind = BlockKind::Paragraph;
    touch(block);
    m_caret = m_anchor = {m_caret.block, 0};
    endEdit();
}

void MarkdownEditor::tableResize(int rows, int columns)
{
    if (!inTable() || rows < 1 || columns < 1)
        return;
    const int index = m_caret.block;
    Block &block = m_blocks[index];
    TableCells table = readTable(block, m_caret.offset);
    // Rows and columns come and go at the bottom and the right, as in Typora.
    table.rows.resize(rows);
    for (QStringList &row : table.rows)
        row.resize(columns);
    table.aligns.resize(columns, Align::None);
    QList<QList<Segment>> cells;
    const QString text = tableText(table.rows, table.aligns, &cells);
    if (text == block.text)
        return;
    beginEdit(EditKind::Other);
    block.text = text;
    touch(block);
    const int row = std::min(table.row, rows - 1);
    m_caret = m_anchor = {index, cells[row][std::min(table.column, columns - 1)].end};
    endEdit();
}

QSize MarkdownEditor::tableSize() const
{
    if (!inTable())
        return {};
    const TableInfo info = tableInfo(m_blocks[m_caret.block].text);
    return QSize(info.columns, int(info.rows.size()));
}

Align MarkdownEditor::tableColumnAlign() const
{
    if (!inTable())
        return Align::None;
    const TableCells table = readTable(m_blocks[m_caret.block], m_caret.offset);
    return table.aligns.value(table.column, Align::None);
}

void MarkdownEditor::fillTableMenu(QMenu *menu)
{
    if (m_tableMenu) {
        m_tableMenu(menu);
        return;
    }
    // Typora's "More Actions", on the editor's own table commands.
    menu->addAction(tr("Add Row Above"), this, [this] { tableInsertRow(false); });
    menu->addAction(tr("Add Row Below"), QKeySequence(Qt::CTRL | Qt::Key_Return), this, [this] { tableInsertRow(true); });
    menu->addAction(tr("Add Column Before"), this, [this] { tableInsertColumn(false); });
    menu->addAction(tr("Add Column After"), this, [this] { tableInsertColumn(true); });
    menu->addSeparator();
    menu->addAction(tr("Move Row Up"), QKeySequence(Qt::ALT | Qt::Key_Up), this, [this] { tableMoveRow(-1); });
    menu->addAction(tr("Move Row Down"), QKeySequence(Qt::ALT | Qt::Key_Down), this, [this] { tableMoveRow(1); });
    menu->addAction(tr("Move Column Left"), QKeySequence(Qt::ALT | Qt::Key_Left), this, [this] { tableMoveColumn(-1); });
    menu->addAction(tr("Move Column Right"), QKeySequence(Qt::ALT | Qt::Key_Right), this, [this] { tableMoveColumn(1); });
    menu->addSeparator();
    menu->addAction(tr("Delete Row"), this, [this] { tableDeleteRow(); });
    menu->addAction(tr("Delete Column"), this, [this] { tableDeleteColumn(); });
    menu->addSeparator();
    menu->addAction(tr("Copy Table"), this, [this] { copyTable(); });
    menu->addAction(tr("Prettify Source Code"), this, [this] { formatTable(m_caret.block); });
    menu->addSeparator();
    menu->addAction(tr("Delete Table"), this, [this] { tableDelete(); });
}

void MarkdownEditor::copyTable()
{
    if (!inTable())
        return;
    const QString markdown = m_blocks[m_caret.block].text;
    auto *mime = new QMimeData;
    mime->setText(markdown);
    if (m_htmlForCopy)
        mime->setHtml(m_htmlForCopy(markdown));
    QApplication::clipboard()->setMimeData(mime);
}

} // namespace ot
