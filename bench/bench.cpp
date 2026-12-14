// Times the editor on a Markdown file: opening it, typing, resizing, zooming,
// scrolling and jumping around. Not a test; run it by hand:
//
//   python3 bench/gen.py 5000 /tmp/huge.md
//   QT_QPA_PLATFORM=offscreen build/bench/markwell-bench /tmp/huge.md
//
// Every step ends with the events it caused processed, the repaint included.

#include "MarkdownEditor.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QScrollBar>

#include <cstdio>

namespace {

/// Resident and peak resident memory in MB, from /proc (Linux only; 0 elsewhere).
std::pair<long, long> memoryMb()
{
    QFile status(QStringLiteral("/proc/self/status"));
    long rss = 0;
    long peak = 0;
    if (!status.open(QIODevice::ReadOnly))
        return {0, 0};
    for (const QByteArray &line : status.readAll().split('\n')) {
        const QList<QByteArray> parts = line.simplified().split(' ');
        if (parts.size() < 2)
            continue;
        if (parts[0] == "VmRSS:")
            rss = parts[1].toLong() / 1024;
        else if (parts[0] == "VmHWM:")
            peak = parts[1].toLong() / 1024;
    }
    return {rss, peak};
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s FILE.md [--number-math]\n", argv[0]);
        return 2;
    }
    bool numberMath = false;
    QString path;
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == QLatin1String("--number-math"))
            numberMath = true;
        else if (path.isEmpty())
            path = QString::fromLocal8Bit(argv[i]);
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        std::fprintf(stderr, "cannot read %s\n", qPrintable(path));
        return 1;
    }
    const QString markdown = QString::fromUtf8(file.readAll());

    markwell::MarkdownEditor editor;
    editor.setAutoNumberMath(numberMath);
    editor.resize(1000, 800);
    editor.show();
    app.processEvents();
    QScrollBar *bar = editor.verticalScrollBar();

    QElapsedTimer timer;
    timer.start();
    editor.setMarkdown(markdown);
    app.processEvents();
    std::printf("blocks:                  %lld\n", qlonglong(editor.blocks().size()));
    std::printf("open + paint:            %lld ms\n", timer.elapsed());

    editor.setCaret(markwell::Pos{int(editor.blocks().size() / 2), 0});
    app.processEvents();
    constexpr int Keys = 20;
    timer.restart();
    for (int i = 0; i < Keys; ++i) {
        editor.typeText(QStringLiteral("x"));
        app.processEvents();
    }
    std::printf("keystroke (mid doc):     %.2f ms\n", timer.elapsed() / double(Keys));

    timer.restart();
    editor.resize(900, 800);
    app.processEvents();
    std::printf("resize:                  %lld ms\n", timer.elapsed());

    timer.restart();
    editor.setZoom(1.1);
    app.processEvents();
    std::printf("zoom:                    %lld ms\n", timer.elapsed());

    timer.restart();
    editor.setZoom(1.0);
    app.processEvents();
    std::printf("zoom back:               %lld ms\n", timer.elapsed());

    // A screen at a time from the top, as far as 200 screens.
    bar->setValue(0);
    app.processEvents();
    constexpr int Pages = 200;
    int pages = 0;
    timer.restart();
    while (pages < Pages && bar->value() < bar->maximum()) {
        bar->setValue(bar->value() + bar->pageStep());
        app.processEvents();
        ++pages;
    }
    std::printf("scroll, per screen:      %.2f ms (%d screens)\n", pages ? timer.elapsed() / double(pages) : 0.0,
                pages);

    timer.restart();
    editor.goToBlock(int(editor.blocks().size()) - 1);
    app.processEvents();
    std::printf("go to last block:        %lld ms\n", timer.elapsed());

    timer.restart();
    editor.goToBlock(0);
    app.processEvents();
    std::printf("go to first block:       %lld ms\n", timer.elapsed());

    timer.restart();
    const QString saved = editor.markdown();
    std::printf("serialize:               %lld ms\n", timer.elapsed());

    const auto [rss, peak] = memoryMb();
    std::printf("RSS now / peak:          %ld / %ld MB\n", rss, peak);
    return saved.isEmpty() && !markdown.isEmpty() ? 1 : 0;
}
