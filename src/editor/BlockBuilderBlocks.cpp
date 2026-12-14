#include "BlockBuilder.h"

namespace ot {

namespace {

QColor tokenColor(Token token, const EditorTheme &theme)
{
    switch (token) {
    case Token::Keyword: return theme.hlKeyword;
    case Token::String: return theme.hlString;
    case Token::Number: return theme.hlNumber;
    case Token::Comment: return theme.hlComment;
    case Token::Title: return theme.hlTitle;
    case Token::Attribute: return theme.hlAttribute;
    case Token::Added: return theme.hlAdded;
    case Token::Removed: return theme.hlRemoved;
    case Token::Builtin: return theme.hlBuiltin;
    case Token::Operator: return theme.hlOperator;
    case Token::Plain: break;
    }
    return theme.codeText;
}

} // namespace

void BlockBuilder::paragraph()
{
    setDocWidth(0, 0);
    m_cursor.setBlockFormat(lineFormat(bodyLineHeight()));
    if (m_context.toc && isTableOfContents(m_block)) {
        tableOfContents();
        return;
    }
    if (m_block.text.startsWith(QLatin1String("[^"))) {
        const QList<FootnoteDefinition> definitions = footnoteDefinitions(m_block.text);
        if (!definitions.isEmpty()) {
            footnotes(definitions);
            return;
        }
    }
    const ContentMap map = contentMap(m_block);
    if (m_block.text.contains(QLatin1String("!["))) {
        int images = 0;
        bool other = false;
        for (const InlineNode &node : cachedInline(map.text, m_context.references)) {
            if (node.type == InlineType::Image)
                ++images;
            else if (node.type != InlineType::Text || !QStringView(map.text).mid(node.start, node.end - node.start).trimmed().isEmpty())
                other = true;
        }
        m_loneImage = images == 1 && !other;
        if (m_loneImage && !active()) {
            QTextBlockFormat centred = m_cursor.blockFormat();
            centred.setAlignment(Qt::AlignHCenter);
            m_cursor.setBlockFormat(centred);
        }
    }
    inlineContent(map, bodyFormat());
}

void BlockBuilder::footnotes(const QList<FootnoteDefinition> &definitions)
{
    const qreal size = std::round(m_fontSize * 0.875);
    QTextCharFormat text = bodyFormat(m_theme.dark ? m_theme.muted : QColor(0x55, 0x55, 0x55));
    QFont font = text.font();
    font.setPixelSize(int(size));
    text.setFont(font);
    QTextCharFormat label = markerFormat(text);
    QTextCharFormat number = text;
    number.setForeground(m_theme.text);
    number.setFontWeight(QFont::Bold);
    const qreal line = std::round(size * m_theme.lineHeight);
    int previousEnd = 0;
    for (int i = 0; i < definitions.size(); ++i) {
        const FootnoteDefinition &definition = definitions[i];
        QTextBlockFormat format = lineFormat(line);
        if (i == 0) {
            m_cursor.setBlockFormat(format);
        } else {
            format.setTopMargin(std::round(0.9 * size));
            m_breaks.insert(definition.lineStart - 1, format);
            source(previousEnd, definition.lineStart, text);
        }
        const bool editing = active() && m_context.caret >= definition.lineStart && m_context.caret <= definition.end;
        if (editing) {
            source(definition.lineStart, definition.contentStart, label);
        } else {
            const int start = m_cursor.position();
            m_cursor.insertText(QStringLiteral("[^ "), label);
            m_cursor.insertText(definition.label, number);
            m_cursor.insertText(QStringLiteral(" ]:  "), label);
            addRun(start, m_cursor.position() - start, definition.lineStart, definition.contentStart - definition.lineStart,
                   true);
        }
        ContentMap map;
        map.text = m_block.text.mid(definition.contentStart, definition.end - definition.contentStart);
        map.sourceOf.reserve(map.text.size() + 1);
        for (int at = definition.contentStart; at <= definition.end; ++at)
            map.sourceOf.append(at);
        inlineNodes(map, cachedInline(map.text, m_context.references), text,
                    editing ? m_context.caret - definition.contentStart : -1);
        const int backStart = m_cursor.position();
        m_cursor.insertText(QStringLiteral(" "), text);
        // "↩" followed by VS15: drawn as text, not as an emoji.
        m_cursor.insertText(QString(QChar(0x21a9)) + QChar(0xfe0e), linkFormat(text, QStringLiteral("#fnref:") + definition.label));
        addRun(backStart, m_cursor.position() - backStart, definition.end, 0, true);
        previousEnd = definition.end;
    }
}

void BlockBuilder::tableOfContents()
{
    const int length = int(m_block.text.size());
    if (active())
        source(0, length, markerFormat(bodyFormat()));
    const QList<TocEntry> &entries = *m_context.toc;
    int top = 6;
    for (const TocEntry &entry : entries)
        top = std::min(top, entry.level);
    const int start = m_cursor.position();
    bool first = !active();
    // As Typora's: a little smaller than the text, the top level bold, each level further in.
    QTextCharFormat entryFormat = bodyFormat();
    QFont font = entryFormat.font();
    font.setPixelSize(qRound(0.9 * m_fontSize));
    entryFormat.setFont(font);
    const qreal lineHeight = std::round(0.9 * m_fontSize * m_theme.lineHeight);
    for (const TocEntry &entry : entries) {
        QTextBlockFormat line = lineFormat(lineHeight);
        line.setLeftMargin(std::round(29 * m_zoom) * (entry.level - top));
        if (first)
            m_cursor.setBlockFormat(line);
        else
            m_cursor.insertBlock(line);
        first = false;
        QTextCharFormat link = linkFormat(entryFormat, QLatin1Char('#') + entry.title);
        link.setFontUnderline(false);
        if (entry.level == top)
            link.setFontWeight(QFont::Bold);
        m_cursor.insertText(entry.title.isEmpty() ? QStringLiteral(" ") : entry.title, link);
    }
    if (entries.isEmpty()) {
        QTextCharFormat note = bodyFormat(m_theme.muted);
        note.setFontItalic(true);
        if (active())
            m_cursor.insertBlock(lineFormat(bodyLineHeight()));
        m_cursor.insertText(QStringLiteral("(no headings yet)"), note);
    }
    // All of it stands for the source as one unit: the caret goes to its end.
    addRun(start, m_cursor.position() - start, active() ? length : 0, active() ? 0 : length, true);
}

void BlockBuilder::heading()
{
    setDocWidth(0, 0);
    const int level = headingLevel(m_block);
    QTextCharFormat format;
    const QFont font = m_theme.headingFont(level, m_zoom);
    format.setFont(font);
    format.setForeground(level == 6 ? m_theme.muted : m_theme.heading);
    m_out.doc->setDefaultFont(font);
    m_cursor.setBlockFormat(lineFormat(headingLineHeight(font, level)));
    m_cursor.setBlockCharFormat(format);
    // As in Typora, the "#" marks stay hidden while editing: the level is set with Ctrl+1..6.
    inlineContent(contentMap(m_block), format);
    if (level <= m_theme.headingRuleLevels) {
        const qreal pad = std::round(0.3 * font.pixelSize());
        m_bottomPad = pad + 1;
        m_decorate = [this] {
            Decoration line;
            line.type = Decoration::HeadingRule;
            line.rect = QRectF(0, m_out.height - 1, m_context.width, 1);
            m_out.decorations.append(line);
        };
    }
}

void BlockBuilder::listItem()
{
    const ListInfo info = listInfo(m_block.text);
    const qreal indent = std::round(30 * m_zoom) * (m_context.listDepth + 1);
    setDocWidth(indent, 0);
    m_cursor.setBlockFormat(lineFormat(bodyLineHeight()));
    inlineContent(contentMap(m_block), bodyFormat());
    const int depth = m_context.listDepth;
    const int number = m_context.listNumber;
    m_decorate = [this, info, indent, depth, number] {
        const QTextBlock first = m_out.doc->begin();
        const QTextLayout *layout = first.layout();
        if (!layout || layout->lineCount() == 0)
            return;
        const QTextLine line = layout->lineAt(0);
        const QPointF origin = layoutOrigin(m_out.doc.get(), first);
        const qreal baseline = m_out.docOffset.y() + origin.y() + line.y() + line.ascent();
        const QFontMetricsF metrics(m_theme.bodyFont(m_zoom));
        Decoration mark;
        mark.level = depth;
        if (info.task) {
            const qreal size = std::round(14 * m_zoom);
            const qreal centreY = baseline - metrics.xHeight() / 2.0;
            mark.type = Decoration::Checkbox;
            mark.checked = info.checked;
            mark.rect = QRectF(indent - std::round(8 * m_zoom) - size, centreY - size / 2.0, size, size);
        } else if (info.ordered) {
            mark.type = Decoration::Number;
            mark.text = QString::number(number) + info.delimiter;
            const qreal width = metrics.horizontalAdvance(mark.text);
            // The rectangle ends on the baseline, where the number is drawn.
            mark.rect = QRectF(indent - std::round(6 * m_zoom) - width, baseline - metrics.ascent(), width,
                               metrics.ascent());
        } else {
            // Typora's (the browser's) bullets: a disc, then a circle of about 7px, then a 6px square.
            mark.level = m_theme.squareBullets ? 2 : depth % 3;
            const qreal size = std::max<qreal>(4, std::round((mark.level == 1 ? 7 : 6) * m_zoom));
            const qreal centreY = baseline - metrics.xHeight() / 2.0;
            mark.type = Decoration::Bullet;
            mark.rect = QRectF(indent - std::round(15 * m_zoom) - size / 2.0, centreY - size / 2.0, size, size);
        }
        m_out.decorations.append(mark);
    };
}

void BlockBuilder::quote()
{
    // As Typora (a blockquote holding paragraphs and blockquotes): runs of
    // lines at one depth are paragraphs, indented by depth, each depth
    // with its own bar beside its lines; an empty ">" line is the gap
    // between paragraphs, not a line of its own.
    const ContentMap map = contentMap(m_block);
    const qreal step = std::round(m_theme.quoteIndent * m_zoom);
    const qreal gap = std::round(0.875 * m_fontSize);
    setDocWidth(step, std::round(15 * m_zoom));
    QList<int> paragraphDepths;
    int maxDepth = 1;
    int lineStart = 0;
    int previousDepth = 0;
    bool previousEmpty = false;
    for (int line = 0; lineStart <= map.text.size(); ++line) {
        int lineEnd = int(map.text.indexOf(QLatin1Char('\n'), lineStart));
        if (lineEnd < 0)
            lineEnd = int(map.text.size());
        const int depth = std::max(1, map.lineDepth.value(line, 1));
        maxDepth = std::max(maxDepth, depth);
        const bool empty = QStringView(map.text).mid(lineStart, lineEnd - lineStart).trimmed().isEmpty();
        QTextBlockFormat format = lineFormat(empty ? gap : bodyLineHeight());
        format.setLeftMargin((depth - 1) * step);
        if (line == 0) {
            m_cursor.setBlockFormat(format);
            paragraphDepths.append(depth);
        } else if (empty || previousEmpty || depth != previousDepth) {
            if (!empty && !previousEmpty)
                format.setTopMargin(gap);
            m_breaks.insert(map.map(lineStart - 1), format);
            paragraphDepths.append(depth);
        }
        previousDepth = depth;
        previousEmpty = empty;
        lineStart = lineEnd + 1;
    }
    inlineContent(map, bodyFormat(m_theme.quoteText));
    m_decorate = [this, paragraphDepths, maxDepth, step] {
        QList<std::pair<qreal, qreal>> extents;
        for (QTextBlock block = m_out.doc->begin(); block.isValid(); block = block.next()) {
            const QRectF rect = m_out.doc->documentLayout()->blockBoundingRect(block);
            extents.append({rect.top() + block.blockFormat().topMargin(), rect.bottom()});
        }
        const qreal width = std::max<qreal>(1, std::round(m_theme.quoteBarWidth * m_zoom));
        for (int depth = 1; depth <= maxDepth; ++depth) {
            // One bar for each run of paragraphs at this depth or deeper.
            int i = 0;
            while (i < paragraphDepths.size() && i < extents.size()) {
                if (paragraphDepths[i] < depth) {
                    ++i;
                    continue;
                }
                const qreal top = depth == 1 ? 0 : extents[i].first;
                while (i + 1 < paragraphDepths.size() && i + 1 < extents.size() && paragraphDepths[i + 1] >= depth)
                    ++i;
                const qreal bottom = depth == 1 ? m_out.height : extents[i].second;
                Decoration bar;
                bar.type = Decoration::QuoteBar;
                bar.rect = QRectF((depth - 1) * step, top, width, bottom - top);
                m_out.decorations.append(bar);
                ++i;
            }
        }
    };
}

void BlockBuilder::codeText(int from, int to, const QString &language, const QTextCharFormat &format)
{
    if (to <= from) {
        addRun(m_cursor.position(), 0, from, 0, false);
        return;
    }
    const QString code = m_block.text.mid(from, to - from);
    const QList<TokenSpan> spans = highlight(code, language);
    int at = 0;
    for (const TokenSpan &span : spans) {
        if (span.start > at)
            source(from + at, from + int(span.start), format);
        QTextCharFormat colored = format;
        colored.setForeground(tokenColor(span.token, m_theme));
        if (span.token == Token::Comment)
            colored.setFontItalic(false);
        source(from + int(span.start), from + int(span.start + span.length), colored);
        at = int(span.start + span.length);
    }
    if (at < code.size())
        source(from + at, to, format);
}

void BlockBuilder::code()
{
    m_codeMode = true;
    const qreal padX = std::round(m_theme.codePaddingX * m_zoom);
    const qreal padY = std::round(m_theme.codePaddingY * m_zoom);
    m_out.docOffset.setY(padY);
    m_bottomPad = padY;
    setDocWidth(padX, padX);
    const QFont mono = m_theme.monoFont(m_zoom);
    QTextCharFormat format;
    format.setFont(mono);
    format.setForeground(m_theme.codeText);
    m_out.doc->setDefaultFont(mono);
    QTextOption option = m_out.doc->defaultTextOption();
    option.setTabStopDistance(QFontMetricsF(mono).horizontalAdvance(QLatin1Char(' ')) * 4);
    m_out.doc->setDefaultTextOption(option);
    m_cursor.setBlockFormat(lineFormat(codeLineHeight(m_theme, m_zoom)));

    Segment code{0, int(m_block.text.size())};
    QString language;
    // Typora hides the fences of a code block even while it is edited (the
    // language has a field of its own), but shows them while one is being typed.
    bool showFences = active();
    if (m_block.kind == BlockKind::CodeFence) {
        const FenceInfo info = fenceInfo(m_block.text);
        code = info.code;
        language = info.language;
        showFences = showFences && !info.codeLines;
    } else if (m_block.kind == BlockKind::FrontMatter) {
        const int first = int(m_block.text.indexOf(QLatin1Char('\n')));
        const int last = int(m_block.text.lastIndexOf(QLatin1Char('\n')));
        code = first < last ? Segment{first + 1, last} : Segment{first, first};
        // Typora shows front matter as plain, muted text, its keys not coloured.
        format.setForeground(m_theme.muted);
    }
    if (showFences && code.start > 0)
        source(0, code.start, markerFormat(format));
    codeText(code.start, code.end, language, format);
    if (showFences && code.end < m_block.text.size())
        source(code.end, int(m_block.text.size()), markerFormat(format));

    m_decorate = [this] {
        Decoration box;
        box.type = Decoration::CodeBox;
        box.rect = QRectF(0, 0, m_context.width, m_out.height);
        m_out.decorations.prepend(box);
    };
}

void BlockBuilder::texSource(int from, int to, const QTextCharFormat &format)
{
    QTextCharFormat command = format;
    command.setForeground(m_theme.texCommand);
    QTextCharFormat brace = format;
    brace.setForeground(m_theme.texBrace);
    const QString &text = m_block.text;
    int plain = from;
    int i = from;
    while (i < to) {
        const QChar c = text.at(i);
        int end = i;
        const QTextCharFormat *styled = nullptr;
        if (c == QLatin1Char('\\') && i + 1 < to) {
            end = i + 2;
            while (text.at(i + 1).isLetter() && end < to && text.at(end).isLetter())
                ++end;
            styled = &command;
        } else if (c == QLatin1Char('{') || c == QLatin1Char('}')) {
            end = i + 1;
            styled = &brace;
        }
        if (!styled) {
            ++i;
            continue;
        }
        if (i > plain)
            source(plain, i, format);
        source(i, end, *styled);
        plain = i = end;
    }
    if (to > plain)
        source(plain, to, format);
}

void BlockBuilder::mathBlock()
{
    const MathInfo info = mathInfo(m_block.text);
    const QString latex = m_block.text.mid(info.latex.start, info.latex.end - info.latex.start).trimmed();
    QTextCharFormat format = bodyFormat();
    if (active()) {
        // Typora's math card: a strip labelled "Math", the source on grey with
        // its TeX coloured, and the formula as it will look under it, all in one frame.
        m_codeMode = true;
        const qreal padX = std::round(8 * m_zoom);
        const qreal header = std::round(18 * m_zoom);
        const qreal sourcePad = std::round(4 * m_zoom);
        const qreal previewPad = std::round(16 * m_zoom);
        m_out.docOffset.setY(header + sourcePad);
        m_bottomPad = previewPad;
        setDocWidth(padX, padX);
        const QFont mono = m_theme.monoFont(m_zoom);
        QTextCharFormat code;
        code.setFont(mono);
        code.setForeground(m_theme.codeText);
        QTextCharFormat fence = markerFormat(code);
        fence.setFont(m_theme.monoFont(m_zoom, 0.75));
        m_cursor.setBlockFormat(lineFormat(codeLineHeight(m_theme, m_zoom)));
        source(0, info.latex.start, fence);
        texSource(info.latex.start, info.latex.end, code);
        source(info.latex.end, int(m_block.text.size()), fence);
        const int sourceBlocks = m_out.doc->blockCount();
        // The formula as it will look, under its source.
        const int position = m_cursor.position();
        QTextBlockFormat preview = lineFormat(bodyLineHeight(), Qt::AlignHCenter);
        preview.setLineHeight(0, QTextBlockFormat::SingleHeight);
        preview.setTopMargin(sourcePad + previewPad);
        m_cursor.insertBlock(preview);
        bool hasErrors = false;
        const bool inserted = !latex.isEmpty()
            && insertFormula(latex, true, format, 0, true, &hasErrors, m_context.mathNumber);
        const bool typesets = inserted && !hasErrors;
        if (!inserted) {
            QTextCharFormat note = bodyFormat(latex.isEmpty() ? m_theme.muted : m_theme.error);
            note.setFontItalic(true);
            m_cursor.insertText(latex.isEmpty() ? QStringLiteral("(empty formula)") : QStringLiteral("(cannot typeset this formula)"),
                                note);
        }
        addRun(position, m_cursor.position() - position, int(m_block.text.size()), 0, true);
        m_decorate = [this, sourceBlocks, header, sourcePad, typesets] {
            QRectF area;
            QTextBlock block = m_out.doc->begin();
            for (int i = 0; i < sourceBlocks && block.isValid(); ++i, block = block.next())
                area |= m_out.doc->documentLayout()->blockBoundingRect(block);
            Decoration card;
            card.type = Decoration::MathBox;
            card.rect = QRectF(0, 0, m_context.width, m_out.height);
            Decoration sourceArea;
            sourceArea.type = Decoration::MathSource;
            sourceArea.rect = QRectF(0, header, m_context.width, area.bottom() + m_out.docOffset.y() + sourcePad - header);
            Decoration label;
            label.type = Decoration::Label;
            label.text = QStringLiteral("Math");
            label.checked = typesets;
            label.rect = QRectF(0, 0, m_context.width - std::round(10 * m_zoom), header);
            m_out.decorations.prepend(sourceArea);
            m_out.decorations.prepend(card);
            m_out.decorations.append(label);
        };
        return;
    }
    setDocWidth(0, 0);
    QTextBlockFormat centred;
    centred.setAlignment(Qt::AlignHCenter);
    m_cursor.setBlockFormat(centred);
    if (latex.isEmpty()) {
        QTextCharFormat note = bodyFormat(m_theme.marker);
        atomic(QStringLiteral("$$ $$"), info.latex.start, info.latex.start, note);
        return;
    }
    if (!math(latex, true, format, info.latex.start, info.latex.end, 0, true, m_context.mathNumber)) {
        QTextCharFormat error = format;
        error.setFont(m_theme.monoFont(m_zoom));
        error.setForeground(m_theme.error);
        m_codeMode = true;
        source(0, int(m_block.text.size()), error);
    }
}

void BlockBuilder::table()
{
    m_inTable = true;
    tableBody();
}

void BlockBuilder::tableBody()
{
    setDocWidth(0, 0);
    const TableInfo info = tableInfo(m_block.text);
    const int columns = std::max(1, info.columns);
    const int rows = std::max(1, int(info.rows.size()));

    QTextTableFormat format;
    format.setBorder(1);
    format.setBorderBrush(m_theme.tableBorder);
    format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
    format.setBorderCollapse(true);
    format.setCellSpacing(0);
    format.setCellPadding(0);
    format.setMargin(0);
    format.setWidth(QTextLength(QTextLength::PercentageLength, 100));
    QTextTable *table = m_cursor.insertTable(rows, columns, format);

    const qreal padX = std::round(13 * m_zoom);
    const qreal padY = std::round(6 * m_zoom);
    for (int r = 0; r < rows; ++r) {
        const TableInfo::Row row = r < info.rows.size() ? info.rows[r] : TableInfo::Row{};
        for (int c = 0; c < columns; ++c) {
            QTextTableCell cell = table->cellAt(r, c);
            QTextTableCellFormat cellFormat = cell.format().toTableCellFormat();
            cellFormat.setLeftPadding(padX);
            cellFormat.setRightPadding(padX);
            cellFormat.setTopPadding(padY);
            cellFormat.setBottomPadding(padY);
            if (r == 0)
                cellFormat.setBackground(m_theme.tableHeaderBackground);
            else if (r % 2 == 0)
                cellFormat.setBackground(m_theme.tableStripe);
            cell.setFormat(cellFormat);

            m_cursor = cell.firstCursorPosition();
            const Align align = c < info.aligns.size() ? info.aligns[c] : Align::None;
            const Qt::Alignment alignment = align == Align::Center ? Qt::AlignHCenter
                : align == Align::Right                         ? Qt::AlignRight
                                                                : Qt::AlignLeft;
            m_cursor.setBlockFormat(lineFormat(bodyLineHeight(), alignment));
            if (c >= row.cells.size())
                continue;
            const Segment segment = row.cells[c];
            ContentMap map;
            map.text = m_block.text.mid(segment.start, segment.end - segment.start);
            for (int i = segment.start; i <= segment.end; ++i)
                map.sourceOf.append(i);
            QTextCharFormat text = bodyFormat();
            if (r == 0)
                text.setFontWeight(QFont::Bold);
            const QList<InlineNode> nodes = cachedInline(map.text, m_context.references);
            const bool inCell = active() && m_context.caret >= segment.start && m_context.caret <= segment.end;
            inlineNodes(map, nodes, text, inCell ? m_context.caret - segment.start : -1);
        }
    }
    // Qt keeps an empty paragraph before and after a table; they should take no room.
    for (QTextBlock block = m_out.doc->begin(); block.isValid(); block = block.next()) {
        if (m_out.doc->rootFrame() != QTextCursor(block).currentFrame())
            continue;
        QTextCursor collapse(block);
        QTextBlockFormat tiny;
        tiny.setLineHeight(0.01, QTextBlockFormat::FixedHeight);
        collapse.setBlockFormat(tiny);
        QTextCharFormat small;
        QFont font = m_theme.bodyFont(m_zoom);
        font.setPixelSize(1);
        small.setFont(font);
        collapse.setBlockCharFormat(small);
    }
}

void BlockBuilder::rule()
{
    setDocWidth(0, 0);
    if (active()) {
        m_cursor.setBlockFormat(lineFormat(bodyLineHeight()));
        source(0, int(m_block.text.size()), markerFormat(bodyFormat()));
        return;
    }
    addRun(0, 0, 0, int(m_block.text.size()), true);
    m_fixedHeight = std::max<qreal>(2, std::round(2 * m_zoom));
    m_decorate = [this] {
        Decoration line;
        line.type = Decoration::Rule;
        line.rect = QRectF(0, 0, m_context.width, m_out.height);
        m_out.decorations.append(line);
    };
}

void BlockBuilder::html()
{
    setDocWidth(0, 0);
    m_cursor.setBlockFormat(lineFormat(bodyLineHeight()));
    if (active()) {
        QTextCharFormat format;
        format.setFont(m_theme.monoFont(m_zoom));
        format.setForeground(m_theme.muted);
        source(0, int(m_block.text.size()), format);
        return;
    }
    ContentMap map = contentMap(m_block);
    const QList<InlineNode> nodes = cachedInline(map.text, m_context.references);
    inlineNodes(map, nodes, bodyFormat(), -1);
}

} // namespace ot
