// Grabs the window and its popovers offscreen, for a visual check.
//   QT_QPA_PLATFORM=offscreen build/bench/markwell-ui-shot OUTDIR FILE.md THEME WHAT
// WHAT: window, source, menu-file, menu-edit, menu-paragraph, menu-format,
//       menu-view, quick, count, prefs, context

#include "MainWindow.h"
#include "Settings.h"

#include <QApplication>
#include <cstdio>
#include <QContextMenuEvent>
#include <QDir>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

namespace {

void saveGrab(QWidget *widget, const QString &path)
{
    QApplication::processEvents();
    if (!widget || !widget->grab().save(path))
        std::fprintf(stderr, "could not write %s\n", qPrintable(path));
}

QMenu *menuNamed(QMenuBar *bar, const QString &title)
{
    for (QAction *action : bar->actions()) {
        if (action->menu() && action->text().remove(QLatin1Char('&')) == title)
            return action->menu();
    }
    return nullptr;
}

void grabMenu(QMenu *menu, const QPoint &at, const QString &path)
{
    QTimer::singleShot(0, menu, [menu, path] {
        if (QWidget *popup = QApplication::activePopupWidget())
            saveGrab(popup, path);
        menu->close();
    });
    menu->exec(at);
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    if (argc < 5) {
        std::fprintf(stderr, "usage: %s OUTDIR FILE.md THEME WHAT\n", argv[0]);
        return 2;
    }
    const QString outDir = QString::fromLocal8Bit(argv[1]);
    const QString file = QString::fromLocal8Bit(argv[2]);
    const QString theme = QString::fromLocal8Bit(argv[3]);
    const QString what = QString::fromLocal8Bit(argv[4]);
    QDir().mkpath(outDir);

    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("markwell-shots"));
    QCoreApplication::setApplicationName(QStringLiteral("ui-shot"));
    QSettings().clear();
    markwell::Settings::instance().setValue(markwell::pref::Theme, theme);
    markwell::Settings::instance().setValue(markwell::pref::Sidebar, true);
    markwell::Settings::instance().setValue(markwell::pref::SidebarOutline, what == QLatin1String("outline"));

    QFile source(file);
    if (!source.open(QIODevice::ReadOnly))
        return 1;

    markwell::MainWindow window;
    window.resize(1100, 860);
    window.show();
    window.openFile(file);
    app.processEvents();

    const QString path = outDir + QLatin1Char('/') + what + QLatin1Char('-') + theme.toLower() + QStringLiteral(".png");
    if (what == QLatin1String("window") || what == QLatin1String("outline")) {
        saveGrab(&window, path);
    } else if (what == QLatin1String("source")) {
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->text().remove(QLatin1Char('&')) == QLatin1String("Source Code Mode")) {
                action->trigger();
                break;
            }
        }
        app.processEvents();
        saveGrab(&window, path);
    } else if (what == QLatin1String("quick")) {
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->text().remove(QLatin1Char('&')) == QLatin1String("Open Quickly...")) {
                action->trigger();
                break;
            }
        }
        app.processEvents();
        if (QWidget *popup = QApplication::activePopupWidget())
            saveGrab(popup, path);
        else
            saveGrab(&window, path);
    } else if (what == QLatin1String("count")) {
        for (QAction *action : window.findChildren<QAction *>()) {
            if (action->text().remove(QLatin1Char('&')).startsWith(QLatin1String("Toggle Word Count"))) {
                action->trigger();
                break;
            }
        }
        app.processEvents();
        if (QWidget *popup = QApplication::activePopupWidget())
            saveGrab(popup, path);
    } else if (what == QLatin1String("prefs")) {
        window.showPreferences();
        app.processEvents();
        saveGrab(&window, path);
    } else if (what.startsWith(QLatin1String("menu-"))) {
        const QString title = what.mid(5);
        const QString name = title.at(0).toUpper() + title.mid(1);
        QMenu *menu = menuNamed(window.menuBar(), name);
        if (!menu)
            return 3;
        grabMenu(menu, window.mapToGlobal(QPoint(30, window.menuBar()->height())), path);
    } else if (what == QLatin1String("context")) {
        QTimer::singleShot(0, &window, [path] {
            if (QWidget *popup = QApplication::activePopupWidget())
                saveGrab(popup, path);
            if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget()))
                menu->close();
        });
        const QPoint local = window.editor()->viewport()->rect().center();
        QContextMenuEvent event(QContextMenuEvent::Mouse, local, window.editor()->viewport()->mapToGlobal(local));
        QApplication::sendEvent(window.editor()->viewport(), &event);
    } else {
        std::fprintf(stderr, "unknown shot %s\n", qPrintable(what));
        return 2;
    }
    return 0;
}
