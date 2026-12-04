#include "include/ui/preview/UiPreview.h"

#include "include/ui/preview/GeometryReport.h"

#include <memory>

#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFocusEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>

#include "include/global/Configs.hpp"
#include "include/ui/setting/RouteItem.h"
#include "include/ui/setting/RouteProfileSimpleEditor.h"
#include "include/ui/setting/ThemeManager.hpp"
#include "include/ui/setting/route/RouteQuickTextPage.h"
#include "include/ui/setting/route/RuleListEditor.h"
#include "include/ui/setting/route/RuleOmnibox.h"
#include "include/ui/widget/ActionButton.h"

namespace UiPreview {
namespace {
QSize PreviewSize(const QStringList &arguments, const QSize &fallback) {
    const int sizeAt = arguments.indexOf(QStringLiteral("-ui-preview-size"));
    if (sizeAt < 0 || sizeAt + 1 >= arguments.size()) return fallback;

    const QStringList parts = arguments.at(sizeAt + 1).toLower().split(QLatin1Char('x'));
    if (parts.size() != 2) return fallback;

    bool widthOk = false;
    bool heightOk = false;
    const int width = parts.at(0).toInt(&widthOk);
    const int height = parts.at(1).toInt(&heightOk);
    if (!widthOk || !heightOk || width < 900 || height < 620) return fallback;
    return {width, height};
}

int RunAdvancedRouteEditorPreview(QApplication &app) {
    QTemporaryDir workdir;
    if (!workdir.isValid()) return 2;
    QDir::setCurrent(workdir.path());
    Configs::initDB(QDir(workdir.path()).absoluteFilePath("preview.db").toStdString());

    auto profile = std::make_shared<Configs::RouteProfile>();
    profile->name = QStringLiteral("Default");
    profile->defaultOutboundID = Configs::directID;
    const auto rule = [](const QString &name, const QJsonObject &fields) {
        QString error;
        auto parsed = Configs::RouteProfile::parseJsonArray(QJsonArray{fields}, &error);
        if (!parsed.isEmpty()) parsed.first()->name = name;
        return parsed;
    };
    profile->Rules += rule(QStringLiteral("Simple Address Proxy"), QJsonObject{
                                                                       {"domain", QJsonArray{"assistant.example", "gateway.example", "voice.example"}},
                                                                       {"domain_suffix", QJsonArray{"example.org", "example.net", "apis.example.com"}},
                                                                       {"rule_set", QJsonArray{"geosite-anthropic", "geosite-google-gemini", "geosite-github-copilot"}},
                                                                       {"outbound", QStringLiteral("proxy")},
                                                                   });
    profile->Rules += rule(QStringLiteral("Simple Process Name Proxy"), QJsonObject{
                                                                            {"process_name", QJsonArray{"DemoChat.exe", "EditorDemo.exe", "ExampleBrowser.exe"}},
                                                                            {"outbound", QStringLiteral("proxy")},
                                                                        });
    profile->Rules += rule(QString::fromLatin1(Configs::LocalProxyRuleName), QJsonObject{
                                                                                 {"inbound", QJsonArray{"mixed-in", "socks-in"}},
                                                                                 {"outbound", QStringLiteral("proxy")},
                                                                             });

    auto *dialog = new RouteItem(nullptr, profile);
    dialog->resize(PreviewSize(app.arguments(), {1120, 720}));
    dialog->show();
    // By name: an index went stale the day a tab was added in front of it.
    if (auto *modeTabs = dialog->findChild<QTabBar *>(QStringLiteral("routeModeTabs"))) {
        for (int i = 0; i < modeTabs->count(); ++i) {
            if (modeTabs->tabText(i) == QCoreApplication::translate("RouteItem", "Advanced")) modeTabs->setCurrentIndex(i);
        }
    }
    if (app.arguments().contains(QStringLiteral("--detail")))
        if (auto *json = dialog->findChild<QPushButton *>(QStringLiteral("routeCardJsonButton")))
            json->click();
    const QStringList args = app.arguments();
    if (const int outputAt = args.indexOf(QStringLiteral("--output"));
        outputAt >= 0 && outputAt + 1 < args.size()) {
        const QString output = args.at(outputAt + 1);
        QTimer::singleShot(900, dialog, [dialog, output, &app] {
            SaveGeometryReport(dialog, output);
            app.exit(dialog->grab().save(output, "PNG") ? 0 : 2);
        });
    }
    return app.exec();
}

} // namespace

QString RequestedFont(const QApplication &app) {
    const QStringList arguments = app.arguments();
    const int at = arguments.indexOf(QStringLiteral("-ui-preview-font"));
    return at >= 0 && at + 1 < arguments.size() ? arguments.at(at + 1) : QString();
}

void ApplyTheme(const QApplication &app) {
    if (QScreen *screen = app.primaryScreen()) QCursor::setPos(screen->geometry().bottomLeft());
    QString requested = QStringLiteral("Throned Graphite");
    if (const int themeAt = app.arguments().indexOf(QStringLiteral("-theme"));
        themeAt >= 0 && themeAt + 1 < app.arguments().size()) {
        const QString name = app.arguments().at(themeAt + 1);
        bool matched = false;
        for (const QString &theme: themeManager()->ThronedThemes())
            if (theme.compare(name, Qt::CaseInsensitive) == 0 || theme.compare(QStringLiteral("Throned ") + name, Qt::CaseInsensitive) == 0) {
                requested = theme;
                matched = true;
            }
        // "System", a skin or a Qt style name reaches ApplyTheme untouched: the light
        // themes are exactly where a hardcoded dark colour shows up, so they need
        // rendering as much as the Throned ones do.
        if (!matched) requested = name;
    }
    themeManager()->ApplyTheme(requested);
}

int RunRouteEditor(QApplication &app) {
    ApplyTheme(app);
    if (app.arguments().contains(QStringLiteral("--advanced"))) return RunAdvancedRouteEditorPreview(app);
    QDialog dialog;
    dialog.setObjectName("routeProfileEditor");
    dialog.setWindowTitle(QObject::tr("Throned — Route profile preview"));
    dialog.resize(PreviewSize(app.arguments(), {1120, 700}));

    QFont font = app.font();
    if (const QString pinned = RequestedFont(app); !pinned.isEmpty()) {
        font.setFamily(pinned);
    }
#ifdef Q_OS_WIN
    else {
        font.setFamily(QStringLiteral("Segoe UI Variable Text"));
    }
#endif
    font.setPointSize(10);
    font.setStyleStrategy(QFont::PreferAntialias);
    font.setHintingPreference(QFont::PreferDefaultHinting);
    dialog.setFont(font);
    themeManager()->RegisterStyle(&dialog, RouteProfileSimpleEditor::dialogStyleSheet());

    auto *root = new QVBoxLayout(&dialog);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);
    auto *header = new QFrame;
    header->setObjectName("routeProfileHeader");
    auto *headerLayout = new QHBoxLayout(header);
    // No frame of its own, as in the real dialog: the fields sit straight on the window.
    headerLayout->setContentsMargins(0, 0, 0, 0);
    auto *nameLayout = new QVBoxLayout;
    auto *nameLabel = new QLabel(QCoreApplication::translate("RouteItem", "Name"));
    nameLabel->setObjectName("routeFieldLabel");
    auto *name = new QLineEdit(QObject::tr("Development"));
    nameLayout->addWidget(nameLabel);
    nameLayout->addWidget(name);
    headerLayout->addLayout(nameLayout, 1);
    auto *outboundLayout = new QVBoxLayout;
    auto *outboundLabel = new QLabel(QCoreApplication::translate("RouteItem", "Default outbound"));
    outboundLabel->setObjectName("routeFieldLabel");
    auto *outbound = new QComboBox;
    outbound->setObjectName("def_out");
    outbound->addItems({"direct", "proxy", "block", "warp-bypass"});
    outbound->setMaximumWidth(250);
    outboundLayout->addWidget(outboundLabel);
    outboundLayout->addWidget(outbound);
    headerLayout->addLayout(outboundLayout, 1);
    auto *modeLayout = new QVBoxLayout;
    auto *modeLabel = new QLabel(QCoreApplication::translate("RouteItem", "Mode"));
    modeLabel->setObjectName("routeFieldLabel");
    auto *mode = new QTabBar;
    mode->setObjectName("routeModeTabs");
    mode->addTab(QCoreApplication::translate("RouteItem", "Quick lists"));
    mode->addTab(QCoreApplication::translate("RouteItem", "Simple"));
    mode->addTab(QCoreApplication::translate("RouteItem", "Advanced"));
    mode->setUsesScrollButtons(false);
    mode->setExpanding(true);
    mode->setMinimumWidth(330);
    mode->setMaximumWidth(400);
    modeLayout->addWidget(modeLabel);
    modeLayout->addWidget(mode);
    headerLayout->addLayout(modeLayout, 1);
    root->addWidget(header);

