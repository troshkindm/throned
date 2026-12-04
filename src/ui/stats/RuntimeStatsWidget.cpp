#include "include/ui/stats/RuntimeStatsWidget.h"

#include "include/ui/stats/dialog_endpoint_details.h"
#include "include/api/RPC.h"
#include "include/engine/EngineHost.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/engine/tests/TestRunner.h"
#include "include/engine/vpn/VpnEndpoints.h"
#include "include/configs/sub/GroupUpdater.hpp"
#include "include/stats/traffic/TrafficLooper.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/global/Configs.hpp"
#include "include/global/Utils.hpp"
#include "include/global/HTTPRequestHelper.hpp"
#include "include/global/CountryHelper.hpp"
#include "include/ui/setting/ThemeManager.hpp"
#include "include/global/ExitLookup.hpp"
#include "include/ui/setting/ThemeManager.hpp"
#include "include/ui/utils/ItemViewFit.h"
#include "include/ui/utils/ServiceCheckHtml.h"

#include <QBrush>
#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QPointer>
#include <QStringList>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

#ifdef Q_OS_WIN
#include "include/sys/windows/guihelper.h"
#else
#include <unistd.h>
#endif

namespace {
QString runtimeProcessName(const QColor& color, const QString& name, const QString& privilege) {
    const QString text = privilege.isEmpty() ? name : QStringLiteral("%1 (%2)").arg(name, privilege);
    return QStringLiteral("<span style=\"color:%1\">●</span> %2").arg(color.name(), text.toHtmlEscaped());
}

QString runtimeThronePrivilege() {
#ifdef Q_OS_WIN
    return Windows_IsInAdmin() ? RuntimeStatsWidget::tr("Admin") : QString();
#else
    return ::geteuid() == 0 ? QStringLiteral("root") : QString();
#endif
}

QString runtimeCorePrivilege() {
    const auto report = Configs::KnownCapabilities();
    if (!report || !report->privileged) return {};
#ifdef Q_OS_WIN
    return RuntimeStatsWidget::tr("Admin");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("root");
#else
    // A Linux core can hold the Tun capabilities as the user; only a root one may run the kill switch.
    return report->killSwitch.value_or(true) ? QStringLiteral("root") : RuntimeStatsWidget::tr("capabilities");
#endif
}

QString runningConfigName() {
    auto* engine = Engine::host();
    const auto running = engine != nullptr ? engine->connection()->runningSnapshot() : nullptr;
    if (running == nullptr || running->outbound == nullptr) return {};
    return running->outbound->DisplayTypeAndName();
}

std::shared_ptr<Configs::Profile> runningProfile() {
    auto* engine = Engine::host();
    const auto running = engine != nullptr ? engine->connection()->runningSnapshot() : nullptr;
    if (running == nullptr) return nullptr;
    // The repo's copy is the one a finished service check writes to.
    const auto stored = Configs::dataManager->profilesRepo->GetProfile(running->id);
    return stored != nullptr ? stored : running;
}

QString formatCpu(const Sys::ProcessMetrics::Sample& s) {
    return s.ok ? QString::number(s.cpuPercent, 'f', 1) + QStringLiteral("%") : QStringLiteral("—");
}

QString formatRam(const Sys::ProcessMetrics::Sample& s) {
    return s.ok ? ReadableSize(s.rssBytes) : QStringLiteral("—");
}

// The provider the exit lookup asks, or empty while the lookup is off.
QString runtimeExitLookupProvider() {
    const auto* settings = Configs::dataManager->settingsRepo.get();
    if (!settings->exit_country_lookup) return {};
    return settings->exit_lookup_provider.isEmpty() ? Configs_network::ExitLookupAutoId : settings->exit_lookup_provider;
}
} // namespace

