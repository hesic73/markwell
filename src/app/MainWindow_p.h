#pragma once

#include "Icons.h"
#include "MainWindow.h"

#include <QAbstractFileIconProvider>
#include <QList>
#include <QString>

namespace markwell {

inline QList<MainWindow *> &openWindows()
{
    static QList<MainWindow *> windows;
    return windows;
}

inline constexpr QLatin1StringView Utf8("UTF-8");
// Reads any bytes, and writes them back unchanged.
inline constexpr QLatin1StringView Latin1("ISO-8859-1");

/// The file tree's icons: an outline document and a filled folder.
class SidebarIcons : public QAbstractFileIconProvider
{
public:
    QColor color{0x77, 0x77, 0x77};
    QIcon icon(IconType type) const override
    {
        return menuIcon(type == Folder ? QStringLiteral("folder") : QStringLiteral("file"), color);
    }
    QIcon icon(const QFileInfo &info) const override { return icon(info.isDir() ? Folder : File); }
};

} // namespace markwell
