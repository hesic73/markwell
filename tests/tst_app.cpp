#include "MainWindow.h"
#include "MarkdownEditor.h"
#include "Settings.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>

using namespace ot;

namespace {

void writeFile(const QString &path, const QString &text)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(text.toUtf8());
}

} // namespace

/// The window around the editor: preferences, menus, the sidebar.
class TestApp : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Never touch the user's own settings.
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("open-typora-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_app"));
        QSettings().clear();
        QVERIFY(QSettings().fileName().contains(QLatin1String("qttest")));
    }

    void cleanupTestCase() { QSettings().clear(); }

    void settingsDefaults()
    {
        Settings &settings = Settings::instance();
        QCOMPARE(settings.text(pref::Theme), QStringLiteral("Github"));
        QCOMPARE(settings.number(pref::ReadingSpeed), 382);
        QCOMPARE(settings.flag(pref::StatusBar), true);
        QCOMPARE(settings.text(pref::LineEnding), QStringLiteral("lf"));
        // Every key is defined once.
        QSet<QString> keys;
        for (const Settings::Definition &d : Settings::definitions()) {
            QVERIFY2(!keys.contains(QString::fromLatin1(d.key)), d.key);
            keys.insert(QString::fromLatin1(d.key));
        }
    }

    void settingsPersist()
    {
        Settings &settings = Settings::instance();
        QSignalSpy spy(&settings, &Settings::changed);
        settings.setValue(pref::ReadingSpeed, 250);
        settings.setValue(pref::ImageInsert, QStringLiteral("assets"));
        settings.setValue(pref::ReadingSpeed, 250); // unchanged: no signal
        QCOMPARE(spy.count(), 2);
        QCOMPARE(spy.at(0).at(0).toString(), QString::fromLatin1(pref::ReadingSpeed));
        QSettings().sync();
        // Read back as a new process would: through QSettings, from the file.
        QSettings fresh;
        QCOMPARE(fresh.value(QLatin1StringView(pref::ReadingSpeed)).toInt(), 250);
        QCOMPARE(settings.number(pref::ReadingSpeed), 250);
        QCOMPARE(settings.text(pref::ImageInsert), QStringLiteral("assets"));
        settings.reset(pref::ReadingSpeed);
        QCOMPARE(settings.number(pref::ReadingSpeed), 382);
        QVERIFY(!QSettings().contains(QLatin1StringView(pref::ReadingSpeed)));
        settings.reset(pref::ImageInsert);
    }

    void settingsNotices()
    {
        Settings &settings = Settings::instance();
        settings.setNoticeHidden(QStringLiteral("focus"), true);
        QVERIFY(settings.isNoticeHidden(QStringLiteral("focus")));
        settings.resetNotices();
        QVERIFY(!settings.isNoticeHidden(QStringLiteral("focus")));
    }

    void windowAppliesSettings()
    {
        auto *window = new MainWindow;
        Settings &settings = Settings::instance();
        settings.setValue(pref::Theme, QStringLiteral("Night"));
        QCOMPARE(window->editor()->theme().name, QStringLiteral("Night"));
        settings.setValue(pref::FontSizeAuto, false);
        settings.setValue(pref::FontSize, 20);
        QCOMPARE(window->editor()->theme().fontSize, 20.0);
        settings.reset(pref::FontSizeAuto);
        settings.reset(pref::FontSize);
        settings.reset(pref::Theme);
        QCOMPARE(window->editor()->theme().name, QStringLiteral("Github"));
        QCOMPARE(window->editor()->theme().fontSize, 16.0);
        delete window;
    }

    void outlineFollowsCaret()
    {
        MainWindow window;
        QString markdown;
        for (int i = 0; i < 3000; ++i)
            markdown += QStringLiteral("# Part %1\n\ntext\n\n## Section %1\n\nmore\n\n").arg(i);
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("long.md"));
        writeFile(path, markdown);
        QVERIFY(window.openFile(path));
        MarkdownEditor *e = window.editor();
        auto *outline = window.findChild<QTreeWidget *>(QStringLiteral("outline"));
        QVERIFY(outline);

        e->setCaret({4 * 1234 + 3, 0}); // the paragraph under "Section 1234"
        QVERIFY(outline->currentItem());
        QCOMPARE(outline->currentItem()->text(0), QStringLiteral("Section 1234"));
        e->setCaret({4 * 2000, 0}); // the heading itself
        QCOMPARE(outline->currentItem()->text(0), QStringLiteral("Part 2000"));

        // Moving about under one heading keeps it selected; the lookup is a
        // binary search, so there is no timing to test here.
        for (int i = 0; i < 16; ++i)
            e->setCaret({8000 + i, 0});
        QCOMPARE(outline->currentItem()->text(0), QStringLiteral("Section 2003"));
    }
};

QTEST_MAIN(TestApp)
#include "tst_app.moc"