RuntimeStatsWidget::RuntimeStatsWidget(QWidget* parent) : QWidget(parent), ui(new Ui::RuntimeStatsWidget) {
    ui->setupUi(this);
    ui->rootGrid->setContentsMargins(8, 6, 8, 12);
    ui->rootGrid->setVerticalSpacing(7);

    ui->rootGrid->setColumnStretch(0, 1);
    ui->rootGrid->setColumnStretch(1, 1);
    ui->rootGrid->setColumnStretch(2, 1);
    ui->rootGrid->setRowStretch(0, 1);
    for (auto* layout: {ui->cpuChartLayout, ui->ramChartLayout, ui->runningLayout})
        layout->setContentsMargins(10, 6, 10, 8);
    ui->labelDbSize->setText(tr("DB"));
    ui->labelDbSize->setToolTip(tr("Databases"));
    ui->vDbSize->setToolTip(tr("Databases"));
    for (int i = 0; i < 3; ++i) ui->footerLayout->setStretch(i, 1);
    ui->proxyFooterGrid->setColumnStretch(1, 1);
    ui->directFooterGrid->setColumnStretch(1, 1);
    ui->cpuChartLayout->setStretch(2, 1);
    ui->ramChartLayout->setStretch(2, 1);
    ui->cpuChartValues->setColumnStretch(0, 1);
    ui->ramChartValues->setColumnStretch(0, 1);
    ui->formRunning->setColumnStretch(1, 1);
    ui->cpuChart->setFormatter([](double v) { return QString::number(v, 'g', 3) + QStringLiteral("%"); });
    ui->ramChart->setFormatter([](double v) { return ReadableSize(static_cast<qint64>(v)); });
    ui->labelSubUpdate->setToolTip(tr("Next sub update"));
    ui->labelRouteUpdate->setToolTip(tr("Next remote route update"));
    ui->vCfgName->setTextFormat(Qt::PlainText);
    ui->vCountry->setTextFormat(Qt::PlainText);
    ui->vOutIp->setTextInteractionFlags(Qt::TextSelectableByMouse);
    const auto applyTheme = [this] {
        const auto colors = themeManager()->Colors();
        setStyleSheet(QStringLiteral(
                          "QWidget#RuntimeStatsWidget { background: transparent; }"
                          "QFrame#cpuChartCard, QFrame#ramChartCard, QFrame#groupRunning {"
                          " background: %1; border: 1px solid %2; border-radius: %5px; }"
                          "QLabel { background: transparent; border: none; color: %3; }"
                          "QLabel#cpuChartTitle, QLabel#ramChartTitle, QLabel#runningTitle { color: %4; font-weight: 600; }"
                          "QLabel#vThroneCpu, QLabel#vThroneRam, QLabel#vCfgName { color: %3; font-weight: 600; }"
                          "QLabel#labelPing, QLabel#labelOutIp, QLabel#labelCountry, QWidget#runtimeFooter QLabel { color: %4; }")
                          .arg(colors.window.name(), colors.border.name(), colors.text.name(), colors.textMuted.name())
                          .arg(colors.radiusPanel));
        ui->labelThroneName->setText(runtimeProcessName(colors.accent, QStringLiteral("Throned"), runtimeThronePrivilege()));
        ui->labelRamThroneName->setText(runtimeProcessName(colors.accent, QStringLiteral("Throned"), {}));
        for (auto* label: {ui->labelCoreName, ui->labelRamCoreName})
            label->setText(runtimeProcessName(colors.textMuted, tr("Core"), {}));
    };
    connect(themeManager(), &ThemeManager::themeChanged, this, applyTheme);
    applyTheme();
    // A lookup service's answer: as AutoText a tag in it would render as HTML.
    ui->vOutIp->setTextFormat(Qt::PlainText);
    ui->vCountry->setTextFormat(Qt::PlainText);
    connect(ui->btnServiceCheck, &QToolButton::clicked, this, [this] {
        auto* engine = Engine::host();
        if (engine == nullptr) return;
        serviceChecking_->store(true);
        engine->tests()->runCurrentServiceCheck([checking = serviceChecking_] { checking->store(false); });
        refreshServices();
    });

    ui->groupEndpoints->setVisible(false);
    ui->runtimeEndpoints->hide();
    ui->runtimeEndpoints->setToolTip(tr("VPN Endpoints"));
    connect(ui->runtimeEndpoints, &QToolButton::toggled, ui->groupEndpoints, &QWidget::setVisible);
    auto* endpoints = ui->endpointsTable;
    endpoints->setItemDelegate(new ItemViewFit::Delegate(endpoints));
    endpoints->verticalHeader()->setVisible(false);
    endpoints->setEditTriggers(QAbstractItemView::NoEditTriggers);
    endpoints->setSelectionBehavior(QAbstractItemView::SelectRows);
    endpoints->setSelectionMode(QAbstractItemView::SingleSelection);
    endpoints->horizontalHeader()->setStretchLastSection(false);
    endpoints->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    endpoints->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    endpoints->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    connect(endpoints, &QTableWidget::itemDoubleClicked, this,
            [this](QTableWidgetItem*) { openEndpointDetails(selectedEndpointTag()); });

    timer_ = new QTimer(this);
    timer_->setInterval(1000);
    connect(timer_, &QTimer::timeout, this, [this]() { refreshLive(); });
}

