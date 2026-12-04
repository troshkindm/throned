#include <QDir>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "include/ui/setting/StoreApplications.h"

using namespace InstalledApplications;

namespace {
// Single-quoted attributes: moc reads this file too, and loses its place in a raw string that holds double quotes.
const char kDesktopApp[] =
    "<?xml version='1.0' encoding='utf-8'?>\n"
    "<Package xmlns='http://schemas.microsoft.com/appx/manifest/foundation/windows10'\n"
    "         xmlns:uap='http://schemas.microsoft.com/appx/manifest/uap/windows10'>\n"
    "  <Identity Name='Example.DemoChat' Publisher='CN=Example' Version='1.2.3.0' />\n"
    "  <Properties>\n"
    "    <DisplayName>Demo Chat</DisplayName>\n"
    "    <PublisherDisplayName>Example</PublisherDisplayName>\n"
    "  </Properties>\n"
    "  <Applications>\n"
    "    <Application Id='App' Executable='app\\DemoChat.exe' EntryPoint='Windows.FullTrustApplication'>\n"
    "      <uap:VisualElements DisplayName='ms-resource:AppName' />\n"
    "    </Application>\n"
    "    <Application Id='Helper' Executable='app\\DemoChat.exe' />\n"
    "    <Application Id='Updater' Executable='DemoUpdater.exe' />\n"
    "  </Applications>\n"
    "</Package>\n";

void writeFile(const QString &path, const QByteArray &content) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}
} // namespace

class StoreApplicationsTest : public QObject {
    Q_OBJECT

private slots:
    void manifestNamesItsPrograms() {
        const StoreManifest manifest = ParseStoreManifest(kDesktopApp);
        QCOMPARE(manifest.displayName, QStringLiteral("Demo Chat"));
        QCOMPARE(manifest.executables, QStringList({QStringLiteral("app\\DemoChat.exe"), QStringLiteral("DemoUpdater.exe")}));
    }

    void resourceNameIsNotAName() {
        const StoreManifest manifest = ParseStoreManifest(
            "<Package><Properties><DisplayName>ms-resource:AppStoreName</DisplayName></Properties>"
            "<Applications><Application Id='App' Executable='Demo.exe'><VisualElements DisplayName='Shown'/></Application></Applications></Package>");
        QVERIFY(manifest.displayName.isEmpty());
        QCOMPARE(manifest.executables, QStringList{QStringLiteral("Demo.exe")});
    }

    void hostedAndFrameworkPackagesHaveNoProgram() {
        QVERIFY(ParseStoreManifest("<Package><Applications><Application Id='App' StartPage='index.html'/></Applications></Package>").executables.isEmpty());
        QVERIFY(ParseStoreManifest("<Package><Properties><Framework>true</Framework></Properties></Package>").executables.isEmpty());
        QVERIFY(ParseStoreManifest("not xml at all").executables.isEmpty());
    }

    void packagesBecomePrograms() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString recorded = dir.filePath(QStringLiteral("elsewhere/chat"));
        const QString byDefault = dir.filePath(QStringLiteral("apps/Example.DemoPlayer_2.0.0.0_x64__abcdefgh12345"));
        writeFile(recorded + QStringLiteral("/AppxManifest.xml"), kDesktopApp);
        writeFile(byDefault + QStringLiteral("/AppxManifest.xml"),
                  "<Package><Properties><DisplayName>ms-resource:Name</DisplayName></Properties>"
                  "<Applications><Application Executable='DemoPlayer.exe'/></Applications></Package>");

        QSettings repository(dir.filePath(QStringLiteral("packages.ini")), QSettings::IniFormat);
        repository.setValue(QStringLiteral("Example.DemoChat_1.2.3.0_x64__abcdefgh12345/PackageRootFolder"), recorded);
        repository.setValue(QStringLiteral("Example.DemoPlayer_2.0.0.0_x64__abcdefgh12345/PackageID"), QStringLiteral("x"));
        repository.setValue(QStringLiteral("Example.Runtime_14.0.0.0_x64__abcdefgh12345/PackageRootFolder"), dir.filePath(QStringLiteral("missing")));

        const QList<StoreProgram> programs = StorePrograms(repository, dir.filePath(QStringLiteral("apps")));
        QCOMPARE(programs.size(), 4);

        QCOMPARE(programs[0].name, QStringLiteral("Demo Chat"));
        QCOMPARE(programs[0].executable, QStringLiteral("DemoChat.exe"));
        QCOMPARE(programs[0].path, QDir::toNativeSeparators(recorded + QStringLiteral("/app/DemoChat.exe")));
        QCOMPARE(programs[0].package, QStringLiteral("Example.DemoChat_1.2.3.0_x64__abcdefgh12345"));
        QCOMPARE(programs[1].executable, QStringLiteral("DemoUpdater.exe"));

        // No folder recorded: looked for where packages are installed by default, and named by its family.
        QCOMPARE(programs[2].name, QStringLiteral("Example.DemoPlayer"));
        QCOMPARE(programs[2].executable, QStringLiteral("DemoPlayer.exe"));
        QCOMPARE(programs[2].path, QDir::toNativeSeparators(byDefault + QStringLiteral("/DemoPlayer.exe")));

        // Unreadable: still listed as a package, so whoever detects apps by package keeps seeing it.
        QCOMPARE(programs[3].name, QStringLiteral("Example.Runtime"));
        QVERIFY(programs[3].executable.isEmpty());
        QVERIFY(programs[3].path.isEmpty());
        QCOMPARE(programs[3].package, QStringLiteral("Example.Runtime_14.0.0.0_x64__abcdefgh12345"));
    }
};

QTEST_GUILESS_MAIN(StoreApplicationsTest)
#include "test_store_applications.moc"
