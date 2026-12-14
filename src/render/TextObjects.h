#pragma once

#include "MathRenderer.h"

#include <QTextCursor>
#include <QTextFormat>

namespace markwell {

/// Inline objects drawn by this code rather than by Qt.
constexpr int MathObjectType = QTextFormat::UserObject + 2;
constexpr int MathSourceProperty = QTextFormat::UserProperty + 20;

/// Inserts typeset LaTeX that sits on the baseline of `textFormat`'s font.
/// `maxWidth` shrinks a formula that would not fit. When `fullWidth` is true
/// (standalone display math blocks), tagged formulas span the column so `\tag`
/// boxes align at its right edge. Returns false, and inserts nothing, when the
/// source is empty or cannot be laid out. If `hasErrors` is non-null, it is set
/// to whether the formula reported parse/layout errors.
bool insertMath(QTextCursor &cursor, const QString &latex, bool display, const QTextCharFormat &textFormat,
                qreal maxWidth = 0, qreal sizeFactor = 0, bool fullWidth = false, bool *hasErrors = nullptr,
                const QColor &errorColor = QColor(), const MathTypesetOptions &mathOptions = {});

/// Whether the LaTeX typesets without errors.
bool mathTypesets(const QString &latex, bool display, qreal pixelSize);

} // namespace markwell