RuntimeStatsWidget::~RuntimeStatsWidget() {
    delete ui;
}

void RuntimeStatsWidget::applyPreviewState() {
    ui->vThroneCpu->setText(QStringLiteral("4.2%"));
    ui->vThroneRam->setText(QStringLiteral("118 MiB"));
    ui->vCoreCpu->setText(QStringLiteral("1.1%"));
    ui->vCoreRam->setText(QStringLiteral("84 MiB"));
    ui->cpuChart->clear();
    ui->ramChart->clear();
    for (int i = 0; i < 72; ++i) {
        ui->cpuChart->push(3.0 + (i % 9) * 0.35, 0.7 + (i % 6) * 0.18);
        ui->ramChart->push(118 * 1024 * 1024 + (i % 7) * 512 * 1024,
                           84 * 1024 * 1024 + (i % 5) * 384 * 1024);
    }
    ui->vConns->setText(tr("%1 active   ·   %2 TCP   ·   %3 UDP").arg(6).arg(4).arg(2));
    ui->vSpeedProxy->setText(QStringLiteral("↓ 1.29 MiB/s   ↑ 82.2 KiB/s"));
    ui->vSpeedDirect->setText(QStringLiteral("↓ 4.31 KiB/s   ↑ 912 B/s"));
    ui->vSubUpdate->setText(tr("in %1").arg(Stats::HumanizeDuration(5 * 60 * 60 + 42 * 60)));
    ui->vRouteUpdate->setText(tr("Disabled"));
    ui->vDbSize->setText(QStringLiteral("3.8 MiB"));
    ui->vUptime->setText(Stats::HumanizeDuration(18 * 60 + 24));
    ui->vCfgName->setText(QStringLiteral("Demo North"));
    ui->vPing->setText(QStringLiteral("57 ms"));
    ui->vCountry->setText(QStringLiteral("🇫🇮 Finland, Helsinki"));
    ui->vOutIp->setText(QStringLiteral("198.51.100.24"));
    if (QCoreApplication::arguments().contains(QStringLiteral("-ui-preview-runtime-endpoints"))) {
        ui->vCfgName->setText(QStringLiteral("Demo North · OpenConnect gateway · Helsinki backup connection"));
        Stats::VpnEndpointView endpoint;
        endpoint.tag = QStringLiteral("demo-vpn");
        endpoint.displayName = QStringLiteral("Demo VPN · Helsinki");
        endpoint.state = QStringLiteral("connected");
        endpoint.connected = true;
        endpoint.server = QStringLiteral("vpn.example");
        applyEndpoints({endpoint});
    }
}

// A splitter collapses a pane by moving it off-screen, never by hiding it, so isVisible() alone still reads true.
bool RuntimeStatsWidget::panelActive() const {
    return isVisible() && !window()->isMinimized() && !visibleRegion().isEmpty();
}

void RuntimeStatsWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (QCoreApplication::arguments().contains(QStringLiteral("-ui-preview"))) return;
    // A hidden gap turns the next CPU delta into an average over that gap, and splices the sparklines.
    metrics_.reset();
    ui->cpuChart->clear();
    ui->ramChart->clear();
    // The panel outlives a visit now, so the egress snapshot has to go stale with it; lastProbeSecs_ still rate-limits.
    egressSnapshotDone_ = false;
    timer_->start();
    refreshLive();
}

void RuntimeStatsWidget::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    timer_->stop();
    // Nothing refreshes it while the panel is away, and it would sit there showing a frozen endpoint.
    if (details_) details_->close();
}

