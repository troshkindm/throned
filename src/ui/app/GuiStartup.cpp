#include "include/ui/app/GuiStartup.h"

#include <QApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLocale>
#include <QLocalSocket>
#include <QMap>
#include <QTranslator>
#include <QUrl>

#include "include/control/ThronedControl.h"
#include "include/engine/app/InstanceServer.h"
#include "include/global/Configs.hpp"
#include "include/global/Logger.hpp"
#include "include/global/Notice.hpp"
#include "include/sys/HostPresence.hpp"
#include "include/ui/preview/UiPreview.h"
#include "include/ui/setting/ThemeManager.hpp"

#ifdef Q_OS_WIN
#include <WinCommander.hpp>
#include "include/sys/CoreElevation.hpp"
#include "include/sys/windows/eventHandler.h"
#include "include/sys/windows/guihelper.h"
#include "include/sys/windows/WinVersion.h"
#endif
#ifdef Q_OS_MACOS
#include <QFileOpenEvent>
#endif

namespace {
#ifdef Q_OS_MACOS
// macOS reuses the running app and delivers throne:// URLs and opened files as a QFileOpenEvent, never via argv.
class MacOpenEventFilter : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *obj, QEvent *event) override {
        if (event->type() == QEvent::FileOpen) {
            const auto openEvent = static_cast<QFileOpenEvent *>(event);
            const QString url = openEvent->url().toString();
            if (url.startsWith("throne://")) {
                Deeplink_Submit(url);
                return true;
            }
            const QString file = openEvent->file().isEmpty() ? openEvent->url().toLocalFile() : openEvent->file();
            if (!file.isEmpty()) {
                LaunchFiles_Submit({file});
                return true;
            }
        }
        return QObject::eventFilter(obj, event);
    }
};
#endif

QTranslator *guiStartupTranslator = nullptr;
QTranslator *guiStartupQtTranslator = nullptr;

// Set on a peer whose first line was a control command; such a client is not asking for the window.
constexpr auto kControlPeerProperty = "thronedControlPeer";

#ifdef Q_OS_WIN
// Flags carry over; the deeplink and files go last as absolute paths, since the working directory has moved since launch.
QStringList ElevatedRelaunchArguments(const QStringList &arguments, const QString &deeplink, const QStringList &files) {
    QStringList out;
    for (qsizetype i = 1; i < arguments.size(); i++) {
        const auto &arg = arguments.at(i);
        if (!arg.startsWith('-')) continue;
        out << arg;
        if (arg == "-appdata" && i + 1 < arguments.size() && !arguments.at(i + 1).startsWith('-')) out << arguments.at(++i);
    }
    out << QString("-wait_pid=%1").arg(QCoreApplication::applicationPid());
    if (!deeplink.isEmpty()) out << deeplink;
    return out + files;
}
#endif
} // namespace

namespace GuiStartup {
void InstallMacOpenEventFilter([[maybe_unused]] QApplication &app) {
#ifdef Q_OS_MACOS
    // Install before the event loop so launch-by-deeplink FileOpen events are caught.
    app.installEventFilter(new MacOpenEventFilter(&app));
#endif
}

void LoadEmojiFont() {
#if !defined(Q_OS_MACOS) && (QT_VERSION >= QT_VERSION_CHECK(6, 9, 0))
#ifdef Q_OS_WIN
    int fontId = QFontDatabase::addApplicationFont(WinVersion::IsBuildNumGreaterOrEqual(BuildNumber::Windows_11_22H2) ? ":/font/notoEmoji" : ":/font/Twemoji");
#else
    int fontId = QFontDatabase::addApplicationFont(":/font/notoEmoji");
#endif
    if (fontId >= 0) {
        QStringList fontFamilies = QFontDatabase::applicationFontFamilies(fontId);
        QFontDatabase::setApplicationEmojiFontFamilies(fontFamilies);
    } else {
        qDebug() << "could not load emoji font!";
    }
#endif
}

void HandleLaunchLine(QLocalSocket *socket, const QString &line) {
    if (line.startsWith('{')) {
        socket->setProperty(kControlPeerProperty, true);
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8(), &parseError);
        QJsonObject reply;
        if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
            reply = QJsonObject{{"ok", false}, {"error", QStringLiteral("invalid JSON: %1").arg(parseError.errorString())}};
        } else {
            reply = ThronedControl::Execute(doc.object());
        }
        socket->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
        socket->flush();
        return;
    }
    if (line.startsWith("throne://")) {
        Deeplink_Submit(line);
    } else if (line.startsWith("file://")) {
        LaunchFiles_Submit({QUrl(line).toLocalFile()});
    }
}

void HandleLaunchConnected(QLocalSocket *socket) {
    // Connected after the server's own handler, so the last line has been read; a client's first line can arrive after connect.
    QObject::connect(socket, &QLocalSocket::disconnected, qApp, [socket] {
        if (!socket->property(kControlPeerProperty).toBool()) MW_dialog_message(MwMessage::Raise, {});
    });
}

