#pragma once

#include <QMap>
#include <QStringList>
#include <QWidget>

class QLabel;
class RuleListEditor;

// The Quick lists tab: Direct, Proxy, Block and WARP bypass side by side as plain text, the same rules the Simple tab shows as cards.
class RouteQuickTextPage final : public QWidget {
    Q_OBJECT

public:
    explicit RouteQuickTextPage(QWidget *parent = nullptr);

    // Loads a list; text typed for it stays as typed while it still says the same rules.
    void setRules(int action, const QString &rules);
    void setRuleSetCatalog(const QStringList &names);

signals:
    // On every edit, so whoever saves reads nothing stale.
    void rulesEdited(int action, const QString &rules);

private:
    struct Pane {
        RuleListEditor *editor = nullptr;
        QLabel *count = nullptr;
        QLabel *status = nullptr;
    };

    void refreshPane(int action);

    QMap<int, Pane> panes_;
};