void RuntimeStatsWidget::refreshServices() {
    auto* engine = Engine::host();
    const auto running = runningProfile();
    const QString summary = running != nullptr ? ServiceCheckHtml::summaryLine(*running) : QString();
    const QString failure = running != nullptr ? ServiceCheckHtml::failure(*running) : QString();
    const QString ipKind = running != nullptr ? ServiceCheckHtml::ipKind(*running, true) : QString();
    const auto items = running != nullptr ? ServiceCheckHtml::items(*running) : QList<ServiceIcons::Item>();

    QString checked;
    const qint64 checkedAt = running != nullptr ? running->ServiceCheckedAt() : 0;
    if (serviceChecking_->load()) {
        checked = tr("Checking…");
    } else if (checkedAt > 0) {
        const qint64 age = qMax<qint64>(0, QDateTime::currentSecsSinceEpoch() - checkedAt);
        if (age < 60)
            checked = tr("Checked just now");
        else
            checked = tr("Checked %1 ago").arg(age < 3600 ? QStringLiteral("%1m").arg(age / 60) : age < 86400 ? QStringLiteral("%1h").arg(age / 3600)
                                                                                                              : QStringLiteral("%1d").arg(age / 86400));
    }
    // The card has no room for a fourth row: the result lives in the tool tip, the button only says what it does.
    ui->btnServiceCheck->setText(serviceChecking_->load() ? tr("Checking…") : tr("Services"));
    QString tip = tr("Check which services work through the running profile");
    if (!summary.isEmpty()) {
        const auto colors = themeManager()->Colors();
        const auto stateColor = [&colors](ServiceIcons::State state) {
            switch (state) {
                case ServiceIcons::State::Access:
                    return colors.success;
                case ServiceIcons::State::Partial:
                    return colors.warning;
                case ServiceIcons::State::NoAccess:
                    return colors.danger;
                default:
                    return colors.textMuted;
            }
        };
        tip = QStringLiteral("<qt><p>%1</p>").arg(summary.toHtmlEscaped());
        if (!failure.isEmpty()) {
            tip += QStringLiteral("<p style=\"color:%1\">%2</p>").arg(colors.danger.name(), failure.toHtmlEscaped());
        } else {
            // ipKind is rich text that escapes everything it did not write itself.
            if (!ipKind.isEmpty()) tip += QStringLiteral("<p>%1</p>").arg(ipKind);
            for (const auto& item: items) {
                tip += QStringLiteral("<div style=\"color:%1; white-space:nowrap\">%2</div>")
                           .arg(stateColor(item.state).name(), item.toolTip.toHtmlEscaped());
            }
        }
        if (!checked.isEmpty() && !serviceChecking_->load()) tip += QStringLiteral("<p>%1</p>").arg(checked.toHtmlEscaped());
        tip += QStringLiteral("</qt>");
    }
    ui->btnServiceCheck->setToolTip(tip);

    // The runner skips auto selectors, so the button would do nothing for one.
    ui->btnServiceCheck->setEnabled(running != nullptr && running->type != QStringLiteral("autoselector") && engine != nullptr && !engine->tests()->isRunning());
}

