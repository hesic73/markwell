#include "MainWindow.h"
#include "MathRenderer.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>

#include <cstring>

namespace {

bool hasPlatformArg(int argc, char *argv[])
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-platform") == 0 || std::strncmp(argv[i], "-platform=", 10) == 0)
            return true;
    }
    return false;
}

} // namespace

int main(int argc, char *argv[])
{
    // GNOME's Wayland compositor does not draw server-side window decorations,
    // which leaves Qt Wayland using its fallback "bradient" titlebar. Prefer
    // XWayland (xcb) on GNOME when no platform was explicitly requested so the
    // window gets native GNOME rounded titlebars and window buttons.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") && !hasPlatformArg(argc, argv)
        && !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && !qEnvironmentVariableIsEmpty("DISPLAY")
        && qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains(QLatin1String("GNOME"), Qt::CaseInsensitive)) {
        qputenv("QT_QPA_PLATFORM", "xcb;wayland");
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("open-typora"));
    QApplication::setApplicationDisplayName(QStringLiteral("Open Typora"));
    QApplication::setOrganizationName(QStringLiteral("open-typora"));
    QApplication::setApplicationVersion(QStringLiteral(OT_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("open-typora"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/open-typora.svg")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("A Markdown editor in the manner of Typora."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Markdown files or a folder to open."));
    parser.process(app);

    ot::math::requireFont();

    const QStringList paths = parser.positionalArguments();
    if (paths.isEmpty()) {
        auto *window = new ot::MainWindow;
        window->restoreOnLaunch();
        window->show();
    } else {
        for (const QString &path : paths) {
            auto *window = new ot::MainWindow;
            window->openPath(path);
            window->show();
        }
    }
    return app.exec();
}
