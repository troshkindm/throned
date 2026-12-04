#pragma once

#include <QDialog>
#include <QList>
#include <QMap>
#include <QPair>
// dialog_manage_routes.h declares a QShortcut member and takes the class from here.
#include <QShortcut>

#include <memory>

#include "include/database/entities/RouteProfile.h"
#include "ui_RouteItem.h"

class QCheckBox;
class QCloseEvent;
class QKeyEvent;
class QLabel;
class QTabBar;
class RouteDnsEditor;
class RouteProfileSimpleEditor;
class RouteQuickTextPage;
class RouteRulesPage;

namespace Validation {
class Form;
}

class RouteItem : public QDialog {
    Q_OBJECT

public:
    explicit RouteItem(QWidget* parent = nullptr, const std::shared_ptr<Configs::RouteProfile>& routeChain = nullptr);
    ~RouteItem() override;

    std::shared_ptr<Configs::RouteProfile> chain;

public slots:
    void accept() override;

    // Asks before throwing away changes.
    void reject() override;

signals:
    void settingsChanged(std::shared_ptr<Configs::RouteProfile> routingChain);

protected:
    void closeEvent(QCloseEvent* event) override;

    void keyPressEvent(QKeyEvent* event) override;

private:
    struct EndpointRow {
        int profileId = -1;
        bool innerHops = false;
        QWidget* widget = nullptr;
        QLabel* subtitle = nullptr;
        QCheckBox* toggle = nullptr;
    };

    Ui::RouteItem* ui;

    Validation::Form* form = nullptr;

    RouteRulesPage* rulesPage = nullptr;

    RouteDnsEditor* dnsEditor = nullptr;

    // The Simple tab: the four lists, the via-profile buckets and the local proxy option over the same rules.
    RouteProfileSimpleEditor* simpleEditor = nullptr;

    QWidget* simpleTab = nullptr;
    // The four lists as text: a second face of the simple editor's rules, which stay the ones that are saved.
    RouteQuickTextPage* quickPage = nullptr;
    // The tab shown before the current one: moving between Simple and Quick lists commits nothing, so nothing is reloaded.
    QWidget* shownTab = nullptr;

    QTabBar* modeTabs = nullptr;

    // Every editor action's lines as last loaded from chain, keyed like RouteProfileSimpleEditor actions.
    QMap<int, QString> simpleLoaded;

    QList<int> viaBucketsLoaded;

    QList<int> viaBuckets;

    QList<QPair<int, QString>> viaCatalog;

    bool localProxyLoaded = false;

    bool localProxyWanted = false;

    QList<QPair<QString, int>> endpointCandidates;

    QList<EndpointRow> endpointRows;

    // The state Cancel compares against.
    QString openedFingerprint;

    // Set once the user agreed to discard, so closing does not ask twice.
    bool discardConfirmed = false;

    void setupHeader();

    void setupSimpleTab();

    void setupChrome();

    void loadSimpleEditor();

    void pushViaBuckets();
    // Shows the simple editor's four lists in the Quick lists tab.
    void pushQuickPage();

    [[nodiscard]] bool simpleEditorChanged() const;

    // Writes the Simple tab's edits into profile as line additions and removals; returns the lines it could not add.
    QString applySimpleEditor(Configs::RouteProfile& profile) const;

    // Applies the Simple tab to chain when it changed; false when some lines could not be added.
    bool commitSimpleEditor();

    void setupRemoteSection();

    void fetchRemote(bool applyToChain);

    void setupEndpointsSection();

    void refreshEndpointCandidates();

    void addEndpointRow(int profileId, bool innerHops);

    void removeEndpointRow(int profileId);

    [[nodiscard]] QList<int> listedEndpointIDs() const;

    [[nodiscard]] QList<int> listedInnerHopEndpointIDs() const;

    void setEndpointRowInnerHops(int profileId, bool innerHops);

    // One endpointPreferredBy rule per listed endpoint and opened-up inner hop, keeping existing rules where they sit.
    void syncEndpointRules();

    void refreshEndpointSubtitles();

    void reloadRules();

    void setDefaultOutbound(int outboundID);

    [[nodiscard]] int defaultOutbound() const;

    [[nodiscard]] QString fingerprint() const;

    // True when nothing changed or the user chose to discard.
    bool confirmDiscard();
};