void RuntimeStatsWidget::refreshLive() {
    if (!panelActive()) return;
    auto* engine = Engine::host();

    const auto selfSample = metrics_.sample(QCoreApplication::applicationPid());
    ui->vThroneRam->setText(formatRam(selfSample));
    ui->vThroneCpu->setText(formatCpu(selfSample));

    const qint64 corePid = engine != nullptr ? engine->supervisor()->corePid() : 0;
    const auto coreSample = corePid > 0 ? metrics_.sample(corePid) : Sys::ProcessMetrics::Sample{};
    ui->vCoreRam->setText(formatRam(coreSample));
    ui->vCoreCpu->setText(formatCpu(coreSample));
    // The core's report comes in after each start; a restarted core can hold other rights.
    ui->labelCoreName->setText(runtimeProcessName(themeManager()->Colors().textMuted, tr("Core"), corePid > 0 ? runtimeCorePrivilege() : QString()));

    ui->cpuChart->push(selfSample.ok ? selfSample.cpuPercent : 0.0,
                       coreSample.ok ? coreSample.cpuPercent : 0.0);
    ui->ramChart->push(selfSample.ok ? static_cast<double>(selfSample.rssBytes) : 0.0,
                       coreSample.ok ? static_cast<double>(coreSample.rssBytes) : 0.0);

    const auto rate = [](double bps) { return ReadableSize(static_cast<qint64>(bps)) + QStringLiteral("/s"); };
    if (Stats::trafficLooper && Stats::trafficLooper->proxy) {
        const auto p = Stats::trafficLooper->proxy;
        ui->vSpeedProxy->setText(QStringLiteral("↓ %1   ↑ %2").arg(rate(p->downlink_rate), rate(p->uplink_rate)));
    } else {
        ui->vSpeedProxy->setText(QStringLiteral("—"));
    }
    if (Stats::trafficLooper && Stats::trafficLooper->direct) {
        const auto dct = Stats::trafficLooper->direct;
        ui->vSpeedDirect->setText(QStringLiteral("↓ %1   ↑ %2").arg(rate(dct->downlink_rate), rate(dct->uplink_rate)));
    } else {
        ui->vSpeedDirect->setText(QStringLiteral("—"));
    }

    const auto nextUpd = [](int interval, qint64 last) -> QString {
        if (interval < 30) return RuntimeStatsWidget::tr("Disabled");
        const qint64 remaining = last > 0
                                     ? last + static_cast<qint64>(interval) * 60 - QDateTime::currentSecsSinceEpoch()
                                     : 0;
        if (remaining <= 0) return RuntimeStatsWidget::tr("Due now");
        return RuntimeStatsWidget::tr("in %1").arg(Stats::HumanizeDuration(remaining));
    };
    auto* settings = Configs::dataManager->settingsRepo.get();
    const qint64 nextSub = Subscription::updater()->NextAutoUpdate();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    ui->vSubUpdate->setText(nextSub < 0      ? RuntimeStatsWidget::tr("Disabled")
                            : nextSub <= now ? RuntimeStatsWidget::tr("Due now")
                                             : RuntimeStatsWidget::tr("in %1").arg(Stats::HumanizeDuration(nextSub - now)));
    ui->vRouteUpdate->setText(nextUpd(settings->route_auto_update, settings->route_auto_update_last));

    qint64 dbBytes = 0;
    const QDir dir(QDir::currentPath());
    for (const QFileInfo& fi: dir.entryInfoList(QStringList{QStringLiteral("throne*.db*")}, QDir::Files))
        dbBytes += fi.size();
    ui->vDbSize->setText(ReadableSize(dbBytes));

    const qint64 up = appStartEpoch > 0 ? QDateTime::currentSecsSinceEpoch() - appStartEpoch : 0;
    ui->vUptime->setText(Stats::HumanizeDuration(up));

    if (const QString lookup = runtimeExitLookupProvider(); lookup != egressLookup_) {
        egressLookup_ = lookup;
        egressSnapshotDone_ = false;
        lastProbeSecs_ = 0;
        const QString shown = lookup.isEmpty() ? tr("Off") : QStringLiteral("—");
        ui->vOutIp->setText(shown);
        ui->vCountry->setText(shown);
    }

    const QString cfgName = runningConfigName();
    const qint64 nowSecs = QDateTime::currentSecsSinceEpoch();
    if (cfgName.isEmpty()) {
        ui->vCfgName->setText(tr("No active config"));
        ui->vOutIp->setText(QStringLiteral("—"));
        ui->vCountry->setText(QStringLiteral("—"));
        ui->vPing->setText(QStringLiteral("—"));
        lastProbedConfig_.clear();
        egressSnapshotDone_ = false;
    } else {
        ui->vCfgName->setText(cfgName);
        if (cfgName != lastProbedConfig_) {
            lastProbedConfig_ = cfgName;
            egressSnapshotDone_ = false;
            lastProbeSecs_ = 0;
            // The probe runs for seconds; without this the old config's egress sits under the new config's name.
            ui->vOutIp->setText(QStringLiteral("—"));
            ui->vCountry->setText(QStringLiteral("—"));
            ui->vPing->setText(QStringLiteral("—"));
        }
        if (!egressSnapshotDone_ && (lastProbeSecs_ == 0 || nowSecs - lastProbeSecs_ >= 30)) {
            lastProbeSecs_ = nowSecs;
            probeEgress();
        }
    }

    refreshServices();

    if (!connBusy_.exchange(true)) {
        QPointer<RuntimeStatsWidget> self(this);
        runOnNewThread([self]() {
            bool ok = false;
            const auto count = API::defaultClient->QueryConnectionCount(&ok);
            const int tcp = count.tcp.value_or(0);
            const int udp = count.udp.value_or(0);
            runOnUiThread([self, tcp, udp]() {
                if (!self) return;
                self->ui->vConns->setText(
                    RuntimeStatsWidget::tr("%1 active   ·   %2 TCP   ·   %3 UDP").arg(tcp + udp).arg(tcp).arg(udp));
                self->connBusy_.store(false);
            });
        });
    }

    if (!vpnBusy_.exchange(true)) {
        QPointer<RuntimeStatsWidget> self(this);
        runOnNewThread([self]() {
            bool ok = false;
            // Empty tag list = every live endpoint; 0 ms = current state, never wait.
            const auto status = API::defaultClient->QueryVPNStatus(&ok, {}, 0);
            QList<Stats::VpnEndpointView> views;
            if (ok) {
                views.reserve(static_cast<qsizetype>(status.results.size()));
                for (const auto& result: status.results) views << Stats::MakeVpnEndpointView(result);
            }
            runOnUiThread([self, views]() {
                if (!self) return;
                self->applyEndpoints(views);
                self->vpnBusy_.store(false);
            });
        });
    }
}