    auto *tabs = new QTabWidget;
    auto *editor = new RouteProfileSimpleEditor;
    editor->setRules(0, "domain:updates.example.com\n");
    editor->setRules(1, "domain:ads.example\nip:198.51.100.0/24\n");
    editor->setRules(2,
                     "processPath:C:\\Program Files\\Example Browser\\ExampleBrowser.exe\n"
                     "processName:DemoChat.exe\nprocessName:EditorDemo.exe\n"
                     "domain:assistant.example\ndomain:gateway.example\ndomain:voice.example\n"
                     "domain:audio.example\ndomain:*.datasets.example\ndomain:daily-api.example.com\n"
                     "domain:code-api.example.com\ndomain:oauth.example.com\ndomain:accounts.example.com\n"
                     "domain:apis.example.com\ndomain:example.com\ndomain:usercontent.example.com\n"
                     "domain:static.example.com\ndomain:assets.example\ndomain:packages.example\n"
                     "domain:usercontent.packages.example\nsuffix:example.org\nsuffix:example.net\n"
                     "keyword:telemetry\nregex:^cdn[0-9]+\\.example\\.com$\n"
                     "ruleset:geosite-example-chat\nruleset:geosite-example-ai\nruleset:geosite-example-search\n"
                     "ruleset:geosite-example-code\nruleset:geosite-example-containers\nruleset:geosite-example-ide\n"
                     "ruleset:geosite-example-models\nruleset:geosite-example-games\nruleset:geosite-example-media\n"
                     "ruleset:geosite-example-docs\nruleset:geosite-example-cdn\nruleset:geosite-example-updates\n"
                     "ip:192.0.2.0/24\nip:198.51.100.0/24\nruleset:geoip-example-cdn\n");
    editor->setRules(3, {});
    editor->setAdvancedRules({QObject::tr("regional-routing"), QObject::tr("fallback-policy")});
    editor->setRuleSetCatalog({
        QStringLiteral("geosite-example-ai"),
        QStringLiteral("geosite-example-chat"),
        QStringLiteral("geosite-example-code"),
        QStringLiteral("geosite-example-search"),
        QStringLiteral("geoip-example-cdn"),
        QStringLiteral("geoip-example-service"),
        QStringLiteral("geoip-private"),
        QStringLiteral("geoip-example-chat"),
    });
    editor->setLocalProxyTrafficEnabled(true);
    // Fixed, so a preview never reads which programs this machine has.
    if (auto *omnibox = editor->findChild<RuleOmnibox *>())
        omnibox->setApplications({
            {.name = QStringLiteral("Demo Chat"), .executable = QStringLiteral("DemoChat.exe"), .path = QStringLiteral("C:\\Program Files\\Demo Chat\\DemoChat.exe"), .running = true},
            {.name = QStringLiteral("Example Browser"), .executable = QStringLiteral("ExampleBrowser.exe")},
            {.name = QStringLiteral("Editor Demo"), .executable = QStringLiteral("EditorDemo.exe")},
            {.name = QStringLiteral("Demo Sheets"), .executable = QStringLiteral("demo-office.exe")},
            {.name = QStringLiteral("Demo Writer"), .executable = QStringLiteral("demo-office.exe")},
            {.name = QStringLiteral("Demo Player"), .executable = QStringLiteral("DemoPlayer.exe"), .path = QStringLiteral("C:\\Program Files\\Demo Player\\DemoPlayer.exe")},
        });
    if (app.arguments().contains(QStringLiteral("--via"))) {
        // Reserved names only; the ids are never resolved against a database here.
        editor->setViaCatalog({{101, QStringLiteral("NL · relay.example")}, {102, QStringLiteral("DE · edge.example")}});
        editor->setRules(RouteProfileSimpleEditor::viaAction(101), "domain:media.example\nprocessName:PlayerDemo.exe\n");
        editor->setViaBuckets({{101, QStringLiteral("NL · relay.example")}});
    } else {
        editor->setViaCatalog({});
        editor->setViaBuckets({});
    }
    // The same two-way binding RouteItem makes: the text lists are a second face of the editor's rules.
    auto *quick = new RouteQuickTextPage;
    quick->setFont(font);
    const auto pushQuick = [editor, quick] {
        for (int action = 0; action < 4; ++action) quick->setRules(action, editor->rules(action));
    };
    QObject::connect(quick, &RouteQuickTextPage::rulesEdited, editor, &RouteProfileSimpleEditor::setRules);
    tabs->addTab(quick, QCoreApplication::translate("RouteItem", "Quick lists"));
    tabs->addTab(editor, QCoreApplication::translate("RouteItem", "Simple"));
    auto *advanced = new QLabel(QObject::tr("The existing lossless advanced editor remains available here."));
    advanced->setAlignment(Qt::AlignCenter);
    tabs->addTab(advanced, QCoreApplication::translate("RouteItem", "Advanced"));
    tabs->tabBar()->hide();
    QObject::connect(tabs, &QTabWidget::currentChanged, quick, [tabs, quick, pushQuick] {
        if (tabs->currentWidget() == quick) pushQuick();
    });
    const bool quickLists = app.arguments().contains(QStringLiteral("--quick-lists"));
    tabs->setCurrentWidget(quickLists ? static_cast<QWidget *>(quick) : editor);
    mode->setCurrentIndex(tabs->currentIndex());
    pushQuick();
    QObject::connect(mode, &QTabBar::currentChanged, tabs, &QTabWidget::setCurrentIndex);
    QObject::connect(tabs, &QTabWidget::currentChanged, mode, &QTabBar::setCurrentIndex);
    root->addWidget(tabs, 1);

