#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>

namespace markwell {

/// The keys of every preference, as stored with QSettings.
namespace pref {
// Window state
inline constexpr char Theme[] = "theme";
inline constexpr char Zoom[] = "zoom";
inline constexpr char Sidebar[] = "sidebar";
inline constexpr char SidebarOutline[] = "sidebarOutline";
inline constexpr char Folder[] = "folder";
inline constexpr char Geometry[] = "geometry";
inline constexpr char Recent[] = "recent";
inline constexpr char LastFile[] = "lastFile";
inline constexpr char ExportPrevious[] = "export/previous";

// Files
inline constexpr char OnLaunch[] = "files/onLaunch";            // "new", "folder", "file", "custom"
inline constexpr char LaunchFolder[] = "files/launchFolder";
inline constexpr char CollapsibleOutline[] = "files/collapsibleOutline";
inline constexpr char AutoSave[] = "autosave";
inline constexpr char SaveOnSwitch[] = "files/saveOnSwitch";
inline constexpr char RecordRecent[] = "files/recordRecent";

// Editor
inline constexpr char LineEnding[] = "editor/lineEnding";       // "lf", "crlf"
inline constexpr char FocusMode[] = "editor/focusMode";
inline constexpr char TypewriterMode[] = "editor/typewriterMode";

// Image
inline constexpr char ImageInsert[] = "image/insert";           // "none", "folder", "assets", "named", "custom"
inline constexpr char ImageFolder[] = "image/folder";
inline constexpr char ImageApplyLocal[] = "image/applyLocal";
inline constexpr char ImageRelative[] = "image/relative";
inline constexpr char ImageDotSlash[] = "image/dotSlash";
inline constexpr char ImageEscape[] = "image/escape";

// Markdown
inline constexpr char MathNumbering[] = "markdown/mathNumbering";

// Export
inline constexpr char PdfPaper[] = "export/pdfPaper";
inline constexpr char PdfMargin[] = "export/pdfMargin";         // millimetres
inline constexpr char PdfTheme[] = "export/pdfTheme";           // "" = current theme
inline constexpr char PdfPageBreak[] = "export/pdfPageBreak";
inline constexpr char PdfHeader[] = "export/pdfHeader";
inline constexpr char PdfFooter[] = "export/pdfFooter";
inline constexpr char PdfAuthor[] = "export/pdfAuthor";
inline constexpr char HtmlOutline[] = "export/htmlOutline";
inline constexpr char HtmlTheme[] = "export/htmlTheme";
inline constexpr char HtmlHead[] = "export/htmlHead";
inline constexpr char HtmlBody[] = "export/htmlBody";
inline constexpr char OpenExportedFile[] = "export/openFile";
inline constexpr char OpenExportedFolder[] = "export/openFolder";

// Appearance
inline constexpr char FontSizeAuto[] = "appearance/fontSizeAuto";
inline constexpr char FontSize[] = "appearance/fontSize";
inline constexpr char WheelZoom[] = "appearance/wheelZoom";
inline constexpr char StatusBar[] = "appearance/statusBar";
inline constexpr char ReadingSpeed[] = "appearance/readingSpeed";
inline constexpr char SeparateDarkTheme[] = "appearance/separateDarkTheme";
inline constexpr char DarkTheme[] = "appearance/darkTheme";

// General
} // namespace pref

/// Every preference with its default, stored with QSettings. One instance is
/// shared by all windows; each listens to changed() and applies what it shows.
class Settings : public QObject
{
    Q_OBJECT

public:
    struct Definition {
        const char *key;
        QVariant fallback;
    };

    static Settings &instance();
    static const QList<Definition> &definitions();
    static const Definition *definition(QAnyStringView key);

    QVariant value(const char *key) const;
    bool flag(const char *key) const { return value(key).toBool(); }
    int number(const char *key) const { return value(key).toInt(); }
    double real(const char *key) const { return value(key).toDouble(); }
    QString text(const char *key) const { return value(key).toString(); }
    QStringList list(const char *key) const { return value(key).toStringList(); }

    void setValue(const char *key, const QVariant &value);
    void remove(const char *key);
    /// Back to the default.
    void reset(const char *key) { remove(key); }

    /// Notices with "Do not show again" remember that here.
    bool isNoticeHidden(const QString &id) const;
    void setNoticeHidden(const QString &id, bool hidden);
    void resetNotices();

signals:
    void changed(const QString &key);

private:
    Settings() = default;
};

} // namespace markwell