QString RuntimeStatsWidget::selectedEndpointTag() const {
    const auto* selection = ui->endpointsTable->selectionModel();
    const auto rows = selection != nullptr ? selection->selectedRows() : QModelIndexList{};
    if (rows.isEmpty()) return {};
    const auto* item = ui->endpointsTable->item(rows.first().row(), 0);
    return item == nullptr ? QString() : item->data(Qt::UserRole).toString();
}

// A table's size hint ignores its rows, and the header's geometry is meaningless before show.
void RuntimeStatsWidget::fitEndpointTable() {
    auto* table = ui->endpointsTable;
    // Rows keep the vertical header's default section size until asked.
    table->resizeRowsToContents();
    // A cell widget is invisible to resizeRowsToContents, so the button sets the floor.
    for (int row = 0; row < table->rowCount(); row++) {
        if (auto* cell = table->cellWidget(row, 2))
            table->setRowHeight(row, std::max(table->rowHeight(row), cell->sizeHint().height()));
    }
    const int shown = std::min(table->rowCount(), 4);
    int height = table->horizontalHeader()->sizeHint().height() + 2 * table->frameWidth();
    for (int row = 0; row < shown; row++) height += table->rowHeight(row);
    table->setFixedHeight(height);
}

void RuntimeStatsWidget::applyEndpoints(const QList<Stats::VpnEndpointView>& views) {
    endpointViews_ = views;

    if (views.isEmpty()) {
        ui->runtimeEndpoints->setChecked(false);
        ui->runtimeEndpoints->hide();
        ui->groupEndpoints->setVisible(false);
        ui->endpointsTable->setRowCount(0);
        endpointTags_.clear();
        if (details_) details_->markGone();
        return;
    }

    QStringList tags;
    tags.reserve(views.size());
    for (const auto& view: views) tags << view.tag;

    ui->runtimeEndpoints->setText(QStringLiteral("VPN · %1").arg(views.size()));
    ui->runtimeEndpoints->show();

    auto* table = ui->endpointsTable;
    const bool rebuilt = tags != endpointTags_;
    if (rebuilt) {
        const QString keep = selectedEndpointTag();
        endpointTags_ = tags;
        table->setRowCount(static_cast<int>(views.size()));
        for (int row = 0; row < views.size(); row++) {
            for (int column = 0; column < 3; column++) {
                if (table->item(row, column) == nullptr) table->setItem(row, column, new QTableWidgetItem());
            }
            table->item(row, 0)->setData(Qt::UserRole, views[row].tag);
            auto* details = new QPushButton(tr("Details"), table);
            const QString tag = views[row].tag;
            connect(details, &QPushButton::clicked, this, [this, tag]() { openEndpointDetails(tag); });
            table->setCellWidget(row, 2, details);
        }
        const auto keptRow = static_cast<int>(tags.indexOf(keep));
        if (!keep.isEmpty() && keptRow >= 0)
            table->selectRow(keptRow);
        else if (!keep.isEmpty())
            table->clearSelection();
    }

    for (int row = 0; row < views.size(); row++) {
        const auto& view = views[row];
        table->item(row, 0)->setText(view.displayName);
        table->item(row, 1)->setText(Stats::VpnStateText(view.state));
        table->item(row, 1)->setForeground(QBrush(Stats::VpnStateColor(view.state)));
        const QString hint = view.error.isEmpty() ? view.tag : view.tag + QLatin1Char(0x0a) + view.error;
        table->item(row, 0)->setToolTip(hint);
        table->item(row, 1)->setToolTip(hint);
    }
    if (rebuilt) fitEndpointTable();

    if (details_) {
        const auto found = std::find_if(views.cbegin(), views.cend(),
                                        [this](const Stats::VpnEndpointView& view) {
                                            return view.tag == details_->tag();
                                        });
        if (found != views.cend())
            details_->applyStatus(*found);
        else
            details_->markGone();
    }
}

