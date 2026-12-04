#include "include/ui/setting/route/RouteQuickTextPage.h"

#include "include/ui/setting/ThemeManager.hpp"
#include "include/ui/setting/route/RuleListEditor.h"
#include "include/ui/widget/MaterialIcon.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QStyle>
#include <QVBoxLayout>

namespace {

struct ListLook {
    int action;
    const char *title;
    const char *hint;
    MaterialIcon::Glyph glyph;
    QColor tone;
};

// The simple editor's actions, in the order its sidebar reads: what stays out of the proxy first.
const ListLook kLists[] = {
    {0, QT_TRANSLATE_NOOP("RouteQuickTextPage", "Direct"), QT_TRANSLATE_NOOP("RouteQuickTextPage", "Bypasses the proxy."), MaterialIcon::Glyph::Direct, QColor(0x2E, 0xBC, 0x75)},
    {2, QT_TRANSLATE_NOOP("RouteQuickTextPage", "Proxy"), QT_TRANSLATE_NOOP("RouteQuickTextPage", "Always goes through the proxy."), MaterialIcon::Glyph::Shield, QColor(0x23, 0x7A, 0xE9)},
    {1, QT_TRANSLATE_NOOP("RouteQuickTextPage", "Block"), QT_TRANSLATE_NOOP("RouteQuickTextPage", "Is rejected."), MaterialIcon::Glyph::Block, QColor(0xFF, 0x4D, 0x56)},
    {3, QT_TRANSLATE_NOOP("RouteQuickTextPage", "WARP bypass"), QT_TRANSLATE_NOOP("RouteQuickTextPage", "Skips the WARP outbound."), MaterialIcon::Glyph::SwapVertical, QColor(0xA6, 0x6C, 0xFF)},
};

QString joined(const QStringList &rules) {
    return rules.isEmpty() ? QString() : rules.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

} // namespace

RouteQuickTextPage::RouteQuickTextPage(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("routeQuickTextPage"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(8);
    auto *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(10);
    root->addLayout(grid, 1);

    int cell = 0;
    for (const ListLook &look: kLists) {
        auto *card = new QFrame(this);
        card->setObjectName(QStringLiteral("routeRuleCard"));
        auto *column = new QVBoxLayout(card);
        column->setContentsMargins(12, 10, 12, 10);
        column->setSpacing(8);

        auto *heading = new QHBoxLayout;
        heading->setSpacing(9);
        auto *icon = new QLabel(card);
        icon->setPixmap(MaterialIcon::pixmap(look.glyph, look.tone, 18));
        icon->setFixedSize(20, 20);
        heading->addWidget(icon);
        auto *title = new QLabel(tr(look.title), card);
        title->setObjectName(QStringLiteral("routeSectionTitle"));
        heading->addWidget(title);
        Pane pane;
        pane.count = new QLabel(QStringLiteral("0"), card);
        pane.count->setObjectName(QStringLiteral("routeCountPill"));
        heading->addWidget(pane.count);
        auto *hint = new QLabel(tr(look.hint), card);
        hint->setObjectName(QStringLiteral("routeMuted"));
        heading->addWidget(hint, 1);
        column->addLayout(heading);

        pane.editor = new RuleListEditor(card);
        column->addWidget(pane.editor, 1);
        pane.status = new QLabel(card);
        pane.status->setObjectName(QStringLiteral("routeRuleStatus"));
        pane.status->setWordWrap(true);
        pane.status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        pane.status->hide();
        column->addWidget(pane.status);

        const int action = look.action;
        panes_.insert(action, pane);
        connect(pane.editor, &RuleListEditor::edited, this, [this, action] {
            refreshPane(action);
            emit rulesEdited(action, joined(panes_.value(action).editor->rules()));
        });
        connect(pane.editor, &RuleListEditor::linesSettled, this, [this, action] { refreshPane(action); });
        pane.editor->extendContextMenu = [this, action](QMenu *menu) {
            RuleListEditor *source = panes_.value(action).editor;
            const QStringList picked = source->selectedRules();
            QAction *first = menu->actions().value(0);
            auto *moveMenu = new QMenu(tr("Move to"), menu);
            moveMenu->setIcon(MaterialIcon::icon(MaterialIcon::Glyph::SwapVertical, themeManager()->Colors().textMuted, 16));
            for (const ListLook &target: kLists) {
                if (target.action == action) continue;
                moveMenu->addAction(MaterialIcon::icon(target.glyph, target.tone, 16), tr(target.title), this, [this, source, picked, to = target.action] {
                    panes_.value(to).editor->appendRules(picked);
                    source->removeRules(picked);
                });
            }
            moveMenu->setEnabled(!picked.isEmpty());
            menu->insertMenu(first, moveMenu);
            menu->insertSeparator(first);
        };
        grid->addWidget(card, cell / 2, cell % 2);
        ++cell;
    }

    auto *footer = new QLabel(tr("One rule per line. A leading dot also matches subdomains, # starts a comment, Ctrl+Space suggests rule sets. "
                                 "Right-click a line to move it to another list."),
                              this);
    footer->setObjectName(QStringLiteral("routeRuleStatus"));
    footer->setWordWrap(true);
    footer->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    root->addWidget(footer);

    themeManager()->RegisterStyle(this, QStringLiteral(R"(
#routeQuickTextPage { background: transparent; }
QFrame#routeRuleCard { background: #171B21; border: 1px solid #2F3136; border-radius: %RADIUS_PANEL%px; }
QLabel#routeSectionTitle { color: #F1F3F5; font-weight: 600; }
QLabel#routeMuted { color: #A4ABB4; font-size: 13px; }
QLabel#routeCountPill { color: #DDE2E7; background: #272C33; border: none; border-radius: %RADIUS_PILL%px; padding: 2px 8px; }
QLabel#routeRuleStatus { color: #747C86; font-size: 12px; }
QLabel#routeRuleStatus[warning="true"] { color: #E8B455; }
)"));
}

void RouteQuickTextPage::setRules(int action, const QString &rules) {
    const auto pane = panes_.constFind(action);
    if (pane == panes_.cend()) return;
    const QStringList wanted = RuleListEditor::parseText(rules);
    // The same rules already: reloading would drop comments, unfinished lines and the undo history.
    if (pane->editor->rules() != wanted) {
        QStringList canonical;
        for (const QString &line: rules.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) canonical.append(line.trimmed());
        pane->editor->setRules(canonical);
    }
    refreshPane(action);
}

void RouteQuickTextPage::setRuleSetCatalog(const QStringList &names) {
    for (const Pane &pane: std::as_const(panes_)) pane.editor->setRuleSetCatalog(names);
}

void RouteQuickTextPage::refreshPane(int action) {
    const Pane pane = panes_.value(action);
    if (pane.editor == nullptr) return;
    pane.count->setText(QString::number(pane.editor->rules().size()));
    const QList<int> unrecognised = pane.editor->unrecognisedLines();
    QStringList numbers;
    for (const int line: unrecognised.mid(0, 4)) numbers.append(QString::number(line));
    if (unrecognised.size() > 4) numbers.append(QStringLiteral("…"));
    pane.status->setVisible(!unrecognised.isEmpty());
    if (unrecognised.isEmpty()) return;
    pane.status->setText(tr("%n line(s) will not be saved (%1): start them with a prefix such as domain:, ip: or processName:.", "",
                            static_cast<int>(unrecognised.size()))
                             .arg(numbers.join(QStringLiteral(", "))));
    if (!pane.status->property("warning").toBool()) {
        pane.status->setProperty("warning", true);
        pane.status->style()->unpolish(pane.status);
        pane.status->style()->polish(pane.status);
    }
}