void SetupIconTheme() {
    QIcon::setFallbackSearchPaths(QStringList{
        ":/icon",
    });

    if (QIcon::themeName().isEmpty()) {
        QIcon::setThemeName("breeze");
    }
}

#ifdef Q_OS_WIN
bool RelaunchElevatedIfNeeded(Engine::InstanceServer &server, const QStringList &arguments, const QString &launchDeeplink,
                              const QStringList &launchFiles) {
    const auto &settings = Configs::dataManager->settingsRepo;
    // Cached here on the main thread for the callers on other threads.
    const auto elevationStatus = Sys::CoreElevation::CurrentStatus();
    if (settings->windows_set_admin && !Windows_IsInAdmin() && !settings->disable_run_admin) {
        settings->windows_set_admin = false; // so that if permission denied, we will run as user on the next run
        settings->Save();
        // The grant's one UAC prompt replaces the elevated relaunch; declined, Throne carries on unelevated. With a grant
        // already in place, the elevated session was chosen over it (it did not take effect), so the relaunch stays.
        if (Sys::CoreElevation::CanGrant() && elevationStatus != Sys::CoreElevation::Status::Granted) {
            const int code = Sys::CoreElevation::Grant();
            const QString outcome = "core elevation grant: " + Sys::CoreElevation::ResultText(code);
            if (code == Sys::CoreElevation::HelperOk || code == -1)
                LOG_INFO(outcome);
            else
                LOG_WARN(outcome);
            return false;
        }
        // Hand-offs already accepted are read into the pending buffers first; closing the server would drop them.
        const QDeadlineTimer pump(200);
        while (!pump.hasExpired()) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        // Not listening during the UAC prompt, so a new launch waits for the elevated child; a declined prompt carries on as user.
        server.close();
        const QString pendingDeeplink = Deeplink_TakePending();
        const QStringList pendingFiles = LaunchFiles_TakePending();
        if (!launchDeeplink.isEmpty() && !pendingDeeplink.isEmpty()) LOG_WARN("dropped the handed-off deeplink: " + pendingDeeplink);
        const auto elevatedArguments = ElevatedRelaunchArguments(arguments, launchDeeplink.isEmpty() ? pendingDeeplink : launchDeeplink,
                                                                 launchFiles + pendingFiles);
        if (WinCommander::runProcessElevated(QApplication::applicationFilePath(), elevatedArguments, "", 1, false) == 0) return true;
        if (!server.listen()) LOG_WARN("could not restart the instance server: " + server.errorString());
        Deeplink_Submit(pendingDeeplink);
        LaunchFiles_Submit(pendingFiles);
    }
    // An elevated session is remembered, so the next start elevates again (or grants the core in its place).
    if (const bool elevated = Windows_IsInAdmin(); settings->windows_set_admin != elevated) {
        settings->windows_set_admin = elevated;
        settings->Save();
    }
    return false;
}
#endif

void LoadTranslation(const QString &locale) {
    QT_TRANSLATE_NOOP("QPlatformTheme", "Cancel");
    QT_TRANSLATE_NOOP("QPlatformTheme", "Apply");
    QT_TRANSLATE_NOOP("QPlatformTheme", "Yes");
    QT_TRANSLATE_NOOP("QPlatformTheme", "No");
    QT_TRANSLATE_NOOP("QPlatformTheme", "OK");
    if (guiStartupTranslator != nullptr) guiStartupTranslator->deleteLater();
    if (guiStartupQtTranslator != nullptr) guiStartupQtTranslator->deleteLater();
    guiStartupTranslator = new QTranslator;
    guiStartupQtTranslator = new QTranslator;
    QLocale::setDefault(QLocale(locale));
    const QString diskPath = QCoreApplication::applicationDirPath() + "/translations/" + locale + ".qm";
    const QString qrcPath = ":/translations/" + locale + ".qm";
    bool loadOK = false;
    if (QFileInfo::exists(diskPath)) {
        loadOK = guiStartupTranslator->load(diskPath);
    }
    if (!loadOK) {
        loadOK = guiStartupTranslator->load(qrcPath);
    }
    // Only the plural forms live in en_US, but every English locale needs them: without
    // a catalogue Qt hands back the source and the counted strings read "1 day(s) left".
    if (!loadOK && locale.startsWith(QStringLiteral("en"), Qt::CaseInsensitive)) {
        loadOK = guiStartupTranslator->load(QStringLiteral(":/translations/en_US.qm"));
    }
    if (loadOK) {
        QCoreApplication::installTranslator(guiStartupTranslator);
    }
    // Qt ships its own catalogue for standard buttons; without it OK/Cancel/Close stay English.
    const QString qtLang = locale == "zh_CN" ? locale : locale.section(QChar(0x5F), 0, 0);
    if (guiStartupQtTranslator->load(":/translations/qtbase_" + qtLang + ".qm")) {
        QCoreApplication::installTranslator(guiStartupQtTranslator);
    }
}

