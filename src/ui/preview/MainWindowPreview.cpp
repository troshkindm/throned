#include "include/ui/preview/UiPreview.h"
#include "include/ui/preview/MainWindowCapture.h"
#include "include/ui/preview/GeometryReport.h"

#include <cstdio>
#include <memory>

#include <QLabel>
#include <QAbstractEventDispatcher>
#include <QApplication>
#include <QDateTime>
#include <QCursor>
#include <QEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QMutexLocker>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QScreen>
#include <QSpinBox>
#include <QStyleHints>
#include <QTableView>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QPainter>
#include <QPixmap>
#include <QToolButton>
#include <QTreeWidget>

#include "include/api/RPC.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/Lifecycle.h"
#include "include/global/Configs.hpp"
#include "include/stats/traffic/TrafficLooper.hpp"
#include "include/ui/group/dialog_edit_group.h"
#include "include/ui/mainwindow.h"
#include "include/ui/setting/ThemeManager.hpp"
#include "include/ui/setting/dialog_basic_settings.h"
#include "include/ui/setting/dialog_integration.h"
#include "include/ui/setting/DiagnosticsTab.h"
#include "include/ui/stats/RuntimeStatsWidget.h"
#include "include/ui/stats/diagnostics_window.h"
#include "include/ui/widget/FloatingJumpButton.h"
#include "include/ui/stats/dialog_site_reachability.h"
#include "include/ui/widget/GroupTabBar.h"
#include "include/ui/widget/SubscriptionPopover.hpp"
#include "include/ui/widget/UpdateStatusWidget.h"
#include "include/ui/widget/ThronedWindowChrome.h"

#ifdef Q_OS_WIN
#include <windows.h>
// Keep the Win32 printer macro out of the rest of this unity batch.
#undef SetPort
#endif

