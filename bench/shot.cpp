// Renders a Markdown file in the editor and saves a picture of it, for
// comparing looks without a desktop. Not a test:
//
//   QT_QPA_PLATFORM=offscreen build/bench/markwell-shot FILE.md OUT.png [options]
//
// Options: --theme NAME, --size WxH, --top BLOCK (scroll so the block is at
// the top), --caret BLOCK:OFFSET (put the caret there, with focus),
// --unfocused (take the focus away after placing the caret).

#include "MarkdownEditor.h"

#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QScrollBar>

#include <cstdio>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 3) {
        std::fprintf(stderr, "usage: %s FILE.md OUT.png [--theme NAME] [--size WxH] [--top BLOCK] [--caret B:O]\n", argv[0]);
        return 2;
    }
    QFile file(args[1]);
    if (!file.open(QIODevice::ReadOnly)) {
        std::fprintf(stderr, "cannot read %s\n", qPrintable(args[1]));
        return 1;
    }
    QString theme = QStringLiteral("Github");
    QSize size(1000, 1300);
    int top = -1;
    int caretBlock = -1;
    int caretOffset = 0;
    bool unfocused = false;
    bool numberMath = false;
    qreal zoom = 1.0;
    for (int i = 3; i < args.size(); ++i) {
        const QString &arg = args[i];
        const QString value = args.value(i + 1);
        if (arg == QLatin1String("--theme")) {
            theme = value;
            ++i;
        } else if (arg == QLatin1String("--size")) {
            size = QSize(value.section(QLatin1Char('x'), 0, 0).toInt(), value.section(QLatin1Char('x'), 1, 1).toInt());
            ++i;
        } else if (arg == QLatin1String("--zoom")) {
            zoom = value.toDouble();
            ++i;
        } else if (arg == QLatin1String("--top")) {
            top = value.toInt();
            ++i;
        } else if (arg == QLatin1String("--caret")) {
            caretBlock = value.section(QLatin1Char(':'), 0, 0).toInt();
            caretOffset = value.section(QLatin1Char(':'), 1, 1).toInt();
            ++i;
        } else if (arg == QLatin1String("--unfocused")) {
            unfocused = true;
        } else if (arg == QLatin1String("--number-math")) {
            numberMath = true;
        }
    }

    QWidget window;
    window.resize(size);
    markwell::MarkdownEditor editor(&window);
    editor.resize(size);
    editor.setTheme(markwell::EditorTheme::byName(theme));
    editor.setAutoNumberMath(numberMath);
    if (zoom > 0)
        editor.setZoom(zoom);
    editor.setBaseDir(QFileInfo(args[1]).absolutePath());
    editor.setMarkdown(QString::fromUtf8(file.readAll()));
    window.show();
    app.processEvents();
    if (caretBlock >= 0) {
        editor.setFocus();
        editor.setCaret(markwell::Pos{caretBlock, caretOffset});
    }
    if (top >= 0)
        editor.goToBlock(top);
    if (caretBlock >= 0)
        editor.setCaret(markwell::Pos{caretBlock, caretOffset});
    if (unfocused)
        editor.clearFocus();
    for (int i = 0; i < 5; ++i)
        app.processEvents();
    if (!window.grab().save(args[2])) {
        std::fprintf(stderr, "cannot write %s\n", qPrintable(args[2]));
        return 1;
    }
    return 0;
}
