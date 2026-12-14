#include "Settings.h"

#include <QSettings>

namespace ot {

namespace {

constexpr char NoticePrefix[] = "notices/";

} // namespace

Settings &Settings::instance()
{
    static Settings *settings = new Settings;
    return *settings;
}

const QList<Settings::Definition> &Settings::definitions()
{
    using namespace pref;
    // Defaults follow Typora 1.9 where it has the setting.
    static const QList<Definition> all = {
        {Theme, QStringLiteral("Github")},
        {Zoom, 1.0},
        {Sidebar, true},
        {SidebarOutline, true},
        {Folder, QString()},
        {Geometry, QByteArray()},
        {Recent, QStringList()},
        {LastFile, QString()},
        {ExportPrevious, QString()},

        {OnLaunch, QStringLiteral("folder")},
        {LaunchFolder, QString()},
        {CollapsibleOutline, false},
        {AutoSave, false},
        {SaveOnSwitch, false},
        {RecordRecent, true},

        {LineEnding, QStringLiteral("lf")},
        {FocusMode, false},
        {TypewriterMode, false},

        // Pasted pictures are always written somewhere; "none" keeps them next
        // to the document in ./assets.
        {ImageInsert, QStringLiteral("none")},
        {ImageFolder, QStringLiteral("./assets")},
        {ImageApplyLocal, true},
        {ImageRelative, true},
        {ImageDotSlash, false},
        {ImageEscape, false},

        {MathNumbering, false},

        {PdfPaper, QStringLiteral("A4")},
        {PdfMargin, 18},
        {PdfTheme, QString()},
        {PdfPageBreak, false},
        {PdfHeader, QString()},
        {PdfFooter, QString()},
        {PdfAuthor, QString()},
        {HtmlOutline, false},
        {HtmlTheme, QString()},
        {HtmlHead, QString()},
        {HtmlBody, QString()},
        {OpenExportedFile, false},
        {OpenExportedFolder, false},

        {FontSizeAuto, true},
        {FontSize, 16},
        {WheelZoom, true},
        {StatusBar, true},
        {ReadingSpeed, 382},
        {SeparateDarkTheme, false},
        {DarkTheme, QStringLiteral("Night")},

    };
    return all;
}

const Settings::Definition *Settings::definition(QAnyStringView key)
{
    for (const Definition &d : definitions()) {
        if (QAnyStringView::equal(QLatin1StringView(d.key), key))
            return &d;
    }
    return nullptr;
}

QVariant Settings::value(const char *key) const
{
    const Definition *d = definition(QLatin1StringView(key));
    const QVariant fallback = d ? d->fallback : QVariant();
    const QVariant stored = QSettings().value(QLatin1StringView(key), fallback);
    // QSettings returns strings for values it read back from the file.
    if (fallback.isValid() && stored.metaType() != fallback.metaType() && stored.canConvert(fallback.metaType())) {
        QVariant converted = stored;
        converted.convert(fallback.metaType());
        return converted;
    }
    return stored;
}

void Settings::setValue(const char *key, const QVariant &value)
{
    QSettings settings;
    if (settings.value(QLatin1StringView(key)) == value && settings.contains(QLatin1StringView(key)))
        return;
    settings.setValue(QLatin1StringView(key), value);
    emit changed(QString::fromLatin1(key));
}

void Settings::remove(const char *key)
{
    QSettings settings;
    if (!settings.contains(QLatin1StringView(key)))
        return;
    settings.remove(QLatin1StringView(key));
    emit changed(QString::fromLatin1(key));
}

bool Settings::isNoticeHidden(const QString &id) const
{
    return QSettings().value(QLatin1StringView(NoticePrefix) + id, false).toBool();
}

void Settings::setNoticeHidden(const QString &id, bool hidden)
{
    QSettings settings;
    if (hidden)
        settings.setValue(QLatin1StringView(NoticePrefix) + id, true);
    else
        settings.remove(QLatin1StringView(NoticePrefix) + id);
}

void Settings::resetNotices()
{
    QSettings settings;
    settings.beginGroup(QLatin1StringView(NoticePrefix).chopped(1));
    settings.remove(QString());
}

} // namespace ot