namespace UiPreview {
// The preview starts no log thread, so lines go straight into the batch the UI thread renders.
QList<QAction *> PreviewShortcutActions(MainWindow *window) {
    return window->getActionsForShortcut();
}

void FeedPreviewLog(MainWindow *window, const QStringList &lines) {
    {
        QMutexLocker locker(&window->logPendingMutex);
        if (!window->logPendingText.isEmpty()) window->logPendingText += QLatin1Char('\n');
        window->logPendingText += lines.join(QLatin1Char('\n'));
    }
    window->flush_log_batch();
}

void RunMainWindow(const QString &prefix) {
    auto *window = GetMainWindow();
    if (window == nullptr) {
        qApp->exit(2);
        return;
    }
    QSize previewSize(1180, 780);
    const QStringList arguments = QApplication::arguments();
    if (arguments.contains(QStringLiteral("-ui-preview-panel-short")))
        Configs::dataManager->settingsRepo->stats_panel_height = 150;
    if (arguments.contains(QStringLiteral("-ui-preview-update-ready"))) {
        if (auto *status = window->findChild<UpdateStatusWidget *>(QStringLiteral("updateStatus")))
            status->showReady(QStringLiteral("Throned-1.4.3-windows64.zip"));
    }
    // Documentation screenshots should not age merely because the local
    // preview binary carries a development build stamp.
    if (arguments.contains(QStringLiteral("-ui-preview-docs")))
        if (auto *version = window->findChild<QLabel *>(QStringLiteral("titleVersion"))) version->hide();
    if (const int sizeAt = arguments.indexOf(QStringLiteral("-ui-preview-size"));
        sizeAt >= 0 && sizeAt + 1 < arguments.size()) {
        const QStringList parts = arguments.at(sizeAt + 1).toLower().split(QLatin1Char('x'));
        if (parts.size() == 2) {
            bool widthOk = false;
            bool heightOk = false;
            const int width = parts.at(0).toInt(&widthOk);
            const int height = parts.at(1).toInt(&heightOk);
            if (widthOk && heightOk && width >= 480 && height >= 320)
                previewSize = QSize(width, height);
        }
    }
    window->resize(previewSize);
    if (QScreen *screen = window->screen()) QCursor::setPos(screen->geometry().bottomLeft());

    // `-ui-preview` is forced onto a temporary database in main(), so it is
    // safe to seed the real widgets here. Keep every value visibly synthetic:
    // RFC 5737 addresses, reserved example domains, and invented programs.
    const bool emptyPreview = arguments.contains(QStringLiteral("-ui-preview-empty"));
    if (auto group = Configs::dataManager->groupsRepo->CurrentGroup()) {
        group->name = QStringLiteral("Demo subscription");
        group->url = QStringLiteral("https://subscription.example/profiles");
        // Relative so the readouts stay meaningful in every render instead of drifting.
        group->info = QStringLiteral("upload=8589934592; download=25769803776; total=107374182400; expire=%1")
                          .arg(QDateTime::currentSecsSinceEpoch() + 23 * 86400);
        group->sub_last_update = 1788037200;
        group->provider.announce = arguments.contains(QStringLiteral("-ui-preview-wall-announce"))
                                       // A provider that sends its whole notice board: more than the card can show at once.
                                       ? QStringList{QStringLiteral("Tariff \"Demo Plus\": 100 GB a month, 5 devices."),
                                                     QStringLiteral("Support: https://support.example/throned"),
                                                     QString(),
                                                     QStringLiteral("Node DE-1 is under maintenance until 3 September, use another exit meanwhile."),
                                                     QStringLiteral("Rules: no torrents on the free nodes."),
                                                     QStringLiteral("New exits this month: NL-4, FI-2, JP-1."),
                                                     QStringLiteral("If a node is slow, switch the protocol in the group settings."),
                                                     QStringLiteral("Payments are accepted until the 28th of every month."),
                                                     QStringLiteral("The mobile app got its own subscription link, ask support for it."),
                                                     QStringLiteral("Speed tests against the NL nodes are limited to three a day."),
                                                     QStringLiteral("Old links stop working on 1 October."),
                                                     QStringLiteral("Last line of the notice.")}
                                             .join(QLatin1Char('\n'))
                                       : arguments.contains(QStringLiteral("-ui-preview-long-announce"))
                                             ? QStringLiteral(
                                                   // Both wrap hazards at once: a long URL Qt can break, and a run it cannot.
                                                   "Scheduled maintenance on every DE and FR node until 3 September 06:00 UTC, see "
                                                   "https://status.example/incidents/2026-09-02-maintenance ref "
                                                   "a7f3c19e4b82d05f6617ac93be24d8710fe5b3629a4c8d17")
                                             : QStringLiteral(
                                                   "Maintenance on the DE nodes until 3 September, use the NL exits meanwhile.");
        group->provider.supportUrl = QStringLiteral("https://support.example/throned");
        group->provider.webPageUrl = QStringLiteral("https://subscription.example");
        group->provider.updateIntervalMinutes = 360;
        group->provider.intervalFromProvider = true;
        Configs::dataManager->groupsRepo->Save(group);

        const struct {
            const char *type;
            const char *address;
            int port;
            const char *name;
            const char *country;
            int latency;
            const char *downSpeed;
            const char *upSpeed;
            long long up;
            long long down;
        } profileSamples[] = {
            {"vless", "192.0.2.10", 443, "Demo West", "DE", 42, "148 Mbps", "36 Mbps", 7340032, 94371840},
            {"trojan", "198.51.100.24", 8443, "Demo North", "FI", 57, "96 Mbps", "28 Mbps", 4194304, 68157440},
            {"hysteria", "203.0.113.42", 443, "Demo East", "JP", 83, "74 Mbps", "19 Mbps", 2097152, 39845888},
            {"shadowsocks", "192.0.2.71", 2087, "Demo Backup", "NL", 109, "51 Mbps", "14 Mbps", 1048576, 18874368},
        };
        if (!emptyPreview) {
            int profileIndex = 0;
            for (const auto &sample: profileSamples) {
                auto profile = Configs::ProfilesRepo::NewProfile(QString::fromLatin1(sample.type));
                if (!profile || !profile->outbound) continue;
                profile->outbound->SetAddress(QString::fromLatin1(sample.address));
                profile->outbound->server_port = sample.port;
                profile->outbound->name = QString::fromLatin1(sample.name);
                profile->test_country = QString::fromLatin1(sample.country);
                profile->SetLatency(sample.latency);
                profile->dl_speed = QString::fromLatin1(sample.downSpeed);
                profile->ul_speed = QString::fromLatin1(sample.upSpeed);
                profile->ip_out = QString::fromLatin1(sample.address);
                profile->traffic_uplink = sample.up;
                profile->traffic_downlink = sample.down;
                // One starred row, so the favourites view and the row mark are visible.
                profile->favorite = QString::fromLatin1(sample.name) == QStringLiteral("Demo East");
                Configs::dataManager->profilesRepo->AddProfile(profile, group->id);
                if (profileIndex++ == 1) {
                    // No engine runs in a preview, so the hooks alone mark this row as the running one.
                    const int running = profile->id;
                    Engine::Lifecycle::SetStateHooks({.resumeTarget = [running] { return running; },
                                                      .runningId = [running] { return running; }});
                }
            }
        }

        // Enough groups to overflow the strip at any supported window width.
        if (arguments.contains(QStringLiteral("-ui-preview-many-groups"))) {
            static const char *const groupNames[] = {
                "Frankfurt",
                "Amsterdam",
                "Helsinki",
                "Stockholm",
                "Warsaw",
                "Prague",
                "Vienna",
                "Zurich",
                "Milan",
                "Madrid",
                "Lisbon",
                "Dublin",
                "London",
                "Reykjavik",
                "Toronto",
                "Chicago",
                "Dallas",
                "Seattle",
                "Tokyo",
                "Osaka",
                "Singapore",
                "Sydney",
                "Auckland",
                "Cape Town",
            };
            for (const char *const name: groupNames) {
                auto extra = Configs::GroupsRepo::NewGroup();
                if (!extra) continue;
                extra->name = QString::fromLatin1(name);
                if (!Configs::dataManager->groupsRepo->AddGroup(extra)) continue;
            }
        }
        window->refresh_groups();
        window->refresh_proxy_list({}, true);
        if (!emptyPreview) {
            if (auto *profiles = window->findChild<QTableView *>(QStringLiteral("profilesTableView"))) {
                profiles->selectRow(arguments.contains(QStringLiteral("-ui-preview-running-unselected")) ? 0 : 1);
            }
        }
    }

    QList<Stats::ConnectionMetadata> connections;
    const struct {
        const char *dest;
        const char *domain;
        const char *process;
        const char *processPath;
        const char *outbound;
        const char *network;
        const char *protocol;
        long long up;
        long long down;
    } samples[] = {
        {"203.0.113.10:443", "assistant.example", "DemoChat.exe", "C:\\DemoApps\\DemoChat\\DemoChat.exe",
         "proxy", "tcp", "tls", 18422, 918233},
        {"198.51.100.24:443", "accounts.example.net", "ExampleBrowser.exe", "C:\\Program Files\\Example Browser\\ExampleBrowser.exe",
         "proxy", "tcp", "tls", 4211, 88231},
        {"192.0.2.53:53", "resolver.example", "SystemDemo.exe", "C:\\DemoApps\\SystemDemo.exe",
         "direct", "udp", "dns", 128, 344},
        {"198.51.100.7:443", "code.example.org", "EditorDemo.exe", "C:\\Program Files\\Example Editor\\EditorDemo.exe",
         "direct", "tcp", "tls", 9120, 240113},
        {"203.0.113.88:443", "sync.example.com", "SyncDemo.exe",
         "C:\\DemoApps\\SyncDemo\\SyncDemo.exe", "direct", "tcp", "tls", 2211, 51002},
        {"192.0.2.190:1900", "discovery.example", "OverlayDemo.exe",
         "C:\\DemoApps\\OverlayDemo\\OverlayDemo.exe",
         "direct", "udp", "", 640, 0},
    };
    int index = 0;
    for (const auto &sample: samples) {
        Stats::ConnectionMetadata conn;
        conn.id = QString::number(++index);
        conn.dest = QString::fromLatin1(sample.dest);
        conn.domain = QString::fromLatin1(sample.domain);
        conn.process = QString::fromLatin1(sample.process);
        conn.processPath = QString::fromLatin1(sample.processPath);
        conn.outbound = QString::fromLatin1(sample.outbound);
        conn.outboundName = conn.outbound;
        conn.network = QString::fromLatin1(sample.network);
        conn.protocol = QString::fromLatin1(sample.protocol);
        conn.upload = sample.up;
        conn.download = sample.down;
        conn.uploadSpeed = sample.up / 8;
        conn.downloadSpeed = sample.down / 8;
        connections.append(conn);
    }
    window->UpdateConnectionList(connections);

    if (auto *log = window->findChild<QTextBrowser *>(QStringLiteral("masterLogBrowser"))) {
        log->setPlainText(QStringLiteral(
            "[INF] [2be4] [ui] sing-box: v1.13.20\n"
            "[INF] [2be4] [ui] Xray-core: 26.7.28\n"
            "[INF] [2be4] [ui] Core has successfully connected to Throned\n"
            "[INF] [48809] dns: exchanged A sync.example in 28 ms\n"
            "[INF] [48809] inbound/tun[tun-in]: connection from 192.0.2.190:1900\n"
            "[WRN] [48809] outbound/direct: connection to 198.51.100.7:443 timed out"));
    }

    auto proxy = std::make_shared<Stats::TrafficLooperEntry>();
    proxy->uplink_rate = 84213;
    proxy->downlink_rate = 1348221;
    auto direct = std::make_shared<Stats::TrafficLooperEntry>();
    direct->uplink_rate = 912;
    direct->downlink_rate = 4410;
    window->refresh_status(Stats::DisplaySpeed(proxy) + QChar(0x001F) + Stats::DisplaySpeed(direct));
    window->refresh_status();

#ifdef Q_OS_WIN
    if (arguments.contains(QStringLiteral("-ui-preview-mica-activation"))) {
        QTimer::singleShot(350, window, [window] {
            if (themeManager()->Skin() == nullptr || themeManager()->Skin()->id != QStringLiteral("mica-windows-11")) {
                qApp->exit(77);
                return;
            }
            QWidget dialog(window, Qt::Dialog);
            ThronedChrome::install(&dialog);
            dialog.show();
            const auto foreground = GetForegroundWindow();
            const auto focus = GetFocus();
            const auto dispatch = [](QWidget *target, UINT message, WPARAM active, bool expected) {
                MSG msg{};
                msg.hwnd = reinterpret_cast<HWND>(target->winId());
                msg.message = message;
                msg.wParam = active;
                qintptr result = 0;
                const bool handled = QAbstractEventDispatcher::instance()->filterNativeEvent(
                    QByteArrayLiteral("windows_generic_MSG"), &msg, &result);
                return handled == expected && (!expected || result == TRUE);
            };
            bool passed = dispatch(window, WM_NCACTIVATE, FALSE, true) &&
                          dispatch(&dialog, WM_NCACTIVATE, FALSE, true) &&
                          dispatch(window, WM_NCACTIVATE, TRUE, false) &&
                          dispatch(window, WM_ACTIVATE, WA_INACTIVE, false) &&
                          GetForegroundWindow() == foreground && GetFocus() == focus;
            themeManager()->ApplyTheme(QStringLiteral("Throned Midnight"), true);
            passed = passed && !window->property("active-mica").toBool() &&
                     !dialog.property("active-mica").toBool() &&
                     dispatch(window, WM_NCACTIVATE, FALSE, false);
            themeManager()->ApplyTheme(QStringLiteral("Mica (Windows 11)"), true);
            passed = passed && window->property("active-mica").toBool() &&
                     dialog.property("active-mica").toBool() &&
                     dispatch(window, WM_NCACTIVATE, FALSE, true) &&
                     dispatch(&dialog, WM_NCACTIVATE, FALSE, true);
            if (!passed) {
                fprintf(stderr, "Mica activation policy failed for focus, dialog or theme switching\n");
                fflush(stderr);
            }
            qApp->exit(passed ? 0 : 2);
        });
        return;
    }
#endif

    if (arguments.contains(QStringLiteral("-ui-preview-theme-cycle"))) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (themeManager()->Skin() == nullptr || themeManager()->Skin()->id != QStringLiteral("mica-windows-11")) {
            QTimer::singleShot(0, qApp, [] { qApp->exit(77); });
            return;
        }
        const auto schemes = std::make_shared<QList<Qt::ColorScheme>>(
            QList<Qt::ColorScheme>{Qt::ColorScheme::Dark, Qt::ColorScheme::Light, Qt::ColorScheme::Dark});
        const auto followed = [window](Qt::ColorScheme scheme) {
            const bool dark = scheme == Qt::ColorScheme::Dark;
            const auto colors = themeManager()->Colors();
            return colors.dark == dark &&
                   (qApp->palette().color(QPalette::WindowText).lightness() > 128) == dark &&
                   (qApp->palette().color(QPalette::Window).lightness() < 128) == dark &&
                   !window->styleSheet().contains(QStringLiteral("%MATERIAL_"));
        };
        // The reload is queued and repolishes every widget, so wait for it: a fixed delay raced CI.
        struct Cycle {
            int index = 0;
            int waited = 0;
            bool applied = false;
        };
        const auto cycle = std::make_shared<Cycle>();
        auto *poll = new QTimer(window);
        poll->setInterval(50);
        QObject::connect(poll, &QTimer::timeout, window, [window, poll, cycle, schemes, followed] {
            const auto scheme = schemes->at(cycle->index);
            if (!cycle->applied) {
                qApp->styleHints()->setColorScheme(scheme);
                cycle->applied = true;
                cycle->waited = 0;
                return;
            }
            if (followed(scheme)) {
                if (++cycle->index == schemes->size()) {
                    poll->stop();
                    qApp->exit(0);
                    return;
                }
                cycle->applied = false;
                return;
            }
            cycle->waited += poll->interval();
            if (cycle->waited < 3000) return;
            poll->stop();
            const auto *skin = themeManager()->Skin();
            // WIN32_EXECUTABLE has no console, so Qt's handler would file this with the debugger.
            fprintf(stderr,
                    "Mica palette did not follow color scheme %s: skin=%s dark=%d windowText=%s window=%s unresolved=%d\n",
                    scheme == Qt::ColorScheme::Dark ? "Dark" : "Light",
                    qPrintable(skin != nullptr ? skin->id : QStringLiteral("none")),
                    themeManager()->Colors().dark,
                    qPrintable(qApp->palette().color(QPalette::WindowText).name()),
                    qPrintable(qApp->palette().color(QPalette::Window).name()),
                    window->styleSheet().contains(QStringLiteral("%MATERIAL_")));
            fflush(stderr);
            qApp->exit(2);
        });
        poll->start();
        return;
#else
        // QStyleHints::setColorScheme arrived in Qt 6.8; the system-Qt Linux builds are older.
        QTimer::singleShot(0, qApp, [] { qApp->exit(77); });
        return;
#endif
    }