    auto *buttons = new QDialogButtonBox;
    auto *cancel = buttons->addButton(QDialogButtonBox::Cancel);
    cancel->setObjectName("routeSecondaryButton");
    auto *save = buttons->addButton(QCoreApplication::translate("RouteItem", "Save profile"), QDialogButtonBox::AcceptRole);
    save->setObjectName("routeSaveButton");
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(save, &QPushButton::clicked, &dialog, &QDialog::accept);
    root->addWidget(buttons);
    dialog.show();
    const QStringList args = app.arguments();
    if (args.contains(QStringLiteral("--paste-sample")))
        QTimer::singleShot(200, &dialog, [quick] {
            // Typed rather than set, so it reads as an edit: the counts and line marks follow it.
            const auto lists = quick->findChildren<RuleListEditor *>();
            if (lists.size() < 2) return;
            RuleListEditor *list = lists.at(1);
            list->selectAll();
            list->insertPlainText(QStringLiteral(
                "# sample rule list\n"
                "assistant.example\n"
                ".example.org\n"
                "- geosite-example-ai\n"
                "domain_suffix: example.io\n"
                "process_name: DemoChat.exe\n"
                "198.51.100.0/24\n"
                "rule_set:geoip-example-cdn\n"
                "telemetry\n"));
            list->moveCursor(QTextCursor::Start);
            list->clearFocus();
        });
    if (const int typedAt = args.indexOf(QStringLiteral("--omnibox")); typedAt >= 0 && typedAt + 1 < args.size())
        QTimer::singleShot(200, &dialog, [editor, typed = args.at(typedAt + 1)] {
            if (auto *field = editor->findChild<QLineEdit *>(QStringLiteral("ruleOmniboxEdit"))) {
                // Told directly: without a window manager the dialog never becomes active, so no focus event arrives.
                QFocusEvent focusIn(QEvent::FocusIn);
                QApplication::sendEvent(field, &focusIn);
                field->setText(typed);
                emit field->textEdited(typed);
            }
        });
    if (const int outputAt = args.indexOf(QStringLiteral("--output"));
        (args.contains(QStringLiteral("--rule-menu")) || args.contains(QStringLiteral("--action-menu"))) && outputAt >= 0 &&
        outputAt + 1 < args.size()) {
        // The menu and its move submenu are popups, so they are painted onto the dialog's grab by hand.
        const QString output = args.at(outputAt + 1);
        const bool actionMenu = args.contains(QStringLiteral("--action-menu"));
        // The profile group is the one row the action menu offers more on; selected early so the old cards are gone.
        if (actionMenu)
            QTimer::singleShot(300, editor, [editor] {
                for (auto *button: editor->findChildren<QAbstractButton *>())
                    if (button->toolTip().contains(QStringLiteral("relay.example"))) button->click();
            });
        QTimer::singleShot(700, &dialog, [&dialog, editor, output, actionMenu, &app] {
            QAbstractButton *chip = nullptr;
            QAbstractButton *menuButton = nullptr;
            for (auto *button: editor->findChildren<QAbstractButton *>()) {
                if (button->toolTip().startsWith(QStringLiteral("processName:DemoChat.exe"))) chip = button;
                if (button->property("routeActionMenu").toBool()) menuButton = button;
            }
            if (actionMenu ? menuButton == nullptr : chip == nullptr) {
                app.exit(2);
                return;
            }
            QTimer::singleShot(250, &dialog, [&dialog, output, &app] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                QAction *opener = nullptr;
                for (auto *action: menu != nullptr ? menu->actions() : QList<QAction *>{}) {
                    if (opener == nullptr && action->menu() != nullptr) opener = action;
                }
                QMenu *sub = opener != nullptr ? opener->menu() : nullptr;
                if (sub == nullptr) {
                    app.exit(2);
                    return;
                }
                menu->setActiveAction(opener);
                // Like Qt itself, open toward the side that has room; here the dialog edge stands in for the screen's.
                const QRect item = menu->actionGeometry(opener);
                QPoint at = menu->mapToGlobal(item.topRight());
                if (at.x() + sub->sizeHint().width() > dialog.mapToGlobal(QPoint(dialog.width(), 0)).x())
                    at = menu->mapToGlobal(item.topLeft()) - QPoint(sub->sizeHint().width(), 0);
                sub->popup(at);
                QTimer::singleShot(250, &dialog, [&dialog, menu, sub, output, &app] {
                    QPixmap shot = dialog.grab();
                    QPainter painter(&shot);
                    for (QMenu *popup: {menu, sub}) painter.drawPixmap(dialog.mapFromGlobal(popup->pos()), popup->grab());
                    painter.end();
                    const bool ok = shot.save(output, "PNG");
                    sub->close();
                    menu->close();
                    app.exit(ok ? 0 : 2);
                });
            });
            if (actionMenu) {
                menuButton->click();
            } else {
                emit chip->customContextMenuRequested(QPoint(24, 16));
            }
        });
    } else if (const int outputAt = args.indexOf(QStringLiteral("--output"));
               outputAt >= 0 && outputAt + 1 < args.size()) {
        const QString output = args.at(outputAt + 1);
        QTimer::singleShot(700, &dialog, [&dialog, editor, output, &app] {
            int expected = 0;
            for (int action: {0, 1, 2, 3, RouteProfileSimpleEditor::viaAction(101)})
                expected += editor->rules(action).split('\n', Qt::SkipEmptyParts).size();
            int count = 0;
            int checked = 0;
            for (auto *button: editor->findChildren<ActionButton *>()) {
                count += button->count();
                checked += button->isChecked();
            }
            if (expected == 0 || count != expected || checked != 1) {
                qWarning() << "Routing sidebar lost its initial counts or selection" << expected << count << checked;
                app.exit(2);
                return;
            }
            QWidget *target = QApplication::activeModalWidget();
            SaveGeometryReport(target ? target : &dialog, output);
            const bool ok = (target ? target : &dialog)->grab().save(output, "PNG");
            if (target != nullptr) target->close();
            app.exit(ok ? 0 : 2);
        });
    }
    return app.exec();
}

} // namespace UiPreview