QString TranslationLocale() {
    switch (Configs::dataManager->settingsRepo->language) {
        case 1:
            return {};
        case 2:
            return "zh_CN";
        case 3:
            return "fa_IR";
        case 4:
            return "ru_RU";
        default:
            break;
    }
    // One variant per language is shipped, so zh_SG, ru_KZ or fa_AF match by language, not by name (#2212).
    // Windows reports no script, so Chinese takes the one its territory implies; Traditional stays English.
    const QLocale system = QLocale::system();
    switch (system.language()) {
        case QLocale::Chinese:
            return QLocale(system.language(), system.script(), system.territory()).script() == QLocale::SimplifiedHanScript
                       ? "zh_CN"
                       : QString();
        case QLocale::Persian:
            return "fa_IR";
        case QLocale::Russian:
            return "ru_RU";
        default:
            return {};
    }
}

void LoadTranslator() {
    const QString translation = TranslationLocale();
    QGuiApplication::tr("QT_LAYOUT_DIRECTION");
    // English loads en_US for its plural forms; an explicit English also keeps English formats on another system.
    LoadTranslation(translation.isEmpty() ? QStringLiteral("en_US") : translation);
    // Following the system keeps its regional formats even when the shipped translation is another variant.
    if (Configs::dataManager->settingsRepo->language == 0) QLocale::setDefault(QLocale(QLocale::system().name()));
}

void ApplyAppearanceArguments(const QStringList &arguments) {
    themeManager()->LoadSkins();

    if (const int themeAt = arguments.indexOf(QStringLiteral("-theme")); themeAt >= 0 && themeAt + 1 < arguments.size()) {
        const QString requested = arguments.at(themeAt + 1);
        bool matched = false;
        for (const QString &theme: themeManager()->ThronedThemes())
            if (theme.compare(requested, Qt::CaseInsensitive) == 0 ||
                theme.compare(QStringLiteral("Throned ") + requested, Qt::CaseInsensitive) == 0) {
                Configs::dataManager->settingsRepo->theme = theme;
                matched = true;
            }
        // "System", a skin or a Qt style name goes through untouched; accepting a
        // light style here is useful for spotting hardcoded dark colours.
        if (!matched) Configs::dataManager->settingsRepo->theme = requested;
    }
    if (const int langAt = arguments.indexOf(QStringLiteral("-lang")); langAt >= 0 && langAt + 1 < arguments.size()) {
        static const QMap<QString, int> languages{{"en", 1}, {"zh", 2}, {"fa", 3}, {"ru", 4}};
        if (const int choice = languages.value(arguments.at(langAt + 1).toLower(), 0); choice > 0)
            Configs::dataManager->settingsRepo->language = choice;
    }
}

void SetupApplicationFont(QApplication &app) {
    QFont appFont = app.font();
    if (const QString pinnedPreviewFont = UiPreview::RequestedFont(app); !pinnedPreviewFont.isEmpty()) {
        appFont.setFamily(pinnedPreviewFont);
    } else if (!Configs::dataManager->settingsRepo->font.isEmpty()) {
        appFont.setFamily(Configs::dataManager->settingsRepo->font);
    }
#ifdef Q_OS_WIN
    else {
        appFont.setFamily(QStringLiteral("Segoe UI Variable Text"));
    }
#endif
    appFont.setPointSize(Configs::dataManager->settingsRepo->font_size > 0 ? Configs::dataManager->settingsRepo->font_size : 10);
    appFont.setStyleStrategy(QFont::PreferAntialias);
    appFont.setHintingPreference(QFont::PreferDefaultHinting);
    app.setFont(appFont);
}

void InstallSessionEndHooks([[maybe_unused]] QApplication &app, [[maybe_unused]] void (*onSessionEnd)(int)) {
#ifdef Q_OS_WIN
    auto eventFilter = new PowerOffTaskkillFilter(onSessionEnd);
    app.installNativeEventFilter(eventFilter);
#endif

#ifdef Q_OS_MACOS
    QObject::connect(qApp, &QGuiApplication::commitDataRequest, [onSessionEnd](QSessionManager &manager) {
        Q_UNUSED(manager);
        onSessionEnd(0);
    });
#endif
}

void WarnAboutHeadless() {
    const auto holder = Sys::HostPresence::OtherHeadless();
    if (!holder) return;
    const QString text = QCoreApplication::translate("GuiStartup",
                                                     "A background Throned (PID %1) is running on this computer (data directory: %2). "
                                                     "Tun mode is unavailable here while it runs; stop it or use thronectl.")
                             .arg(QString::number(holder->pid), QDir::toNativeSeparators(holder->dataDir));
    MW_show_log("[Warn] " + text);
    // An autostart must not leave a parentless box behind; setTun's own notice covers an actual Tun attempt.
    if (!Configs::dataManager->settingsRepo->flag_tray)
        PostNotice({NoticeLevel::Warning, QCoreApplication::translate("GuiStartup", "Throned is running in the background"), text});
}
} // namespace GuiStartup