    // Native materials need a live compositor; leave the isolated preview open for manual inspection.
    if (arguments.contains(QStringLiteral("-ui-preview-backdrop")) &&
        !arguments.contains(QStringLiteral("-ui-preview-diagnostics"))) return;

    // refresh_proxy_list() completes its model reset on the UI queue. Wait
    // for that reset before treating rowCount as the search baseline.
    QTimer::singleShot(350, window, [window, prefix, arguments, emptyPreview] {
        if (arguments.contains(QStringLiteral("-ui-preview-test-progress"))) {
            VerifyTestProgress(window, prefix);
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-compact-ux"))) {
            VerifyCompactUx(window, prefix);
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-simple"))) {
            if (arguments.contains(QStringLiteral("-ui-preview-simple-light"))) {
                themeManager()->system_palette = QPalette(QColor(QStringLiteral("#efefef")));
                qApp->setPalette(themeManager()->system_palette);
                themeManager()->ApplyTheme(QStringLiteral("System"), true);
            }
            VerifySimpleMode(window, prefix);
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-narrow-check"))) {
            VerifyNarrowLayout(window, prefix);
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-protocols"))) {
            CaptureProtocolEditors(window, prefix);
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-graph"))) {
            auto *page = window->findChild<QWidget *>(QStringLiteral("graph_tab"));
            for (auto *tabs: window->findChildren<QTabWidget *>()) {
                if (tabs->indexOf(page) < 0) continue;
                window->setStatsPanelOpen(true, false);
                CaptureGraphPreview(window, tabs, prefix);
                return;
            }
            qApp->exit(2);
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-runtime-stats"))) {
            if (arguments.contains(QStringLiteral("-ui-preview-runtime-light"))) {
                themeManager()->system_palette = QPalette(QColor(QStringLiteral("#efefef")));
                qApp->setPalette(themeManager()->system_palette);
                themeManager()->ApplyTheme(QStringLiteral("System"), true);
            }
            auto *runtime = window->findChild<RuntimeStatsWidget *>(QStringLiteral("RuntimeStatsWidget"));
            auto *runtimePage = window->findChild<QWidget *>(QStringLiteral("runtime_tab"));
            QTabWidget *statsTabs = nullptr;
            for (auto *tabs: window->findChildren<QTabWidget *>()) {
                if (tabs->indexOf(runtimePage) >= 0) {
                    statsTabs = tabs;
                    break;
                }
            }
            if (runtime == nullptr || statsTabs == nullptr) {
                qWarning() << "The runtime stats preview is missing its tab or widget";
                qApp->exit(2);
                return;
            }
            window->setStatsPanelOpen(true, false);
            statsTabs->setCurrentWidget(runtimePage);
            runtime->applyPreviewState();
            QTimer::singleShot(350, window, [window, prefix, runtime, arguments] {
                QScrollArea *area = nullptr;
                for (auto *candidate: window->findChildren<QScrollArea *>())
                    if (candidate->widget() == runtime) area = candidate;
                const bool shortPanel = arguments.contains(QStringLiteral("-ui-preview-panel-short"));
                if (area == nullptr || area->horizontalScrollBar()->maximum() != 0 ||
                    (area->verticalScrollBar()->maximum() > 0) != shortPanel) {
                    qWarning() << "Runtime overview does not fit the activity panel";
                    qApp->exit(2);
                    return;
                }
                window->grab().save(prefix + QStringLiteral("-runtime-stats.png"), "PNG");
                SaveGeometryReport(window, prefix + QStringLiteral("-runtime-stats.png"));
                if (shortPanel) {
                    area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
                    window->grab().save(prefix + QStringLiteral("-runtime-bottom.png"), "PNG");
                    qApp->exit(0);
                    return;
                }
                if (arguments.contains(QStringLiteral("-ui-preview-runtime-endpoints"))) {
                    auto *toggle = runtime->findChild<QToolButton *>(QStringLiteral("runtimeEndpoints"));
                    auto *endpoints = runtime->findChild<QWidget *>(QStringLiteral("groupEndpoints"));
                    if (toggle == nullptr || !toggle->isVisible() || endpoints == nullptr || endpoints->isVisible()) {
                        qApp->exit(2);
                        return;
                    }
                    toggle->click();
                    QTimer::singleShot(150, window, [window, prefix, area, endpoints] {
                        if (!endpoints->isVisible()) {
                            qApp->exit(2);
                            return;
                        }
                        area->ensureWidgetVisible(endpoints);
                        window->grab().save(prefix + QStringLiteral("-runtime-endpoints.png"), "PNG");
                        qApp->exit(0);
                    });
                    return;
                }
                qApp->exit(0);
            });
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-hotkeys"))) {
            auto *dialog = new DialogIntegration(window, PreviewShortcutActions(window));
            dialog->show();
            QTimer::singleShot(400, window, [dialog, prefix] {
                const bool ok = dialog->grab().save(prefix + QStringLiteral("-hotkeys.png"), "PNG");
                dialog->close();
                qApp->exit(ok ? 0 : 2);
            });
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-log-held"))) {
            auto *stats = window->findChild<QTabWidget *>(QStringLiteral("logsCard"));
            auto *logs = window->findChild<QWidget *>(QStringLiteral("Logs"));
            auto *browser = window->findChild<QTextBrowser *>(QStringLiteral("masterLogBrowser"));
            if (stats == nullptr || logs == nullptr || browser == nullptr) {
                qWarning() << "The log page is missing in the log preview";
                qApp->exit(2);
                return;
            }
            window->setStatsPanelOpen(true, false);
            stats->setCurrentWidget(logs);
            QStringList history;
            for (int i = 0; i < 80; ++i) history << QStringLiteral("[Connection] inbound/mixed-in connection to cdn%1.example.com:443 via proxy").arg(i);
            FeedPreviewLog(window, history);
            QTimer::singleShot(1200, window, [window, browser, prefix] {
                browser->verticalScrollBar()->setValue(0);
                QStringList held;
                for (int i = 0; i < 12; ++i) held << QStringLiteral("[DNS] lookup api%1.example.net via remote").arg(i);
                FeedPreviewLog(window, held);
                QTimer::singleShot(900, window, [window, prefix] {
                    auto *jump = window->findChild<FloatingJumpButton *>();
                    if (jump == nullptr || !jump->isVisible()) {
                        qWarning() << "The jump-to-latest button did not appear while the log was scrolled up";
                        qApp->exit(2);
                        return;
                    }
                    window->grab().save(prefix + QStringLiteral("-log-held.png"), "PNG");
                    qApp->exit(0);
                });
            });
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-quick-add"))) {
            CaptureQuickAdd(window, prefix, emptyPreview);
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-selection"))) {
            auto *table = window->findChild<QTableView *>(QStringLiteral("profilesTableView"));
            if (table == nullptr || table->model() == nullptr || table->model()->rowCount() == 0) {
                qWarning() << "The profile table is missing or empty in the selection preview";
                qApp->exit(2);
                return;
            }
            table->selectRow(0);
            window->grab().save(prefix + QStringLiteral("-selected.png"), "PNG");

            // Clicking past the last row is the ordinary way out of a selection, and
            // the group must not hand it back on the next rebuild.
            const QRect last = table->visualRect(table->model()->index(table->model()->rowCount() - 1, 0));
            const QPoint empty(last.center().x(), last.bottom() + 40);
            if (!table->viewport()->rect().contains(empty) || table->indexAt(empty).isValid()) {
                qWarning() << "No empty area under the rows to click in the preview";
                qApp->exit(2);
                return;
            }
            QMouseEvent press(QEvent::MouseButtonPress, empty, table->viewport()->mapToGlobal(empty),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(table->viewport(), &press);
            QMouseEvent release(QEvent::MouseButtonRelease, empty, table->viewport()->mapToGlobal(empty),
                                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(table->viewport(), &release);
            if (table->selectionModel()->hasSelection()) {
                qWarning() << "Clicking the empty area left the selection in place";
                qApp->exit(2);
                return;
            }
            window->refresh_proxy_list({}, true);
            if (table->selectionModel()->hasSelection()) {
                qWarning() << "A refresh handed the dismissed selection back";
                qApp->exit(2);
                return;
            }
            window->grab().save(prefix + QStringLiteral("-cleared.png"), "PNG");
            qApp->exit(0);
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-settings"))) {
            // The redesign moves Designer controls into code-built cards and then deletes
            // the page they came from, so a control nobody placed is destroyed with it.
            // Surviving the constructor is therefore the assertion that it was placed.
            auto *dialog = new DialogBasicSettings(window);
            dialog->show();
            QTimer::singleShot(300, window, [dialog, prefix] {
                // Install/Uninstall are excluded on purpose: this dialog restyles reparented
                // Designer buttons by overwriting their object name, so they no longer
                // answer to it. Their row is proven by url_scheme_status beside them.
                for (const auto &name: {"url_scheme_auto_register", "url_scheme_status",
                                        "file_assoc_auto_register", "file_assoc_status",
                                        "siteTargetsEdit", "siteTimeoutSpin"}) {
                    auto *control = dialog->findChild<QWidget *>(QString::fromLatin1(name));
                    if (control == nullptr || control->parentWidget() == nullptr) {
                        qWarning() << "Settings control is missing or unplaced:" << name;
                        qApp->exit(2);
                        return;
                    }
                }
                // Scrolled to the controls under test rather than to the top of the page.
                if (auto *edit = dialog->findChild<QWidget *>(QStringLiteral("siteTargetsEdit"))) {
                    for (auto *area: dialog->findChildren<QScrollArea *>()) {
                        if (area->isAncestorOf(edit)) area->ensureWidgetVisible(edit, 0, 40);
                    }
                }
                QTimer::singleShot(150, dialog, [dialog, prefix] {
                    dialog->grab().save(prefix + QStringLiteral("-settings.png"), "PNG");
                    SaveGeometryReport(dialog, prefix + QStringLiteral("-settings.png"));
                    // Diagnostics is the last nav entry and the only page built outside this dialog.
                    const auto nav = dialog->findChildren<QPushButton *>(QStringLiteral("settingsNav"));
                    if (nav.isEmpty()) {
                        qWarning() << "Settings navigation is missing";
                        qApp->exit(2);
                        return;
                    }
                    // Security carries the url-scheme and file-association rows; diagnostics is the last entry.
                    nav.at(nav.size() - 2)->click();
                    QTimer::singleShot(200, dialog, [dialog, prefix, nav] {
                        dialog->grab().save(prefix + QStringLiteral("-settings-security.png"), "PNG");
                        nav.last()->click();
                        QTimer::singleShot(200, dialog, [dialog, prefix] {
                            dialog->grab().save(prefix + QStringLiteral("-settings-diagnostics.png"), "PNG");
                            SaveGeometryReport(dialog, prefix + QStringLiteral("-settings-diagnostics.png"));
                            if (dialog->findChild<DiagnosticsTab *>() == nullptr) {
                                qWarning() << "The diagnostics settings page is missing";
                                qApp->exit(2);
                                return;
                            }
                            dialog->close();
                            qApp->exit(0);
                        });
                    });
                });
            });
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-diagnostics"))) {
            window->grab().save(prefix + QStringLiteral("-diagnostics-entry.png"), "PNG");
            auto *dialog = new DiagnosticsWindow(window);
            if (arguments.contains(QStringLiteral("-ui-preview-diagnostics-light"))) {
                // Exercise live restyling with a deterministic light system palette,
                // even when the Windows desktop itself uses dark mode.
                themeManager()->system_palette = QPalette(QColor(QStringLiteral("#efefef")));
                qApp->setPalette(themeManager()->system_palette);
                themeManager()->ApplyTheme(QStringLiteral("System"), true);
            }
            dialog->setWindowTitle(QStringLiteral("Throned · Diagnostics preview"));
            // These are the widgets the preview drives; a missing one is a real
            // regression, so it exits 2 instead of dereferencing a null child.
            auto *previewAddress = dialog->findChild<QLineEdit *>(QStringLiteral("diagnosticAddress"));
            auto *previewConnections = dialog->findChild<QTreeWidget *>(QStringLiteral("diagnosticConnections"));

            if (previewAddress == nullptr || previewConnections == nullptr) {
                qWarning() << "Diagnostics preview is missing a widget it drives";
                qApp->exit(2);
                return;
            }
            // Same production widgets, isolated synthetic data. No RPC is connected.
            DiagnosticsWindow::LocalState state;
            state.coreRunning = true;
            state.coreVersion = QStringLiteral("sing-box 1.13.20");
            state.coreUptimeMs = 12 * 60 * 1000;
            state.profileName = QStringLiteral("Demo North");
            state.profileType = QStringLiteral("Trojan");
            state.profileLatencyMs = 57;
            state.tun = true;
            state.environmentReport = QStringLiteral("Throned 1.3.8\nOS: Windows 11 (x86_64)\nTun: on | System proxy: off");
            dialog->applyLocalState(state);
            libcore::HealthResponse health;
            health.outbound_tag = "demo-proxy";
            health.outbounds = {"demo-proxy", "demo-eu", "demo-backup", "direct"};
            health.external_ip = "198.51.100.24";
            health.external_country = "FI";
            health.clock_known = true;
            health.clock_skew_ms = 0;
            health.udp_checked = true;
            health.udp_ok = false;
            health.udp_error = "i/o timeout";
            health.dns_domain = "example.org";
            health.dns_compared = true;
            health.dns_agrees = false;
            health.dns_core = {"172.64.155.209"};
            health.dns_system = {"104.18.32.47"};
            dialog->applyHealth(health);
            dialog->show();
            if (arguments.contains(QStringLiteral("-ui-preview-backdrop"))) return;
            QTimer::singleShot(200, window, [dialog, prefix, previewAddress, previewConnections] {
                dialog->grab().save(prefix + QStringLiteral("-diagnostics-overview.png"), "PNG");
                previewAddress->setText(QStringLiteral("https://example.org"));
                dialog->showAddress(QStringLiteral("https://example.org"));
                libcore::PreviewRouteResponse route;
                route.outbound_tag = "demo-proxy";
                route.matched_rule = "domain_suffix=example.org => route(demo-proxy)";
                route.action = "route";
                dialog->applyRoutePreview(route);
                libcore::DiagnoseSiteResponse result;
                result.outbound_tag = "demo-proxy";
                result.connect_ms = 86;
                result.tls_ms = 115;
                result.http_ms = 68;
                result.status = 403;
                result.tls_version = "TLS 1.3";
                result.tls_alpn = "http/1.1";
                result.tls_issuer = "Demo Root CA";
                result.tls_expires_unix = 1798761600;
                result.dns_ms = 7;
                result.dns_compared = true;
                result.dns_agrees = false;
                result.dns_core = {"172.64.155.209"};
                result.dns_system = {"104.18.32.47"};
                dialog->applySiteResult(result);
                dialog->grab().save(prefix + QStringLiteral("-diagnostics-site.png"), "PNG");
                dialog->showApplication();
                // Twelve sockets over three destinations: the point of the list is that
                // it collapses them and floats the flow that never answered to the top.
                libcore::QueryConnectionsResp snapshot;
                for (int i = 0; i < 12; ++i) {
                    const int kind = i % 3;
                    libcore::ConnectionMetaData c;
                    c.id = std::to_string(i);
                    c.process = "DemoChat.exe";
                    c.process_path = "C:/Demo/DemoChat.exe";
                    c.domain = kind == 2 ? "" : kind == 1 ? "cdn.example.org"
                                                          : "gateway.example.org";
                    c.dest = kind == 2 ? "203.0.113.24:50005" : kind == 1 ? "203.0.113.60:443"
                                                                          : "203.0.113.10:443";
                    c.network = kind == 2 ? "udp" : "tcp";
                    c.outbound = kind == 2 ? "direct" : "demo-proxy";
                    // A real geosite rule, not a one-liner: the detail card has to
                    // hold the routes people actually write.
                    c.rule = kind == 2 ? "network=udp => route(direct)"
                                       : "domain=[*.demo.example gateway.example.org cdn.example.org] "
                                         "domain_suffix=[example.org example.net example.com] "
                                         "rule_set=[geosite-demo geosite-demo-chat geosite-demo-cdn geoip-demo geosite-demo-media "
                                         "geosite-demo-updates geosite-demo-auth] => route(demo-proxy)";
                    c.upload = 8192;
                    c.download = kind == 2 ? 0 : 47104;
                    c.source = "127.0.0.1:5510";
                    snapshot.active.push_back(c);
                }
                // A LAN client sharing the connection: the core reports no owning
                // program for it, which is ordinary and must still be listed.
                for (int i = 0; i < 2; ++i) {
                    libcore::ConnectionMetaData c;
                    c.id = std::to_string(100 + i);
                    c.domain = "updates.example.net";
                    c.dest = "203.0.113.80:443";
                    c.network = "tcp";
                    c.outbound = "demo-proxy";
                    c.source = "192.168.1.42:5510";
                    c.upload = 2048;
                    c.download = 9216;
                    snapshot.active.push_back(c);
                }
                dialog->applyConnections(snapshot);
                if (previewConnections->topLevelItemCount() < 3) {
                    qWarning() << "Diagnostics preview did not list the synthetic connections";
                    qApp->exit(2);
                    return;
                }
                // Row 0 is whatever the window ranked most suspicious, which is the case worth showing.
                previewConnections->setCurrentItem(previewConnections->topLevelItem(0));

                QTimer::singleShot(200, dialog, [dialog, prefix, previewConnections] {
                    dialog->grab().save(prefix + QStringLiteral("-diagnostics-app.png"), "PNG");
                    // The row carrying the geosite rule, which is what the detail card
                    // has to condense rather than print in full. The replaced fact
                    // labels leave the card only once deleteLater runs, so the capture
                    // drains those first instead of photographing both sets at once.
                    previewConnections->setCurrentItem(previewConnections->topLevelItem(1));
                    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                    if (auto *detail = dialog->findChild<QScrollArea *>(QStringLiteral("diagnosticDetailScroll"))) {
                        detail->widget()->adjustSize();
                        detail->verticalScrollBar()->setValue(detail->verticalScrollBar()->maximum());
                    }
                    dialog->grab().save(prefix + QStringLiteral("-diagnostics-app-rule.png"), "PNG");
                    auto *reportRail = dialog->findChildren<QPushButton *>(QStringLiteral("diagnosticRail")).value(4);
                    if (reportRail == nullptr) {
                        qWarning() << "Diagnostics preview lost the report section";
                        qApp->exit(2);
                        return;
                    }
                    auto *statsRail = dialog->findChildren<QPushButton *>(QStringLiteral("diagnosticRail")).value(3);
                    if (statsRail == nullptr) {
                        qWarning() << "Diagnostics preview lost the statistics section";
                        qApp->exit(2);
                        return;
                    }
                    // Synthetic week of traffic: the shape of the screen, not the probe.
                    DiagnosticsWindow::Usage usage;
                    usage.bucketSecs = 86400;
                    usage.daysStored = 7;
                    usage.databaseBytes = 4404019;
                    // Paths as long as the ones a store-installed program really has:
                    // the row has to survive them without pushing the bar and the
                    // share off its own card.
                    // Four shapes the split has to render: mostly proxied, split down
                    // the middle, entirely proxied, and entirely around the tunnel.
                    usage.apps = {
                        {QStringLiteral("chrome.exe"), QStringLiteral("C:/Program Files/Google/Chrome/Application/chrome.exe"), 720LL << 20, 18400LL << 20, 90LL << 20, 3100LL << 20},
                        {QStringLiteral("steam.exe"), QStringLiteral("C:/Program Files (x86)/Steam/steamapps/common/Steamworks Shared/steam.exe"), 190LL << 20, 11200LL << 20, 150LL << 20, 9800LL << 20},
                        {QStringLiteral("Telegram.exe"), QStringLiteral("C:/Users/demo/AppData/Roaming/Telegram Desktop/tdata/user_data/Telegram.exe"), 640LL << 20, 7900LL << 20, 0, 0},
                        {QStringLiteral("DemoChat.exe"), QStringLiteral("C:/Program Files/WindowsApps/DemoChat_1.46388.4.0_x64__pzs8sxrjxfjjc/app/DemoChat.exe"), 210LL << 20, 4100LL << 20, 210LL << 20, 4100LL << 20},
                    };
                    usage.servers = {
                        {QStringLiteral("Demo North"), QStringLiteral("Demo subscription"), 1200LL << 20, 33000LL << 20, 0, 0},
                        {QStringLiteral("Direct"), {}, 560LL << 20, 8600LL << 20, 560LL << 20, 8600LL << 20},
                    };
                    const auto today = QDateTime::currentSecsSinceEpoch() / 86400 * 86400;
                    const qint64 shape[] = {5600, 7400, 3800, 8800, 4600, 6400, 3000};
                    for (int day = 0; day < 7; ++day)
                        usage.series.append({today - (6 - day) * 86400, shape[day] << 17, shape[day] << 20,
                                             (shape[day] << 17) / 5, (shape[day] << 20) / 4,
                                             QDateTime::fromSecsSinceEpoch(today - (6 - day) * 86400).toString(QStringLiteral("dd.MM"))});
                    // Deliberately a different shape from the app series: the servers
                    // tab used to draw the app aggregation under its own totals, and
                    // only two distinguishable curves show that it no longer does.
                    const qint64 serverShape[] = {8200, 3100, 6900, 4200, 7600, 2800, 5400};
                    for (int day = 0; day < 7; ++day)
                        usage.serverSeries.append({today - (6 - day) * 86400, serverShape[day] << 17, serverShape[day] << 20,
                                                   (serverShape[day] << 17) / 3, (serverShape[day] << 20) / 3,
                                                   QDateTime::fromSecsSinceEpoch(today - (6 - day) * 86400).toString(QStringLiteral("dd.MM"))});
                    dialog->applyUsage(usage);
                    statsRail->click();
                    dialog->applyUsage(usage);
                    QTimer::singleShot(120, dialog, [dialog, prefix, reportRail] {
                        dialog->grab().save(prefix + QStringLiteral("-diagnostics-stats.png"), "PNG");
                        // The same page with the tunnel bypass filtered out, which is
                        // the state the split bar exists to explain.
                        if (auto *proxyOnly = dialog->findChild<QPushButton *>(QStringLiteral("diagnosticUsageProxyOnly"))) {
                            // Every posted event, not just the deletions: rebuilt rows
                            // are only shown once their ChildAdded and layout requests
                            // are delivered, and a grab before that photographs a hole.
                            // Two passes, and both are needed: the generic queue never
                            // carries DeferredDelete, so the replaced rows only leave
                            // on the typed pass while the new ones are only shown on
                            // the generic one. Skipping either photographs both sets.
                            const auto settle = [] {
                                QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                                QCoreApplication::sendPostedEvents();
                            };
                            proxyOnly->setChecked(true);
                            settle();
                            dialog->grab().save(prefix + QStringLiteral("-diagnostics-stats-proxyonly.png"), "PNG");
                            proxyOnly->setChecked(false);
                            settle();
                            // The servers tab, whose chart and totals now describe the
                            // same aggregation.
                            if (auto *serversTab = dialog->findChildren<QPushButton *>(
                                                             QStringLiteral("diagnosticUsageTab"))
                                                       .value(1)) {
                                serversTab->click();
                                settle();
                                dialog->grab().save(prefix + QStringLiteral("-diagnostics-stats-servers.png"), "PNG");
                                dialog->findChildren<QPushButton *>(QStringLiteral("diagnosticUsageTab")).value(0)->click();
                                settle();
                            }
                        }
                        // The smallest window the dialog allows, once per section. This
                        // is where a page that cannot scroll stops dropping what does
                        // not fit and starts stacking it instead, and only a render of
                        // every section shows which one has stopped coping.
                        dialog->resize(dialog->minimumSize());
                        QTimer::singleShot(120, dialog, [dialog, prefix, reportRail] {
                            for (int section = 0; section < 5; ++section) {
                                dialog->findChildren<QPushButton *>(QStringLiteral("diagnosticRail")).value(section)->click();
                                QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                                dialog->grab().save(prefix + QStringLiteral("-diagnostics-short-%1.png").arg(section), "PNG");
                            }
                            dialog->resize(940, 800);
                            reportRail->click();
                            QTimer::singleShot(120, dialog, [dialog, prefix] {
                                dialog->grab().save(prefix + QStringLiteral("-diagnostics-report.png"), "PNG");
                                dialog->close();
                                qApp->exit(0);
                            });
                        });
                    });
                });
            });
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-sites"))) {
            // No core runs in preview, so the verdicts are synthetic: this proves the
            // grid, the colours and the three states, not the probe.
            auto *dialog = new SiteReachabilityDialog(window);
            const auto ids = Configs::dataManager->groupsRepo->CurrentGroup()->Profiles();
            const QStringList sites{"Google", "YouTube", "ChatGPT", "Telegram", "GitHub", "Netflix"};
            QList<QPair<int, QString>> profiles;
            for (const int id: ids) {
                const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
                profiles.append({id, profile == nullptr ? QStringLiteral("Unknown") : profile->name});
            }
            dialog->beginRun(profiles, sites);
            Engine::TestRunner::SiteReport report;
            report.sites = sites;
            const QList<QList<int>> sample{
                {204, 200, 200, 200, 200, 200},
                {204, 200, 403, 200, 200, 403},
                {204, 200, 0, 200, 200, 0},
                {0, 0, 0, 0, 0, 0},
            };
            for (int row = 0; row < ids.size(); row++) {
                QList<Engine::TestRunner::SiteVerdict> verdicts;
                for (const int status: sample.at(row % sample.size())) {
                    verdicts << Engine::TestRunner::SiteVerdict{
                        status, status > 0 ? 40 + (row * 17 + verdicts.size() * 9) % 180 : 0,
                        status > 0 ? QString() : QStringLiteral("context deadline exceeded")};
                }
                report.rows.insert(ids.at(row), verdicts);
            }
            if (arguments.contains(QStringLiteral("-ui-preview-sites-error"))) {
                report.rows.clear();
                for (const int id: ids) report.errors.insert(id, QStringLiteral("unknown method: SiteTest"));
                if (!ids.isEmpty()) {
                    report.errors.remove(ids.last());
                    report.skipped << ids.last();
                }
            }
            dialog->applyReport(report);
            dialog->show();
            QTimer::singleShot(250, window, [dialog, prefix] {
                dialog->grab().save(prefix + QStringLiteral("-sites.png"), "PNG");
                dialog->close();
                qApp->exit(0);
            });
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-hover"))) {
            auto *groups = window->findChild<QTabWidget *>(QStringLiteral("groupsCard"));
            auto *groupBar = groups == nullptr ? nullptr : qobject_cast<GroupTabBar *>(groups->tabBar());
            if (groupBar == nullptr) {
                qWarning() << "Group tab bar is missing from the hover preview";
                qApp->exit(2);
                return;
            }
            // A provider is allowed to omit subscription-userinfo. The tab then
            // has no usage line, but its refresh cycle and provider links must
            // still be reachable from the hover card.
            if (auto group = Configs::dataManager->groupsRepo->CurrentGroup()) {
                group->info.clear();
                Configs::dataManager->groupsRepo->Save(group);
                window->refreshSubscriptionReadouts();
            }
            // Hover has to open the card without taking focus, and a click on the
            // same tab has to promote it into a real popup.
            const QPoint hoverPoint = groupBar->tabRect(groupBar->currentIndex()).center();
            QMouseEvent hover(QEvent::MouseMove, hoverPoint, groupBar->mapToGlobal(hoverPoint),
                              Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(groupBar, &hover);
            QTimer::singleShot(700, window, [window, groupBar, prefix] {
                auto *card = window->findChild<SubscriptionPopover *>();
                if (card == nullptr || !card->isVisible()) {
                    qWarning() << "Hovering a subscription tab did not open the card";
                    qApp->exit(2);
                    return;
                }
                if (!card->isHoverCard() || card->isActiveWindow()) {
                    qWarning() << "The hover card took focus" << card->isHoverCard() << card->isActiveWindow();
                    qApp->exit(2);
                    return;
                }
                SavePopupComposite(window, card, prefix + QStringLiteral("-hover-card.png"));
                emit groupBar->meterClicked(groupBar->currentIndex());
                if (card->isHoverCard()) {
                    qWarning() << "Clicking did not promote the hover card into a popup";
                    qApp->exit(2);
                    return;
                }
                card->close();
                // The card is owned and reused by MainWindow. Closing it used to delete
                // the object while leaving MainWindow's raw pointer dangling, so the
                // second hover crashed or called into freed memory.
                QTimer::singleShot(80, window, [window, groupBar, card] {
                    emit groupBar->meterHovered(groupBar->currentIndex());
                    QTimer::singleShot(700, window, [window, card] {
                        auto *reopened = window->findChild<SubscriptionPopover *>();
                        if (reopened != card || !reopened->isVisible() || !reopened->isHoverCard()) {
                            qWarning() << "The subscription card was not safely reused after closing";
                            qApp->exit(2);
                            return;
                        }
                        reopened->close();
                        qApp->exit(0);
                    });
                });
            });
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-subscription"))) {
            auto *groups = window->findChild<QTabWidget *>(QStringLiteral("groupsCard"));
            auto *groupBar = groups == nullptr ? nullptr : qobject_cast<GroupTabBar *>(groups->tabBar());
            if (groupBar == nullptr) {
                qWarning() << "Group tab bar is missing from the subscription preview";
                qApp->exit(2);
                return;
            }
            window->grab().save(prefix + QStringLiteral("-announce.png"), "PNG");
            emit groupBar->meterClicked(groupBar->currentIndex());
            QTimer::singleShot(250, window, [window, prefix] {
                auto *popover = window->findChild<SubscriptionPopover *>();
                if (popover == nullptr || !popover->isVisible()) {
                    qWarning() << "The subscription popover did not open";
                    qApp->exit(2);
                    return;
                }
                popover->grab().save(prefix + QStringLiteral("-subscription.png"), "PNG");
                SavePopupComposite(window, popover, prefix + QStringLiteral("-subscription-in-place.png"));
                // A notice of any length is all there, shown or scrolled to: a squeezed label loses its last lines for good.
                if (auto *notice = popover->findChild<QLabel *>(QStringLiteral("subPopoverAnnounceText"));
                    notice != nullptr && notice->isVisible() && notice->height() < notice->heightForWidth(notice->width())) {
                    qWarning() << "The provider notice is cut off in the subscription popover";
                    qApp->exit(2);
                    return;
                }
                if (auto *scroll = popover->findChild<QScrollArea *>(QStringLiteral("subPopoverAnnounceScroll"));
                    scroll != nullptr && scroll->verticalScrollBar()->maximum() > 0) {
                    scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
                    popover->grab().save(prefix + QStringLiteral("-subscription-end.png"), "PNG");
                    scroll->verticalScrollBar()->setValue(0);
                }
                // The mute toggle is icon-only, so its off state is worth a render of its own.
                auto *mute = popover->findChild<QToolButton *>(QStringLiteral("subPopoverMute"));
                if (mute == nullptr) {
                    qWarning() << "The subscription popover lost its notification toggle";
                    qApp->exit(2);
                    return;
                }
                mute->click();
                popover->grab().save(prefix + QStringLiteral("-subscription-muted.png"), "PNG");
                mute->click();
                popover->close();

                // Dismissing it is also the only way to see the table header with
                // nothing above it, which is where its top border comes and goes.
                auto *dismiss = window->findChild<QToolButton *>(QStringLiteral("subAnnounceClose"));
                if (dismiss == nullptr) {
                    qWarning() << "The announcement strip lost its dismiss button";
                    qApp->exit(2);
                    return;
                }
                dismiss->click();
                QTimer::singleShot(120, window, [window, prefix] {
                    window->grab().save(prefix + QStringLiteral("-announce-dismissed.png"), "PNG");
                });

                // The per-group refresh cycle lives in the group editor, so the
                // same run proves those controls are wired and renders them.
                auto *editor = new DialogEditGroup(
                    Configs::dataManager->groupsRepo->CurrentGroup(), window);
                editor->show();
                QTimer::singleShot(200, window, [editor, window, prefix] {
                    if (editor->findChild<QSpinBox *>(QStringLiteral("update_interval_hours")) == nullptr) {
                        qWarning() << "The group editor is missing its update-interval control";
                        qApp->exit(2);
                        return;
                    }
                    editor->grab().save(prefix + QStringLiteral("-group-editor.png"), "PNG");
                    editor->close();

                    // The Program menu had no coverage at all, and it now carries the
                    // start-with submenu, whose place in the order is easy to get wrong.
                    auto *program = window->findChild<QMenu *>(QStringLiteral("menu_program"));
                    if (program == nullptr) {
                        qWarning() << "The Program menu is missing from the preview";
                        qApp->exit(2);
                        return;
                    }
                    program->popup(window->mapToGlobal(QPoint(20, 60)));
                    QTimer::singleShot(200, window, [program, window, prefix] {
                        // The submenu is parented to the window, not to the menu it hangs off.
                        auto *sub = window->findChild<QMenu *>(QStringLiteral("startPickMenu"));
                        if (sub == nullptr) {
                            qWarning() << "The start-with submenu is missing from the Program menu";
                            qApp->exit(2);
                            return;
                        }
                        sub->setEnabled(true);
                        sub->popup(program->mapToGlobal(QPoint(program->width() - 8, 120)));
                        QTimer::singleShot(200, program, [program, sub, prefix] {
                            program->grab().save(prefix + QStringLiteral("-program-menu.png"), "PNG");
                            sub->grab().save(prefix + QStringLiteral("-start-with.png"), "PNG");
                            sub->close();
                            program->close();
                            qApp->exit(0);
                        });
                    });
                });
            });
            return;
        }
        if (arguments.contains(QStringLiteral("-ui-preview-favorites"))) {
            auto *favorites = window->findChild<QToolButton *>(QStringLiteral("favoritesTabButton"));
            auto *groups = window->findChild<QTabWidget *>(QStringLiteral("groupsCard"));
            if (favorites == nullptr || groups == nullptr) {
                qWarning() << "Favourites preview controls are missing";
                qApp->exit(2);
                return;
            }
            favorites->click();
            QTimer::singleShot(120, window, [window, favorites, groups, prefix] {
                auto *groupBar = qobject_cast<GroupTabBar *>(groups->tabBar());
                const bool opened = favorites->isChecked() && groupBar != nullptr && !groupBar->isSelectionVisible();
                if (!opened) {
                    qWarning() << "Favourites kept a group tab visually selected"
                               << favorites->isChecked()
                               << (groupBar != nullptr ? groupBar->isSelectionVisible() : true);
                    qApp->exit(2);
                    return;
                }
                window->grab().save(prefix + QStringLiteral("-favorites.png"), "PNG");
                favorites->click();
                QTimer::singleShot(80, window, [favorites, groupBar] {
                    const bool restored = !favorites->isChecked() && groupBar->isSelectionVisible();
                    if (!restored)
                        qWarning() << "Leaving favourites did not restore the group tab"
                                   << favorites->isChecked() << groupBar->isSelectionVisible();
                    qApp->exit(restored ? 0 : 2);
                });
            });
            return;
        }
        // The list is the point of the button, so the catalogue shows it open.
        if (arguments.contains(QStringLiteral("-ui-preview-group-menu"))) {
            auto *overflow = window->findChild<QToolButton *>(QStringLiteral("groupOverflowButton"));
            if (overflow == nullptr || !overflow->isVisible()) {
                qWarning() << "The group overflow button is missing or hidden; the strip did not overflow";
                qApp->exit(2);
                return;
            }
            overflow->click();
            QTimer::singleShot(350, window, [window, prefix] {
                QWidget *menu = nullptr;
                for (QWidget *top: QApplication::topLevelWidgets())
                    if (top->isVisible() && top->inherits("GroupOverflowMenu")) menu = top;
                if (menu == nullptr) {
                    qWarning() << "The group overflow list did not open";
                    qApp->exit(2);
                    return;
                }
                QPixmap composed = window->grab();
                QPainter painter(&composed);
                painter.drawPixmap(window->mapFromGlobal(menu->mapToGlobal(QPoint(0, 0))), menu->grab());
                painter.end();
                composed.save(prefix + QStringLiteral("-group-menu.png"), "PNG");
                qApp->exit(0);
            });
            return;
        }
        VerifyStatsPanelAndCapture(window, prefix);
    });
}

} // namespace UiPreview
