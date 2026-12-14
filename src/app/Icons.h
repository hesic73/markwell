#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

namespace markwell {

/// Line icons for the context menu's buttons (bold, italic, code, link, quote,
/// ordered, bullets, task, cut, copy, paste, delete, outdent, indent) and the
/// window's chrome (bell, close, up, down, left, right, folder, plus, source, updown).
QIcon menuIcon(const QString &name, const QColor &color, int size = 16);

/// Writes an SVG to the cache folder once and returns its path, for style
/// sheets, which take images by file name.
QString cachedSvg(const QString &name, const QString &svg);

} // namespace markwell
