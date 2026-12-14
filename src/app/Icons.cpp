#include "Icons.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QStandardPaths>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>

namespace markwell {

namespace {

/// 24x24 drawings; "%1" is the colour.
QString drawing(const QString &name)
{
    static const QHash<QString, QString> shapes = {
        {QStringLiteral("bold"),
         QStringLiteral("<path d='M7 5h6a3.5 3.5 0 0 1 0 7H7zM7 12h7a3.5 3.5 0 0 1 0 7H7z' fill='none' stroke='%1' "
                        "stroke-width='2.4' stroke-linejoin='round'/>")},
        {QStringLiteral("italic"),
         QStringLiteral("<path d='M10 5h8M6 19h8M15 5l-6 14' fill='none' stroke='%1' stroke-width='2' "
                        "stroke-linecap='round'/>")},
        {QStringLiteral("code"),
         QStringLiteral("<path d='M9 7l-5 5 5 5M15 7l5 5-5 5' fill='none' stroke='%1' stroke-width='2' "
                        "stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("link"),
         QStringLiteral("<path d='M10 14a4 4 0 0 0 5.7 0l3-3a4 4 0 0 0-5.7-5.7l-1 1M14 10a4 4 0 0 0-5.7 0l-3 3a4 4 0 0 0 "
                        "5.7 5.7l1-1' fill='none' stroke='%1' stroke-width='2' stroke-linecap='round'/>")},
        {QStringLiteral("quote"),
         QStringLiteral("<path d='M4 18v-5c0-4 2-6.5 5.5-7.5l.7 1.6C8 8 7.2 9.6 7.2 11.5H10V18zM13 18v-5c0-4 2-6.5 "
                        "5.5-7.5l.7 1.6C17 8 16.2 9.6 16.2 11.5H19V18z' fill='%1'/>")},
        {QStringLiteral("ordered"),
         QStringLiteral("<path d='M10 6h10M10 12h10M10 18h10' stroke='%1' stroke-width='2' stroke-linecap='round'/>"
                        "<path d='M4.5 4.5L6 3.8V8.2M3.8 10.8c.4-.6 2.4-.9 2.4.4 0 1-2.4 2-2.4 3h2.6M3.8 16.6c.6-.5 "
                        "2.4-.6 2.4.6 0 .7-.8.9-1.3.9.6 0 1.4.3 1.4 1 0 1.2-2 1.2-2.6.6' fill='none' stroke='%1' "
                        "stroke-width='1.2' stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("bullets"),
         QStringLiteral("<path d='M10 6h10M10 12h10M10 18h10' stroke='%1' stroke-width='2' stroke-linecap='round'/>"
                        "<circle cx='5' cy='6' r='1.6' fill='%1'/><circle cx='5' cy='12' r='1.6' fill='%1'/>"
                        "<circle cx='5' cy='18' r='1.6' fill='%1'/>")},
        {QStringLiteral("task"),
         QStringLiteral("<rect x='4' y='4' width='16' height='16' rx='3' fill='none' stroke='%1' stroke-width='2'/>"
                        "<path d='M8 12.3l2.8 2.7L16 9.3' fill='none' stroke='%1' stroke-width='2' "
                        "stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("cut"),
         QStringLiteral("<circle cx='7' cy='17' r='2.6' fill='none' stroke='%1' stroke-width='1.6'/>"
                        "<circle cx='17' cy='17' r='2.6' fill='none' stroke='%1' stroke-width='1.6'/>"
                        "<path d='M8.8 15L16 4.5M15.2 15L8 4.5' stroke='%1' stroke-width='1.6' stroke-linecap='round'/>")},
        {QStringLiteral("copy"),
         QStringLiteral("<rect x='8' y='8' width='11' height='11' rx='2' fill='none' stroke='%1' stroke-width='1.6'/>"
                        "<path d='M16 5.5V5a2 2 0 0 0-2-2H7a2 2 0 0 0-2 2v7a2 2 0 0 0 2 2h.5' fill='none' stroke='%1' "
                        "stroke-width='1.6'/>")},
        {QStringLiteral("paste"),
         QStringLiteral("<rect x='5' y='5' width='14' height='16' rx='2' fill='none' stroke='%1' stroke-width='1.6'/>"
                        "<rect x='9' y='3' width='6' height='4' rx='1' fill='none' stroke='%1' stroke-width='1.6'/>"
                        "<path d='M9 12h6M9 16h6' stroke='%1' stroke-width='1.6' stroke-linecap='round'/>")},
        {QStringLiteral("delete"),
         QStringLiteral("<path d='M4 6.5h16M9.5 6.5V4.5h5v2M6.5 6.5l1 13.5h9l1-13.5' fill='none' stroke='%1' "
                        "stroke-width='1.6' stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("outdent"),
         QStringLiteral("<path d='M11 6h9M11 10h9M11 14h9M4 18h16' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"
                        "<path d='M8 7.5L4.5 10 8 12.5' fill='none' stroke='%1' stroke-width='1.6' "
                        "stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("indent"),
         QStringLiteral("<path d='M11 6h9M11 10h9M11 14h9M4 18h16' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>"
                        "<path d='M4.5 7.5L8 10l-3.5 2.5' fill='none' stroke='%1' stroke-width='1.6' "
                        "stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("bell"),
         QStringLiteral("<path d='M6 16.5V11a6 6 0 0 1 12 0v5.5l1.5 1.5h-15zM10 20.5a2 2 0 0 0 4 0' fill='none' "
                        "stroke='%1' stroke-width='1.5' stroke-linejoin='round'/>")},
        {QStringLiteral("close"),
         QStringLiteral("<path d='M6 6l12 12M18 6L6 18' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>")},
        {QStringLiteral("up"),
         QStringLiteral("<path d='M6.5 14.5L12 9l5.5 5.5' fill='none' stroke='%1' stroke-width='1.8' "
                        "stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("down"),
         QStringLiteral("<path d='M6.5 9.5L12 15l5.5-5.5' fill='none' stroke='%1' stroke-width='1.8' "
                        "stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("left"),
         QStringLiteral("<path d='M14.5 6.5L9 12l5.5 5.5' fill='none' stroke='%1' stroke-width='1.8' "
                        "stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("right"),
         QStringLiteral("<path d='M9.5 6.5L15 12l-5.5 5.5' fill='none' stroke='%1' stroke-width='1.8' "
                        "stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("folder"),
         QStringLiteral("<path d='M3 6.5A1.5 1.5 0 0 1 4.5 5h5l2 2.5h8A1.5 1.5 0 0 1 21 9v9a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 "
                        "1.5 0 0 1 3 18z' fill='%1'/>")},
        {QStringLiteral("file"),
         QStringLiteral("<path d='M6 3.5h8l4 4v13H6z' fill='none' stroke='%1' stroke-width='1.4' stroke-linejoin='round'/>"
                        "<path d='M9 11h6M9 14h6M9 17h4' stroke='%1' stroke-width='1.2' stroke-linecap='round'/>")},
        {QStringLiteral("plus"),
         QStringLiteral("<path d='M12 5v14M5 12h14' stroke='%1' stroke-width='1.8' stroke-linecap='round'/>")},
        {QStringLiteral("source"),
         QStringLiteral("<path d='M8.5 7.5L4 12l4.5 4.5M15.5 7.5L20 12l-4.5 4.5M13.5 5.5l-3 13' fill='none' stroke='%1' "
                        "stroke-width='1.6' stroke-linecap='round' stroke-linejoin='round'/>")},
        {QStringLiteral("updown"),
         QStringLiteral("<path d='M8.5 9.5L12 6l3.5 3.5M8.5 14.5L12 18l3.5-3.5' fill='none' stroke='%1' "
                        "stroke-width='1.6' stroke-linecap='round' stroke-linejoin='round'/>")},
    };
    return shapes.value(name);
}

QPixmap render(const QString &name, const QColor &color, int size, qreal ratio)
{
    const QString svg = QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'>%1</svg>")
                            .arg(drawing(name).arg(color.name()));
    QSvgRenderer renderer(svg.toUtf8());
    QPixmap pixmap(QSize(size, size) * ratio);
    pixmap.fill(Qt::transparent);
    pixmap.setDevicePixelRatio(ratio);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter, QRectF(0, 0, size, size));
    return pixmap;
}

} // namespace

QIcon menuIcon(const QString &name, const QColor &color, int size)
{
    QIcon icon;
    // Sharp at the usual screen scales.
    for (const qreal ratio : {1.0, 1.25, 1.5, 2.0, 3.0})
        icon.addPixmap(render(name, color, size, ratio));
    return icon;
}

QString cachedSvg(const QString &name, const QString &svg)
{
    const QString path = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
                             .filePath(name + QStringLiteral(".svg"));
    if (!QFileInfo::exists(path)) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (file.open(QIODevice::WriteOnly))
            file.write(svg.toUtf8());
    }
    return path;
}

} // namespace markwell