void RuntimeStatsWidget::openEndpointDetails(const QString& tag) {
    if (tag.isEmpty()) return;
    const auto found = std::find_if(endpointViews_.cbegin(), endpointViews_.cend(),
                                    [&tag](const Stats::VpnEndpointView& view) { return view.tag == tag; });
    if (found == endpointViews_.cend()) return;

    if (details_ && details_->tag() == tag) {
        details_->raise();
        details_->activateWindow();
        return;
    }
    if (details_) details_->close();

    details_ = new DialogEndpointDetails(*found, window());
    details_->setAttribute(Qt::WA_DeleteOnClose);
    details_->show();
    details_->raise();
    details_->activateWindow();
}

void RuntimeStatsWidget::probeEgress() {
    if (probing_.exchange(true)) return;

    if (runningConfigName().isEmpty()) {
        probing_.store(false);
        return;
    }

    const QString provider = egressLookup_;
    const QString config = lastProbedConfig_;
    ui->vPing->setText(QStringLiteral("…"));
    for (QLabel* row: std::initializer_list<QLabel*>{ui->vOutIp, ui->vCountry}) {
        if (provider.isEmpty())
            row->setText(tr("Off"));
        else if (row->text() == QStringLiteral("—"))
            row->setText(QStringLiteral("…"));
    }

    QPointer<RuntimeStatsWidget> self(this);
    runOnNewThread([self, provider, config]() {
        QString pingText;
        {
            libcore::TestReq req;
            req.test_current = true;
            req.url = Configs::dataManager->settingsRepo->test_latency_url.toStdString();
            bool ok = false;
            const auto res = API::defaultClient->Test(&ok, req);
            if (ok && !res.results.empty()) {
                const int lat = res.results[0].latency_ms.value();
                const auto vpnText = lat > 0 ? QString() : Stats::LiveVpnConnectOkText();
                const auto failed = res.results[0].inconclusive.value() ? RuntimeStatsWidget::tr("Unknown")
                                                                        : RuntimeStatsWidget::tr("Unavailable");
                pingText = lat > 0 ? QStringLiteral("%1 ms").arg(lat) : (vpnText.isEmpty() ? failed : vpnText);
            } else {
                pingText = RuntimeStatsWidget::tr("N/A");
            }
        }

        // Off still counts as a finished snapshot, so the 30 s retry does not keep re-pinging.
        QString ipText = RuntimeStatsWidget::tr("Off");
        QString countryText = ipText;
        bool egressOk = true;
        if (!provider.isEmpty()) {
            const auto info = Configs_network::LookupExit(provider);
            ipText = info.ip.isEmpty() ? RuntimeStatsWidget::tr("N/A") : info.ip;
            countryText = info.hasCountry() ? Configs_network::ExitLocationText(info) : RuntimeStatsWidget::tr("N/A");
            egressOk = !info.ip.isEmpty() || info.hasCountry();
        }

        runOnUiThread([self, provider, config, pingText, ipText, countryText, egressOk]() {
            if (!self) return;
            self->probing_.store(false);
            // The lookup setting or the config changed mid-probe, and refreshLive's own probe bailed on probing_.
            if (provider != self->egressLookup_ || config != self->lastProbedConfig_) {
                self->lastProbeSecs_ = 0;
                return;
            }
            if (!self->egressSnapshotDone_) {
                self->ui->vPing->setText(pingText);
                self->ui->vOutIp->setText(ipText);
                self->ui->vCountry->setText(countryText);
                if (egressOk) self->egressSnapshotDone_ = true;
            }
        });
    });
}
