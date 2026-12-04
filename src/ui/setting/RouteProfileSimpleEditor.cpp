#include "include/global/Utils.hpp"
#include "include/database/entities/RouteProfile.h"
#include "include/ui/setting/RouteProfileSimpleEditor.h"

#include "include/ui/setting/ApplicationPickerDialog.h"
#include "include/ui/setting/ThemeManager.hpp"
#include "include/ui/setting/route/RuleOmnibox.h"
#include "include/ui/widget/FlowLayout.h"
#include "include/ui/widget/ActionButton.h"
#include "include/ui/widget/MaterialIcon.h"
#include "include/ui/widget/ThronedToggle.h"

#include <QAbstractButton>
#include <QDir>
#include <QDrag>
#include <QDragEnterEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QTextLayout>
#include <QTimer>

#include <limits>
#include <QInputDialog>
#include <QMessageBox>
#include <QHostAddress>
#include <QMap>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QTextLayout>
#include <QSignalBlocker>
#include <QStyleOptionButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>
#include <functional>

namespace {

constexpr auto Blue = "#237AE9";
constexpr auto Cyan = "#29B6F6";
constexpr auto Green = "#2EBC75";
constexpr auto Red = "#FF4D56";
constexpr auto Purple = "#A66CFF";
constexpr auto Muted = "#A4ABB4";

// One rule text per drag; the source action is whatever the editor has selected.
constexpr auto kRuleMime = "application/x-throned-route-rule";

// Same footprint as an action, left unfilled so it reads as "make one"
// rather than as another action sitting in the list.
class AddActionButton final : public QAbstractButton {
public:
    AddActionButton(const QString &title, const QColor &tone, QWidget *parent = nullptr)
        : QAbstractButton(parent), tone_(tone) {
        setText(title);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(38);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (underMouse()) {
            const int radius = themeManager()->Colors().radiusControl;
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor("#222529"));
            painter.drawRoundedRect(rect(), radius, radius);
        }

        const auto icon = MaterialIcon::pixmap(MaterialIcon::Glyph::Add, tone_, 16);
        const int textWidth = QFontMetrics(font()).horizontalAdvance(text());
        const int left = std::max(12, (width() - textWidth - 22) / 2);
        painter.drawPixmap(left, (height() - 16) / 2, icon);
        painter.setPen(QColor(underMouse() ? "#E8ECF1" : "#A4ABB4"));
        painter.drawText(QRect(left + 22, 0, width() - left - 26, height()),
                         Qt::AlignVCenter | Qt::AlignLeft, text());
    }

    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }

private:
    QColor tone_;
};

struct ActionPresentation {
    QString title;
    QString description;
    QColor tone;
    MaterialIcon::Glyph glyph;
};

ActionPresentation actionPresentation(int action, const QString &viaLabel = {}) {
    if (RouteProfileSimpleEditor::isViaAction(action)) {
        // The name is already the heading; repeating it here only overflows the row.
        return {viaLabel,
                RouteProfileSimpleEditor::tr("Traffic that should leave through this profile instead of the active one."),
                QColor(Cyan), MaterialIcon::Glyph::Public};
    }
    switch (action) {
        case 0:
            return {RouteProfileSimpleEditor::tr("Direct rules"), RouteProfileSimpleEditor::tr("Traffic that should bypass the proxy."), QColor(Green), MaterialIcon::Glyph::Direct};
        case 1:
            return {RouteProfileSimpleEditor::tr("Block rules"), RouteProfileSimpleEditor::tr("Traffic that should be rejected."), QColor(Red), MaterialIcon::Glyph::Block};
        case 3:
            return {RouteProfileSimpleEditor::tr("WARP bypass rules"), RouteProfileSimpleEditor::tr("Traffic that should bypass the WARP outbound."), QColor(Purple), MaterialIcon::Glyph::SwapVertical};
        default:
            return {RouteProfileSimpleEditor::tr("Proxy rules"), RouteProfileSimpleEditor::tr("Traffic that should be routed through a proxy outbound."), QColor(Blue), MaterialIcon::Glyph::Shield};
    }
}

QString rulePrefix(const QString &rule) {
    return rule.left(rule.indexOf(':'));
}

QString ruleValue(const QString &rule) {
    return rule.mid(rule.indexOf(':') + 1);
}

QString ruleDisplayValue(const QString &rule) {
    const QString value = ruleValue(rule);
    // By either separator: a profile made on Windows is read on Linux too, where QFileInfo keeps the whole path.
    if (rule.startsWith("processPath:")) return value.mid(qMax(value.lastIndexOf(QLatin1Char('/')), value.lastIndexOf(QLatin1Char('\\'))) + 1);
    if (rule.startsWith("ruleset:")) {
        for (const auto &prefix: {QStringLiteral("geosite-"), QStringLiteral("geoip-")})
            if (value.startsWith(prefix)) return value.mid(prefix.size());
    }
    return value;
}

QIcon iconForRule(const QString &rule, MaterialIcon::Glyph fallback, const QColor &tone) {
    if (rule.startsWith("processPath:")) {
        const QFileInfo info(ruleValue(rule));
        if (info.exists()) {
            QFileIconProvider provider;
            const QIcon icon = provider.icon(info);
            if (!icon.isNull()) return icon;
        }
    }
    return MaterialIcon::icon(fallback, tone, 16);
}

class RuleChip final : public QAbstractButton {
public:
    RuleChip(const QString &rule, const QIcon &icon, bool removable, QWidget *parent = nullptr)
        : QAbstractButton(parent), rule_(rule), icon_(icon), removable_(removable) {
        setCursor(removable ? Qt::PointingHandCursor : Qt::ArrowCursor);
        setToolTip(removable ? rule + QLatin1Char('\n') + RouteProfileSimpleEditor::tr("Click to remove. Drag onto another action, or right-click, to move it.") : rule);
        // Fixed would clamp the chip back to its own hint and break the columns.
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        setFixedHeight(32);
    }

    QSize sizeHint() const override {
        return {QFontMetrics(font()).horizontalAdvance(ruleDisplayValue(rule_)) + (removable_ ? 66 : 46), 32};
    }

    void setIcon(const QIcon &icon) {
        icon_ = icon;
        update();
    }

protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) pressPos_ = event->position().toPoint();
        QAbstractButton::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if (!removable_ || !(event->buttons() & Qt::LeftButton) ||
            (event->position().toPoint() - pressPos_).manhattanLength() < QApplication::startDragDistance()) {
            QAbstractButton::mouseMoveEvent(event);
            return;
        }
        auto *mime = new QMimeData;
        mime->setData(kRuleMime, rule_.toUtf8());
        auto *drag = new QDrag(this);
        drag->setMimeData(mime);
        QPixmap image(size() * devicePixelRatioF());
        image.setDevicePixelRatio(devicePixelRatioF());
        image.fill(Qt::transparent);
        render(&image, {}, {}, QWidget::DrawChildren);
        drag->setPixmap(image);
        drag->setHotSpot(pressPos_);
        // The release goes to the drag, so the press must not linger and fire a remove later.
        setDown(false);
        drag->exec(Qt::MoveAction);
    }

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QColor border("#343941");
        QColor fill("#222529");
        if (rule_.startsWith("processName:") || rule_.startsWith("processPath:")) {
            border = QColor("#263C55");
            fill = QColor("#1B2634");
        } else if (rule_.startsWith("ruleset:")) {
            border = QColor(rule_.contains("geoip-", Qt::CaseInsensitive) ? "#46402E" : "#3C3657");
            fill = QColor(rule_.contains("geoip-", Qt::CaseInsensitive) ? "#25231D" : "#222034");
        } else if (rule_.startsWith("ip:")) {
            border = QColor("#46402E");
            fill = QColor("#25231D");
        } else if (rule_.startsWith("suffix:") || rule_.startsWith("keyword:") || rule_.startsWith("regex:")) {
            border = QColor("#2B3F4A");
            fill = QColor("#1A242A");
        }
        // Filled, never outlined: a chip sits inside a card that already has the one frame.
        const int radius = themeManager()->Colors().radiusControl;
        painter.setPen(Qt::NoPen);
        painter.setBrush(underMouse() && removable_ ? border : fill);
        painter.drawRoundedRect(rect(), radius, radius);
        painter.drawPixmap(10, (height() - 17) / 2, icon_.pixmap(17, 17));
        painter.setPen(QColor("#E5E8EB"));
        const QRect textArea(35, 0, width() - (removable_ ? 56 : 45), height());
        painter.drawText(textArea, Qt::AlignVCenter | Qt::AlignLeft,
                         painter.fontMetrics().elidedText(ruleDisplayValue(rule_), Qt::ElideRight, textArea.width()));
        if (removable_) {
            painter.setPen(QColor("#A4ABB4"));
            painter.drawText(QRect(width() - 28, 0, 18, height()), Qt::AlignCenter, QStringLiteral("×"));
        }
    }

private:
    QString rule_;
    QIcon icon_;
    bool removable_;
    QPoint pressPos_;
};

constexpr int kChipPreviewLimit = 24;

class RuleCard final : public QFrame {
public:
    RuleCard(const QString &title, const QString &subtitle, MaterialIcon::Glyph glyph, const QColor &tone,
             const QStringList &rules, bool expanded, const std::function<void(const QString &)> &remove,
             const std::function<void()> &add, const QString &addLabel,
             const std::function<void(const QString &, const QPoint &)> &menu, int total, QWidget *parent = nullptr)
        : QFrame(parent), glyph_(glyph), tone_(tone), rules_(rules), remove_(remove), menu_(menu), filtered_(total != rules.size()) {
        setObjectName("routeRuleCard");
        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(14, 12, 14, 12);
        root->setSpacing(8);

        auto *heading = new QHBoxLayout;
        auto *icon = new QLabel(this);
        icon->setPixmap(MaterialIcon::pixmap(glyph, tone, 18));
        icon->setFixedSize(22, 22);
        heading->addWidget(icon);
        auto *titles = new QVBoxLayout;
        titles->setSpacing(1);
        auto *titleRow = new QHBoxLayout;
        auto *titleLabel = new QLabel(title, this);
        titleLabel->setObjectName("routeSectionTitle");
        titleRow->addWidget(titleLabel);
        // While a search narrows the card, the count says how much of it is showing.
        auto *count = new QLabel(filtered_ ? QStringLiteral("%1 / %2").arg(rules.size()).arg(total) : QString::number(rules.size()), this);
        count->setObjectName("routeCountPill");
        titleRow->addWidget(count);
        titleRow->addStretch();
        titles->addLayout(titleRow);
        auto *subtitleLabel = new QLabel(subtitle, this);
        subtitleLabel->setObjectName("routeMuted");
        titles->addWidget(subtitleLabel);
        heading->addLayout(titles, 1);
        if (add) {
            auto *addButton = new QPushButton(addLabel, this);
            addButton->setObjectName("routeCardAddButton");
            QObject::connect(addButton, &QPushButton::clicked, this, [add] { add(); });
            heading->addWidget(addButton);
        }
        auto *expand = new QToolButton(this);
        expand->setObjectName("routeIconButton");
        expand->setCheckable(true);
        expand->setChecked(expanded);
        expand->setIcon(MaterialIcon::icon(expanded ? MaterialIcon::Glyph::ChevronDown : MaterialIcon::Glyph::ChevronRight,
                                           QColor(Muted), 18));
        heading->addWidget(expand);
        root->addLayout(heading);

        details_ = new QWidget(this);
        details_->setObjectName("routeTransparent");
        chips_ = new FlowLayout(details_, 8, 6);
        chips_->setContentsMargins(32, 2, 0, 0);
        rebuildChips();
        details_->setVisible(expanded);
        subtitleLabel->setVisible(expanded);
        root->addWidget(details_);
        QObject::connect(expand, &QToolButton::toggled, this, [this, subtitleLabel, expand](bool show) {
            details_->setVisible(show);
            subtitleLabel->setVisible(show);
            expand->setIcon(MaterialIcon::icon(show ? MaterialIcon::Glyph::ChevronDown : MaterialIcon::Glyph::ChevronRight,
                                               QColor(Muted), 18));
        });
    }

private:
    void rebuildChips() {
        while (QLayoutItem *item = chips_->takeAt(0)) {
            if (QWidget *widget = item->widget()) widget->deleteLater();
            delete item;
        }
        QStringList matching = rules_;
        std::sort(matching.begin(), matching.end(), [](const QString &left, const QString &right) {
            const QString leftKind = rulePrefix(left);
            const QString rightKind = rulePrefix(right);
            if (leftKind != rightKind) return leftKind < rightKind;
            return ruleDisplayValue(left).compare(ruleDisplayValue(right), Qt::CaseInsensitive) < 0;
        });

        if (matching.isEmpty()) {
            auto *empty = new QLabel(RouteProfileSimpleEditor::tr("No rules added yet."), details_);
            empty->setObjectName("routeEmpty");
            chips_->addWidget(empty);
            return;
        }

        chips_->setUniformColumns(matching.size() > 8, 178, 268);
        const bool folded = !showAll_ && matching.size() > kChipPreviewLimit;
        const int shown = folded ? kChipPreviewLimit : matching.size();
        for (int index = 0; index < shown; ++index) {
            const QString rule = matching.at(index);
            auto *chip = new RuleChip(rule, iconForRule(rule, glyph_, tone_), static_cast<bool>(remove_), details_);
            if (rule.startsWith("processName:")) {
                ApplicationIcons::resolve(ruleValue(rule), chip, [chip](const QIcon &icon) { chip->setIcon(icon); });
            }
            if (remove_) {
                const auto remove = remove_;
                QObject::connect(chip, &QAbstractButton::clicked, chip, [remove, rule] { remove(rule); });
            }
            if (menu_) {
                chip->setContextMenuPolicy(Qt::CustomContextMenu);
                QObject::connect(chip, &QWidget::customContextMenuRequested, chip, [menu = menu_, chip, rule](const QPoint &pos) {
                    menu(rule, chip->mapToGlobal(pos));
                });
            }
            chips_->addWidget(chip);
        }
        if (folded || showAll_) {
            auto *toggle = new QPushButton(folded ? RouteProfileSimpleEditor::tr("+%1 more").arg(matching.size() - shown)
                                                  : RouteProfileSimpleEditor::tr("Show less"),
                                           details_);
            toggle->setObjectName("routeChipMore");
            toggle->setCursor(Qt::PointingHandCursor);
            QObject::connect(toggle, &QPushButton::clicked, this, [this] {
                showAll_ = !showAll_;
                rebuildChips();
            });
            chips_->addWidget(toggle);
        }
    }

    MaterialIcon::Glyph glyph_;
    QColor tone_;
    QStringList rules_;
    std::function<void(const QString &)> remove_;
    std::function<void(const QString &, const QPoint &)> menu_;
    QWidget *details_ = nullptr;
    FlowLayout *chips_ = nullptr;
    bool filtered_ = false;
    bool showAll_ = false;
};

QString ruleKindLabel(const QString &kind) {
    if (kind == QStringLiteral("domain")) return RouteProfileSimpleEditor::tr("domains");
    if (kind == QStringLiteral("suffix")) return RouteProfileSimpleEditor::tr("suffixes");
    if (kind == QStringLiteral("keyword")) return RouteProfileSimpleEditor::tr("keywords");
    if (kind == QStringLiteral("regex")) return RouteProfileSimpleEditor::tr("regexes");
    if (kind == QStringLiteral("ruleset")) return RouteProfileSimpleEditor::tr("rule sets");
    if (kind == QStringLiteral("ip")) return RouteProfileSimpleEditor::tr("addresses");
    return RouteProfileSimpleEditor::tr("processes");
}

QStringList cleanedRules(const QString &rules) {
    QStringList result;
    for (const QString &line: rules.split('\n')) {
        const QString clean = line.trimmed();
        if (!clean.isEmpty() && !result.contains(clean)) result.append(clean);
    }
    return result;
}

} // namespace

RouteProfileSimpleEditor::RouteProfileSimpleEditor(QWidget *parent) : QWidget(parent) {
    setObjectName("routeSimpleEditor");
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    auto *sidebar = new QFrame(this);
    sidebar->setObjectName("routeSidebar");
    sidebar->setFixedWidth(228);
    auto *side = new QVBoxLayout(sidebar);
    side->setContentsMargins(10, 12, 10, 10);
    side->setSpacing(6);
    auto *sideTitle = new QLabel(tr("Routing actions"), sidebar);
    sideTitle->setObjectName("routeSideTitle");
    side->addWidget(sideTitle);
    side->addSpacing(8);

    sidebar_ = sidebar;
    // A subscription can add a lot of actions, so the list scrolls instead of
    // pushing the statistics off the bottom of the column.
    auto *buttonsHost = new QWidget(sidebar);
    sideLayout_ = new QVBoxLayout(buttonsHost);
    sideLayout_->setContentsMargins(0, 0, 0, 0);
    sideLayout_->setSpacing(6);
    sideLayout_->addStretch();
    auto *sideScroll = new QScrollArea(sidebar);
    sideScroll->setObjectName("routeSideScroll");
    sideScroll->setWidget(buttonsHost);
    sideScroll->setWidgetResizable(true);
    sideScroll->setFrameShape(QFrame::NoFrame);
    sideScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sideScroll->viewport()->setAutoFillBackground(false);
    buttonsHost->setAutoFillBackground(false);
    side->addWidget(sideScroll, 1);
    rebuildSidebar();

    addViaButton_ = new AddActionButton(tr("Add profile"), QColor(Cyan), sidebar);
    connect(addViaButton_, &QAbstractButton::clicked, this, &RouteProfileSimpleEditor::addViaBucket);
    addViaButton_->setAcceptDrops(true);
    addViaButton_->installEventFilter(this);
    side->addWidget(addViaButton_);
    side->addSpacing(4);

    auto *stats = new QFrame(sidebar);
    stats->setObjectName("routeStats");
    auto *statsLayout = new QGridLayout(stats);
    statsLayout->setContentsMargins(12, 10, 12, 10);
    auto *statsTitle = new QLabel(tr("Profile statistics"), stats);
    statsTitle->setObjectName("routeSideTitle");
    statsLayout->addWidget(statsTitle, 0, 0, 1, 2);
    auto *totalText = new QLabel(tr("Total rules"), stats);
    totalText->setObjectName("routeMuted");
    statsLayout->addWidget(totalText, 1, 0);
    totalLabel_ = new QLabel("0", stats);
    totalLabel_->setObjectName("routeStatsValue");
    statsLayout->addWidget(totalLabel_, 1, 1, Qt::AlignRight);
    side->addWidget(stats);
    root->addWidget(sidebar);

    auto *content = new QWidget(this);
    content->setObjectName("routeTransparent");
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(8);
    auto *top = new QHBoxLayout;
    auto *headerIcon = new QLabel(content);
    headerIcon->setObjectName("routeHeaderIcon");
    headerIcon->setProperty("routeHeaderIcon", true);
    headerIcon->setFixedSize(26, 26);
    top->addWidget(headerIcon);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(1);
    heading_ = new QLabel(content);
    heading_->setObjectName("routeHeading");
    description_ = new QLabel(content);
    description_->setObjectName("routeMuted");
    titles->addWidget(heading_);
    titles->addWidget(description_);
    top->addLayout(titles, 1);
    auto *ruleOrderButton = new QPushButton(tr("Rule order"), content);
    ruleOrderButton->setObjectName("routeSecondaryButton");
    ruleOrderButton->setIcon(MaterialIcon::icon(MaterialIcon::Glyph::SwapVertical, QColor("#DDE2E7"), 16));
    connect(ruleOrderButton, &QPushButton::clicked, this, &RouteProfileSimpleEditor::advancedEditorRequested);
    top->addWidget(ruleOrderButton);
    // The same menu as a right-click on the sidebar row, for whoever never right-clicks.
    auto *actionMenuButton = new QToolButton(content);
    actionMenuButton->setObjectName("routeIconButton");
    actionMenuButton->setProperty("routeActionMenu", true);
    actionMenuButton->setCursor(Qt::PointingHandCursor);
    actionMenuButton->setIcon(MaterialIcon::icon(MaterialIcon::Glyph::More, QColor("#DDE2E7"), 18));
    actionMenuButton->setToolTip(tr("Move these rules to another action, or change the profile they leave through."));
    actionMenuButton->setFixedSize(34, 34);
    connect(actionMenuButton, &QToolButton::clicked, this, [this, actionMenuButton] { showActionMenu(selectedAction_, {}, actionMenuButton); });
    top->addWidget(actionMenuButton);
    contentLayout->addLayout(top);

    omnibox_ = new RuleOmnibox(content);
    omnibox_->findExisting = [this](const QString &needle) { return findRules(needle); };
    connect(omnibox_, &RuleOmnibox::rulesChosen, this, &RouteProfileSimpleEditor::addRules);
    // Shown where it lives: its action, with the cards still narrowed to what was typed.
    connect(omnibox_, &RuleOmnibox::foundChosen, this, [this](const QString &, int action) {
        if (action != selectedAction_) selectAction(action);
    });
    // After a pause, so each keystroke of a word does not lay the cards out anew.
    auto *filterPause = new QTimer(this);
    filterPause->setSingleShot(true);
    filterPause->setInterval(120);
    connect(filterPause, &QTimer::timeout, this, [this] {
        const QString typed = omnibox_->text();
        // A pasted list is being added, not looked for.
        const QString wanted = typed.contains(QLatin1Char(',')) ? QString() : typed.mid(typed.indexOf(QLatin1Char(':')) + 1).trimmed();
        if (wanted == filter_) return;
        filter_ = wanted;
        rebuild();
    });
    connect(omnibox_, &RuleOmnibox::filterChanged, filterPause, qOverload<>(&QTimer::start));
    contentLayout->addWidget(omnibox_);

    auto *quick = new QFrame(content);
    quick->setObjectName("routeRuleCard");
    auto *quickRoot = new QVBoxLayout(quick);
    quickRoot->setContentsMargins(14, 12, 14, 12);
    quickRoot->setSpacing(8);
    auto *quickHeading = new QHBoxLayout;
    auto *quickIcon = new QLabel(quick);
    quickIcon->setPixmap(MaterialIcon::pixmap(MaterialIcon::Glyph::Bolt, QColor(Blue), 18));
    quickIcon->setFixedSize(22, 22);
    quickHeading->addWidget(quickIcon);
    auto *quickTitles = new QVBoxLayout;
    quickTitles->setSpacing(1);
    auto *quickHeadingTitle = new QLabel(tr("Quick options"), quick);
    quickHeadingTitle->setObjectName("routeSectionTitle");
    auto *quickHeadingSubtitle = new QLabel(tr("Common routing behavior."), quick);
    quickHeadingSubtitle->setObjectName("routeMuted");
    quickTitles->addWidget(quickHeadingTitle);
    quickTitles->addWidget(quickHeadingSubtitle);
    quickHeading->addLayout(quickTitles, 1);
    auto *quickExpander = new QToolButton(quick);
    quickExpander->setObjectName("routeIconButton");
    quickExpander->setCheckable(true);
    quickExpander->setChecked(true);
    quickExpander->setIcon(MaterialIcon::icon(MaterialIcon::Glyph::ChevronDown, QColor(Muted), 18));
    quickHeading->addWidget(quickExpander);
    quickRoot->addLayout(quickHeading);

    auto *quickDetails = new QWidget(quick);
    quickDetails->setObjectName("routeTransparent");
    auto *quickLayout = new QHBoxLayout(quickDetails);
    quickLayout->setContentsMargins(32, 2, 0, 0);
    quickLayout->setSpacing(10);
    auto *quickToggle = new ThronedToggle(false, quickDetails);
    localProxyToggle_ = quickToggle;
    quickLayout->addWidget(quickToggle, 0, Qt::AlignVCenter);
    auto *quickCopy = new QVBoxLayout;
    quickCopy->setSpacing(1);
    auto *quickTitle = new QLabel(tr("Route local proxy traffic through proxy"), quickDetails);
    quickTitle->setObjectName("routeSectionTitle");
    auto *quickSubtitle = new QLabel(tr("Also route mixed-in and socks-in traffic through this outbound."), quickDetails);
    quickSubtitle->setObjectName("routeMuted");
    quickCopy->addWidget(quickTitle);
    quickCopy->addWidget(quickSubtitle);
    quickLayout->addLayout(quickCopy, 1);
    connect(quickToggle, &QAbstractButton::toggled, this, [this](bool enabled) {
        localProxyTrafficEnabled_ = enabled;
        emit localProxyTrafficChanged(enabled);
    });
    quickRoot->addWidget(quickDetails);
    connect(quickExpander, &QToolButton::toggled, quick, [quickDetails, quickHeadingSubtitle, quickExpander](bool show) {
        quickDetails->setVisible(show);
        quickHeadingSubtitle->setVisible(show);
        quickExpander->setIcon(MaterialIcon::icon(show ? MaterialIcon::Glyph::ChevronDown : MaterialIcon::Glyph::ChevronRight,
                                                  QColor(Muted), 18));
    });
    quickOptionsCard_ = quick;

    auto *scroll = new QScrollArea(content);
    scroll->setObjectName("routeCardsScroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *cards = new QWidget(scroll);
    cards->setObjectName("routeTransparent");
    cardsLayout_ = new QVBoxLayout(cards);
    cardsLayout_->setContentsMargins(0, 0, 0, 0);
    cardsLayout_->setSpacing(9);
    cardsLayout_->addWidget(quickOptionsCard_);
    cardsLayout_->addStretch();
    scroll->setWidget(cards);
    contentLayout->addWidget(scroll, 1);
    root->addWidget(content, 1);

    themeManager()->RegisterStyle(this, QStringLiteral(R"(
#routeSimpleEditor, #routeTransparent, QScrollArea#routeCardsScroll, QScrollArea#routeCardsScroll > QWidget > QWidget {
    background: transparent;
}
QFrame#routeSidebar, QFrame#routeRuleCard {
    background: #171B21;
    border: 1px solid #2F3136;
    border-radius: %RADIUS_PANEL%px;
}
QFrame#routeStats { background: #222529; border: none; border-radius: %RADIUS_CONTROL%px; }
QLabel#routeSideTitle, QLabel#routeSectionTitle { color: #F1F3F5; font-weight: 600; }
QLabel#routeHeading { color: #F1F3F5; font-size: 17px; font-weight: 500; min-height: 26px; }
QScrollArea#routeSideScroll, QScrollArea#routeSideScroll > QWidget > QWidget { background: transparent; }
QLabel#routeMuted { color: #A4ABB4; font-size: 13px; }
QLabel#routeEmpty { color: #747C86; font-size: 13px; font-style: italic; }
QLabel#routeWarning { color: #E8B455; font-size: 13px; }
QLabel#routeStatsValue { color: #F1F3F5; font-weight: 700; }
QLabel#routeCountPill {
    color: #DDE2E7; background: #272C33; border: none; border-radius: %RADIUS_PILL%px;
    padding: 2px 8px; margin-left: 4px;
}
QToolButton#routeIconButton { background: transparent; border: none; padding: 3px; }
QToolButton#routeIconButton:hover { background: #22272E; border-radius: %RADIUS_ITEM%px; }
QToolButton#routeChip {
    color: #E5E8EB; background: #222529; border: none;
    border-radius: %RADIUS_CONTROL%px; padding: 7px 10px;
}
QToolButton#routeChip:hover { background: #292E35; }
QPushButton#routeCardAddButton {
    color: #DDE2E7; background: #222529; border: none;
    border-radius: %RADIUS_CONTROL%px; padding: 7px 11px;
}
QPushButton#routeCardAddButton:hover { background: #292E35; }
QLineEdit#routeCardFilter {
    color: #E5E8EB; background: #171B21; border: 1px solid #2F3136;
    border-radius: %RADIUS_CONTROL%px; padding: 5px 8px 5px 4px; font-size: 13px;
}
QLineEdit#routeCardFilter:focus { border-color: #237AE9; }
QPushButton#routeChipMore {
    color: #9CC7FF; background: #1B2634; border: none;
    border-radius: %RADIUS_CONTROL%px; padding: 8px 13px; min-height: 18px;
}
QPushButton#routeChipMore:hover { color: #C3DEFF; }
QPushButton#routePrimaryButton {
    color: white; background: #237AE9; border: none;
    border-radius: %RADIUS_CONTROL%px; padding: 9px 15px; font-weight: 600;
}
QPushButton#routePrimaryButton:hover { background: #2F86F1; }
QPushButton#routeSecondaryButton {
    color: #E1E4E8; background: #222529; border: none;
    border-radius: %RADIUS_CONTROL%px; padding: 8px 12px;
}
QPushButton#routeSecondaryButton:hover { background: #292E35; }
)"));

    selectAction(2);
}

QString RouteProfileSimpleEditor::dialogStyleSheet() {
    return QStringLiteral(R"(
QDialog#routeProfileEditor {
    background: #1B1E23; color: #F1F3F5;
    font-size: %BASE_FONT_PX%px;
}
QDialog#routeProfileEditor QWidget#routeBody { background: #1B1E23; }
/* Unscoped so every dialog that installs this sheet gets the same chrome. */
QFrame#titleBar {
    background: #1B1E23; border: none; border-bottom: 1px solid #2F3136;
}
QLabel#titleBrand { font-size: 18px; font-weight: 700; }
QLabel#titleContext { color: #D8DCE1; font-size: 14px; font-weight: 650; }
QFrame#vSeparator { background: #2F3136; border: none; }
QFrame#titleBar QToolButton {
    color: #F1F3F5; background: transparent; border: none;
}
QFrame#titleBar QToolButton:hover { background: #292D33; }
QFrame#titleBar QToolButton#titleClose:hover { background: #C42B35; }
QDialog#routeProfileEditor QFrame#routeFieldBox { background: transparent; border: none; }
QDialog#routeProfileEditor QGroupBox#generalBox {
    background: #171B21; border: 1px solid #2F3136; border-radius: %RADIUS_PANEL%px;
}
QFrame#routeProfileHeader { background: transparent; border: none; }
QDialog#routeProfileEditor QGroupBox#generalBox { margin: 0; }
QDialog#routeProfileEditor QGroupBox#generalBox QLabel,
QDialog#routeProfileEditor QLabel#routeFieldLabel { color: #A4ABB4; font-size: 13px; }
QDialog#routeProfileEditor QLineEdit, QDialog#routeProfileEditor QComboBox,
QDialog#routeProfileEditor QPlainTextEdit, QDialog#routeProfileEditor QTextEdit,
QDialog#routeProfileEditor QTextBrowser, QDialog#routeProfileEditor QListWidget,
QDialog#routeProfileEditor QTableView {
    color: #F1F3F5; background: #171B21; border: 1px solid #2F3136;
    border-radius: %RADIUS_CONTROL%px; padding: 6px 9px; selection-background-color: #237AE9;
}
QDialog#routeProfileEditor QComboBox { padding-right: 26px; }
QDialog#routeProfileEditor QComboBox#def_out { padding-right: 34px; }
/* Styling the box takes the arrow away from the platform style, so it has to be
   supplied here or Qt falls back to a bevelled Windows 95 drop-down button. */
QDialog#routeProfileEditor QComboBox::drop-down {
    subcontrol-origin: padding; subcontrol-position: center right;
    width: 24px; border: none; background: transparent;
}
QDialog#routeProfileEditor QComboBox#def_out::drop-down { width: 30px; }
QDialog#routeProfileEditor QComboBox::down-arrow {
    image: url("%CHEVRON_DOWN%"); width: 14px; height: 14px;
}
QDialog#routeProfileEditor QLineEdit:focus, QDialog#routeProfileEditor QComboBox:focus,
QDialog#routeProfileEditor QPlainTextEdit:focus, QDialog#routeProfileEditor QTextEdit:focus,
QDialog#routeProfileEditor QTableView:focus {
    border-color: #237AE9;
}
QDialog#routeProfileEditor QTabWidget::pane { border: none; background: transparent; }
QDialog#routeProfileEditor QTabWidget#routeModeStack,
QDialog#routeProfileEditor QTabWidget#routeModeStack > QWidget > QWidget { background: transparent; }
QDialog#routeProfileEditor QTabBar { background: transparent; qproperty-drawBase: 0; }
QDialog#routeProfileEditor QTabBar::tab {
    color: #A4ABB4; background: #171B21; border: 1px solid #2F3136;
    padding: 7px 24px; min-width: 78px;
}
QDialog#routeProfileEditor QTabBar::tab:first { border-top-left-radius: %RADIUS_CONTROL%px; border-bottom-left-radius: %RADIUS_CONTROL%px; }
QDialog#routeProfileEditor QTabBar::tab:last { border-top-right-radius: %RADIUS_CONTROL%px; border-bottom-right-radius: %RADIUS_CONTROL%px; }
QDialog#routeProfileEditor QTabBar::tab:selected { color: white; background: #237AE9; border-color: #3187F3; }
QDialog#routeProfileEditor QTabBar#routeModeTabs {
    background: #171B21; border: 1px solid #2F3136; border-radius: %RADIUS_CONTROL%px;
}
QDialog#routeProfileEditor QTabBar#routeModeTabs::tab {
    background: transparent; border: none; color: #A4ABB4;
    min-width: 92px; min-height: 28px; margin: 3px 1px; padding: 0 4px;
}
QDialog#routeProfileEditor QTabBar#routeModeTabs::tab:first { margin-left: 3px; }
QDialog#routeProfileEditor QTabBar#routeModeTabs::tab:last { margin-right: 3px; }
QDialog#routeProfileEditor QTabBar#routeModeTabs::tab:selected {
    background: #237AE9; border: none; border-radius: %RADIUS_ITEM%px; color: white;
}
QDialog#routeProfileEditor QTabBar#applicationPickerTabs::tab {
    border-radius: %RADIUS_CONTROL%px; margin-right: 6px; padding: 7px 16px; min-width: 118px;
}
QDialog#routeProfileEditor QHeaderView::section {
    color: #A4ABB4; background: #171B21; border: none; border-bottom: 1px solid #2F3136;
    padding: 7px 9px; font-weight: 600;
}
QDialog#routeProfileEditor QTableView::item { border: none; padding: 4px 7px; }
QDialog#routeProfileEditor QTableView::item:selected { color: white; background: #193E69; }
QDialog#routeProfileEditor QHeaderView::down-arrow,
QDialog#routeProfileEditor QHeaderView::up-arrow { margin-top: 4px; }
QDialog#routeProfileEditor QPushButton#applicationPickerReload { padding: 5px 12px; min-width: 78px; }
QDialog#routeProfileEditor QDialogButtonBox QPushButton,
QDialog#routeProfileEditor QPushButton#routeSecondaryButton {
    color: #F1F3F5; background: #222529; border: none;
    border-radius: %RADIUS_CONTROL%px; padding: 9px 25px; min-width: 92px;
}
QDialog#routeProfileEditor QDialogButtonBox QPushButton:hover,
QDialog#routeProfileEditor QPushButton#routeSecondaryButton:hover { background: #292E35; }
QDialog#routeProfileEditor QPushButton#routeSaveButton {
    color: white; background: #237AE9; border: none;
    border-radius: %RADIUS_CONTROL%px; padding: 9px 25px; min-width: 112px; font-weight: 600;
}
QDialog#routeProfileEditor QPushButton#routeSaveButton:hover { background: #2F86F1; }
QDialog#routeProfileEditor QScrollBar:vertical {
    background: transparent; width: 11px; margin: 2px 1px;
}
QDialog#routeProfileEditor QScrollBar::handle:vertical {
    background: #3A424D; min-height: 34px; border-radius: 4px; margin: 2px 1px;
}
QDialog#routeProfileEditor QScrollBar::handle:vertical:hover { background: #4B5663; }
QDialog#routeProfileEditor QScrollBar::add-line:vertical,
QDialog#routeProfileEditor QScrollBar::sub-line:vertical { height: 0; background: transparent; }
QDialog#routeProfileEditor QScrollBar::add-page:vertical,
QDialog#routeProfileEditor QScrollBar::sub-page:vertical { background: transparent; }
QDialog#routeProfileEditor QScrollBar:horizontal {
    background: transparent; height: 11px; margin: 1px 2px;
}
QDialog#routeProfileEditor QScrollBar::handle:horizontal {
    background: #3A424D; min-width: 34px; border-radius: 4px; margin: 1px 2px;
}
QDialog#routeProfileEditor QScrollBar::handle:horizontal:hover { background: #4B5663; }
QDialog#routeProfileEditor QScrollBar::add-line:horizontal,
QDialog#routeProfileEditor QScrollBar::sub-line:horizontal { width: 0; background: transparent; }
QDialog#routeProfileEditor QScrollBar::add-page:horizontal,
QDialog#routeProfileEditor QScrollBar::sub-page:horizontal { background: transparent; }
QDialog#routeProfileEditor QWidget#routeAdvancedHost,
QDialog#routeProfileEditor QWidget#routeAdvancedSummaryHost,
QDialog#routeProfileEditor QWidget#routeAdvancedSummary,
QDialog#routeProfileEditor QWidget#routeAdvancedDetail,
QDialog#routeProfileEditor QStackedWidget#routeAdvancedStack,
QDialog#routeProfileEditor QScrollArea#routeAdvancedScroll { background: transparent; border: none; }
QDialog#routeProfileEditor QFrame#routeAdvancedSidebar {
    background: #171B21; border: 1px solid #2F3136; border-radius: %RADIUS_PANEL%px;
}
QDialog#routeProfileEditor QFrame#routeAdvancedStats {
    background: #222529; border: none; border-radius: %RADIUS_CONTROL%px;
}
QDialog#routeProfileEditor QLabel#routeSideTitle { color: #F1F3F5; font-weight: 650; }
QDialog#routeProfileEditor QLabel#routeStatsValue { color: #F1F3F5; font-weight: 700; }
QDialog#routeProfileEditor QLabel#routeAdvancedHero {
    color: #F1F3F5; font-size: 18px; font-weight: 700;
}
QDialog#routeProfileEditor QFrame#routeAdvancedNotice,
QDialog#routeProfileEditor QFrame#routeFallbackCard,
QDialog#routeProfileEditor QFrame#routeOrderedRule {
    background: #171B21; border: 1px solid #2F3136; border-radius: %RADIUS_PANEL%px;
}
QDialog#routeProfileEditor QFrame#routeOrderedRule:hover { border-color: #45505C; }
QDialog#routeProfileEditor QLabel#routeDragHandle { color: #617181; font-size: 16px; }
QDialog#routeProfileEditor QLabel#routePriorityPill {
    color: #DDE7F0; background: #252B33; border: none; border-radius: %RADIUS_PILL%px;
    font-weight: 700;
}
QDialog#routeProfileEditor QLabel#routeOrderedTitle { color: #F1F3F5; font-weight: 700; }
QDialog#routeProfileEditor QLabel#routeActionPill,
QDialog#routeProfileEditor QLabel#routeConditionPill {
    color: #CFE6FF; background: #193452; border: none;
    border-radius: %RADIUS_PILL%px; padding: 5px 10px;
}
QDialog#routeProfileEditor QLabel#routeActionPill { font-weight: 700; }
QDialog#routeProfileEditor QLabel#routeActionPill[tone="green"],
QDialog#routeProfileEditor QLabel#routeConditionPill[tone="green"] {
    color: #BDF7D6; background: #17392A;
}
QDialog#routeProfileEditor QLabel#routeActionPill[tone="red"],
QDialog#routeProfileEditor QLabel#routeConditionPill[tone="red"] {
    color: #FFD0D4; background: #402126;
}
QDialog#routeProfileEditor QLabel#routeActionPill[tone="purple"],
QDialog#routeProfileEditor QLabel#routeConditionPill[tone="purple"] {
    color: #E2D1FF; background: #2B2142;
}
QDialog#routeProfileEditor QLabel#routeActionPill[tone="cyan"],
QDialog#routeProfileEditor QLabel#routeConditionPill[tone="cyan"] {
    color: #C9F4FF; background: #173744;
}
QDialog#routeProfileEditor QToolButton#routeAdvancedIconButton {
    background: #222529; border: none; border-radius: %RADIUS_CONTROL%px; padding: 7px;
}
QDialog#routeProfileEditor QToolButton#routeAdvancedIconButton:hover { background: #292E35; }
QDialog#routeProfileEditor QToolButton#routeAdvancedIconButton:disabled { background: transparent; }
QDialog#routeProfileEditor QToolButton#routeAdvancedMoreButton {
    background: transparent; border: none; border-radius: %RADIUS_CONTROL%px; padding: 7px;
}
QDialog#routeProfileEditor QToolButton#routeAdvancedMoreButton:hover { background: #292E35; }
/* InstantPopup draws its own arrow next to the glyph, which reads as a second
   icon stuck to the first. */
QDialog#routeProfileEditor QToolButton#routeAdvancedMoreButton::menu-indicator {
    image: none; width: 0; height: 0;
}
/* The per-rule JSON button sits inside a card, so it must not claim the wide
   min-width the dialog's footer buttons use. */
QDialog#routeProfileEditor QPushButton#routeCardJsonButton {
    color: #C6CCD4; background: #222529; border: none;
    border-radius: %RADIUS_CONTROL%px; padding: 7px 12px; min-width: 0;
}
QDialog#routeProfileEditor QPushButton#routeCardJsonButton:hover { background: #292E35; }
/* The per-rule detail page is still the original Qt Designer layout; card
   chrome brings its group boxes, list and buttons in line with the rest. */
QDialog#routeProfileEditor QGroupBox {
    background: #171B21; border: 1px solid #2F3136; border-radius: %RADIUS_PANEL%px;
    margin-top: 9px; padding: 12px 10px 10px 10px; font-weight: 650;
}
QDialog#routeProfileEditor QGroupBox::title {
    subcontrol-origin: margin; subcontrol-position: top left;
    left: 12px; padding: 0 5px; color: #F1F3F5; background: #171B21;
}
QDialog#routeProfileEditor QWidget#routeAdvancedDetail QPushButton {
    color: #E1E4E8; background: #222529; border: none;
    border-radius: %RADIUS_CONTROL%px; padding: 8px 15px; min-width: 82px;
}
QDialog#routeProfileEditor QWidget#routeAdvancedDetail QPushButton:hover { background: #292E35; }
QDialog#routeProfileEditor QListWidget#route_items { padding: 4px; }
QDialog#routeProfileEditor QListWidget#route_items::item {
    padding: 7px 9px; border-radius: %RADIUS_ITEM%px; border: none;
}
QDialog#routeProfileEditor QListWidget#route_items::item:hover { background: #22272E; }
QDialog#routeProfileEditor QListWidget#route_items::item:selected {
    color: white; background: #237AE9;
}
QDialog#routeProfileEditor QTabWidget#rule_attr_tabs::pane {
    background: transparent; border: 1px solid #2F3136; border-radius: %RADIUS_CONTROL%px; top: -1px;
}
QDialog#routeProfileEditor QTabBar#ruleAttrTabBar::tab {
    color: #A4ABB4; background: #222529; border: none;
    border-radius: %RADIUS_CONTROL%px; padding: 6px 13px; margin-right: 4px; min-width: 0;
}
QDialog#routeProfileEditor QTabBar#ruleAttrTabBar::tab:selected { color: white; background: #237AE9; }
QDialog#routeProfileEditor QPushButton#routeLinkButton {
    color: #4DA3FF; background: transparent; border: none; padding: 4px 6px;
}
QDialog#routeProfileEditor QPushButton#routeLinkButton:hover { color: #7BBAFF; text-decoration: underline; }
QDialog#routeProfileEditor QMenu {
    color: #F1F3F5; background: #1B1E23; border: 1px solid #3A4048; border-radius: %RADIUS_CONTROL%px;
    padding: 5px;
}
QDialog#routeProfileEditor QMenu::item { padding: 7px 26px 7px 10px; border-radius: %RADIUS_ITEM%px; }
QDialog#routeProfileEditor QMenu::item:selected { background: #263B55; }
QDialog#routeProfileEditor QMenu::separator { height: 1px; background: #2F3136; margin: 4px 7px; }
)");
}

void RouteProfileSimpleEditor::setRules(int action, const QString &rules) {
    const QStringList cleaned = cleanedRules(rules);
    if (rules_.value(action) == cleaned) return;
    rules_[action] = cleaned;
    updateTotalCount();
    updateActionButtons();
    if (selectedAction_ != action) return;
    if (isVisible())
        rebuild();
    else
        rebuildPending_ = true;
}

void RouteProfileSimpleEditor::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (std::exchange(rebuildPending_, false)) rebuild();
}

QString RouteProfileSimpleEditor::rules(int action) const {
    const QStringList values = rules_.value(action);
    return values.isEmpty() ? QString() : values.join('\n') + '\n';
}

void RouteProfileSimpleEditor::setAdvancedRuleCount(int count) {
    advancedRuleCount_ = count;
    updateTotalCount();
    rebuild();
}

void RouteProfileSimpleEditor::setAdvancedRules(const QStringList &names) {
    advancedRules_.clear();
    for (const QString &name: names) advancedRules_.append(QStringLiteral("raw:") + name);
    advancedRuleCount_ = advancedRules_.size();
    updateTotalCount();
    rebuild();
}

void RouteProfileSimpleEditor::setRuleSetCatalog(const QStringList &names) {
    ruleSetCatalog_ = names;
    ruleSetCatalog_.removeDuplicates();
    ruleSetCatalog_.sort(Qt::CaseInsensitive);
    omnibox_->setRuleSetCatalog(ruleSetCatalog_);
}

void RouteProfileSimpleEditor::setLocalProxyTrafficEnabled(bool enabled) {
    localProxyTrafficEnabled_ = enabled;
    if (localProxyToggle_) {
        const QSignalBlocker blocker(localProxyToggle_);
        localProxyToggle_->setChecked(enabled);
    }
}

QString RouteProfileSimpleEditor::viaLabelFor(int action) const {
    if (!isViaAction(action)) return {};
    const int profileID = viaProfileOf(action);
    for (const auto &[id, label]: viaBuckets_) {
        if (id == profileID) return label;
    }
    return {};
}

void RouteProfileSimpleEditor::selectAction(int action) {
    selectedAction_ = action;
    updateActionButtons();
    rebuild();
}

void RouteProfileSimpleEditor::setViaBuckets(const QList<QPair<int, QString>> &buckets) {
    viaBuckets_ = buckets;
    rebuildSidebar();
    // The selected bucket may have just been removed from under the selection.
    if (isViaAction(selectedAction_) && !actionButtons_.contains(selectedAction_))
        selectAction(2);
    else
        rebuild();
}

void RouteProfileSimpleEditor::setViaCatalog(const QList<QPair<int, QString>> &profiles) {
    viaCatalog_ = profiles;
    rebuildSidebar();
}

void RouteProfileSimpleEditor::rebuildSidebar() {
    if (sideLayout_ == nullptr) return;
    while (QLayoutItem *item = sideLayout_->takeAt(0)) {
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }
    actionButtons_.clear();

    const struct {
        int action;
        const char *title;
        MaterialIcon::Glyph glyph;
        const char *tone;
    } actions[] = {
        {0, QT_TR_NOOP("Direct"), MaterialIcon::Glyph::Direct, Green},
        {2, QT_TR_NOOP("Proxy"), MaterialIcon::Glyph::Shield, Blue},
        {1, QT_TR_NOOP("Block"), MaterialIcon::Glyph::Block, Red},
        {3, QT_TR_NOOP("WARP bypass"), MaterialIcon::Glyph::SwapVertical, Purple},
    };
    for (const auto &item: actions) {
        auto *button = new ActionButton(item.glyph, tr(item.title), QColor(item.tone), sidebar_);
        actionButtons_[item.action] = button;
        connect(button, &QAbstractButton::clicked, this, [this, action = item.action] { selectAction(action); });
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(button, &QWidget::customContextMenuRequested, this, [this, button, action = item.action](const QPoint &pos) {
            showActionMenu(action, button->mapToGlobal(pos));
        });
        button->setAcceptDrops(true);
        button->installEventFilter(this);
        sideLayout_->addWidget(button);
    }

    if (!viaBuckets_.isEmpty()) {
        auto *divider = new QFrame(sidebar_);
        divider->setObjectName("routeSidebarDivider");
        divider->setFixedHeight(1);
        sideLayout_->addWidget(divider);
    }
    for (const auto &[profileID, label]: viaBuckets_) {
        const int action = viaAction(profileID);
        auto *button = new ActionButton(MaterialIcon::Glyph::Public, label, QColor(Cyan), sidebar_);
        button->setScrollsWhenTooLong(true);
        button->setToolTip(tr("Rules here leave through %1. Right-click to change the profile, move or remove the rules.").arg(label));
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        actionButtons_[action] = button;
        connect(button, &QAbstractButton::clicked, this, [this, action] { selectAction(action); });
        connect(button, &QWidget::customContextMenuRequested, this, [this, button, action](const QPoint &pos) {
            showActionMenu(action, button->mapToGlobal(pos));
        });
        button->setAcceptDrops(true);
        button->installEventFilter(this);
        sideLayout_->addWidget(button);
    }

    sideLayout_->addStretch();
    updateActionButtons();
}

void RouteProfileSimpleEditor::addViaBucket() {
    createViaBucket();
}

int RouteProfileSimpleEditor::createViaBucket() {
    QList<QPair<int, QString>> available;
    for (const auto &entry: viaCatalog_) {
        const bool taken = std::any_of(viaBuckets_.begin(), viaBuckets_.end(),
                                       [&entry](const auto &b) { return b.first == entry.first; });
        if (!taken) available << entry;
    }
    if (available.isEmpty()) {
        QMessageBox::information(this, tr("Add profile"),
                                 tr("Every profile already has an action here."));
        return -1;
    }

    QStringList labels;
    labels.reserve(available.size());
    for (const auto &[id, label]: available) labels << label;
    bool picked = false;
    const auto choice = QInputDialog::getItem(this, tr("Add profile"),
                                              tr("Rules in the new action leave through this profile:"),
                                              labels, 0, false, &picked);
    if (!picked) return -1;
    const int index = static_cast<int>(labels.indexOf(QStringView(choice)));
    if (index < 0) return -1;
    // The owner pushes the new bucket back synchronously, so the action exists once this returns.
    emit viaBucketAdded(available[index].first);
    return viaAction(available[index].first);
}

void RouteProfileSimpleEditor::updateActionButtons() {
    for (auto it = actionButtons_.begin(); it != actionButtons_.end(); ++it) {
        it.value()->setChecked(it.key() == selectedAction_);
        if (auto *button = dynamic_cast<ActionButton *>(it.value())) button->setCount(rules_.value(it.key()).size());
    }
}

void RouteProfileSimpleEditor::rebuild() {
    while (cardsLayout_->count() > 2) {
        QLayoutItem *item = cardsLayout_->takeAt(1);
        if (QWidget *old = item->widget()) {
            // Hidden at once: a deferred delete asked for inside a show before the event loop runs is never carried out.
            old->hide();
            old->deleteLater();
        }
        delete item;
    }
    const auto presentation = actionPresentation(selectedAction_, viaLabelFor(selectedAction_));
    heading_->setText(presentation.title);
    description_->setText(presentation.description);
    if (auto *icon = findChild<QLabel *>("routeHeaderIcon"))
        icon->setPixmap(MaterialIcon::pixmap(presentation.glyph, presentation.tone, 24));

    // The search field narrows every category at once; the count on each card says how much of it is left.
    const bool searching = filter_.size() >= 2;
    quickOptionsCard_->setVisible(selectedAction_ == 2 && !searching);
    const auto matches = [this](const QString &rule) {
        return ruleDisplayValue(rule).contains(filter_, Qt::CaseInsensitive) || ruleValue(rule).contains(filter_, Qt::CaseInsensitive);
    };
    struct Category {
        QStringList shown;
        int total = 0;
    };
    Category applications;
    Category domains;
    Category ruleSets;
    Category network;
    for (const QString &rule: rules_.value(selectedAction_)) {
        const QString prefix = rulePrefix(rule);
        Category &category = prefix == "processName" || prefix == "processPath"                                ? applications
                             : prefix == "ip" || (prefix == "ruleset" && ruleValue(rule).startsWith("geoip-")) ? network
                             : prefix == "ruleset"                                                             ? ruleSets
                                                                                                               : domains;
        ++category.total;
        if (!searching || matches(rule)) category.shown.append(rule);
    }
    const auto remove = [this](const QString &rule) { removeRule(rule); };
    const auto menu = [this](const QString &rule, const QPoint &pos) { showRuleMenu(rule, pos); };
    const auto addCard = [this, searching, remove, menu](const QString &title, const QString &subtitle, MaterialIcon::Glyph glyph, const char *tone,
                                                         const Category &category, bool expanded, const std::function<void()> &add, const QString &addLabel) {
        // A category the search leaves empty only pushes the matches down.
        if (searching && category.shown.isEmpty()) return;
        cardsLayout_->insertWidget(cardsLayout_->count() - 1,
                                   new RuleCard(title, subtitle, glyph, QColor(tone), category.shown, expanded || searching, remove, add, addLabel, menu, category.total, this));
    };
    addCard(tr("Applications"), tr("All traffic of these programs."), MaterialIcon::Glyph::Apps, Blue, applications, true, [this] { addApplicationRules(); }, tr("Choose…"));
    addCard(tr("Sites"), tr("Domains, with their subdomains or exact."), MaterialIcon::Glyph::Public, Cyan, domains, true, {}, {});
    addCard(tr("Ready-made sets"), tr("Maintained lists of whole services."), MaterialIcon::Glyph::List, Purple, ruleSets, true, [this] { pickRuleSets(); }, tr("Catalog…"));
    addCard(tr("IP addresses"), tr("Destination addresses, ranges and GeoIP lists."), MaterialIcon::Glyph::Process, Green, network, true, {}, {});
    if (searching) {
        if (applications.shown.isEmpty() && domains.shown.isEmpty() && ruleSets.shown.isEmpty() && network.shown.isEmpty()) {
            auto *none = new QLabel(tr("Nothing in this list matches \"%1\".").arg(filter_), this);
            none->setObjectName("routeEmpty");
            none->setContentsMargins(4, 6, 4, 6);
            cardsLayout_->insertWidget(cardsLayout_->count() - 1, none);
        }
        return;
    }
    cardsLayout_->insertWidget(cardsLayout_->count() - 1,
                               new RuleCard(tr("Advanced / raw rules"), tr("Ordered conditions, exact priority, and lossless JSON."), MaterialIcon::Glyph::List, QColor(Cyan), advancedRules_, false, {}, [this] { emit advancedEditorRequested(); }, tr("Open"), {}, static_cast<int>(advancedRules_.size()), this));
}

QList<RuleOmnibox::Found> RouteProfileSimpleEditor::findRules(const QString &needle) const {
    QList<RuleOmnibox::Found> exact;
    QList<RuleOmnibox::Found> partial;
    QList<int> order{selectedAction_};
    for (const int action: {0, 2, 1, 3}) {
        if (!order.contains(action)) order << action;
    }
    for (const auto &[profileID, label]: viaBuckets_) {
        if (!order.contains(viaAction(profileID))) order << viaAction(profileID);
    }
    for (const int action: std::as_const(order)) {
        const QString title = isViaAction(action) ? viaLabelFor(action)
                              : action == 0       ? tr("Direct")
                              : action == 1       ? tr("Block")
                              : action == 3       ? tr("WARP bypass")
                                                  : tr("Proxy");
        const QString tone = isViaAction(action) ? QStringLiteral("cyan")
                             : action == 0       ? QStringLiteral("green")
                             : action == 1       ? QStringLiteral("red")
                             : action == 3       ? QStringLiteral("purple")
                                                 : QString();
        for (const QString &rule: rules_.value(action)) {
            const QString shown = ruleDisplayValue(rule);
            const QString value = ruleValue(rule);
            const bool here = action == selectedAction_;
            if (shown.compare(needle, Qt::CaseInsensitive) == 0 || value.compare(needle, Qt::CaseInsensitive) == 0)
                exact.append({rule, action, title, tone, here});
            else if (shown.contains(needle, Qt::CaseInsensitive) || value.contains(needle, Qt::CaseInsensitive))
                partial.append({rule, action, title, tone, here});
        }
    }
    // Everything this list holds is reported, so none of it is offered again; of the other lists, the first few.
    QList<RuleOmnibox::Found> result;
    int elsewhere = 0;
    for (const auto &hit: exact + partial) {
        if (hit.here || elsewhere++ < 3) result.append(hit);
    }
    return result;
}

void RouteProfileSimpleEditor::addApplicationRules() {
    ApplicationPickerDialog picker(this);
    themeManager()->RegisterStyle(&picker, RouteProfileSimpleEditor::dialogStyleSheet());
    if (picker.exec() != QDialog::Accepted) return;
    addRules(picker.selectedRules());
}

void RouteProfileSimpleEditor::pickRuleSets() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Add rule sets"));
    dialog.setObjectName("routeAddDialog");
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(tr("Pick one or more rule sets. Each is matched as a whole."), &dialog);
    hint->setObjectName("routeMuted");
    layout->addWidget(hint);
    auto *search = new QLineEdit(&dialog);
    search->setPlaceholderText(tr("Search rule sets…"));
    search->addAction(MaterialIcon::icon(MaterialIcon::Glyph::Search, QColor(Muted), 17), QLineEdit::LeadingPosition);
    layout->addWidget(search);
    auto *list = new QListWidget(&dialog);
    list->setSelectionMode(QAbstractItemView::MultiSelection);
    list->setMinimumHeight(280);
    const QStringList present = rules_.value(selectedAction_);
    for (const QString &name: ruleSetCatalog_) {
        const QString rule = QStringLiteral("ruleset:") + name;
        if (present.contains(rule)) continue;
        const bool geoip = name.startsWith(QStringLiteral("geoip-"));
        auto *item = new QListWidgetItem(MaterialIcon::icon(geoip ? MaterialIcon::Glyph::Public : MaterialIcon::Glyph::List, QColor(geoip ? Green : Purple), 16), name, list);
        item->setData(Qt::UserRole, rule);
    }
    layout->addWidget(list, 1);
    connect(search, &QLineEdit::textChanged, &dialog, [list](const QString &needle) {
        for (int row = 0; row < list->count(); ++row) list->item(row)->setHidden(!list->item(row)->text().contains(needle, Qt::CaseInsensitive));
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Add selected"));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.setStyleSheet(styleSheet());
    dialog.setMinimumWidth(460);
    search->setFocus();
    if (dialog.exec() != QDialog::Accepted) return;
    QStringList picked;
    for (QListWidgetItem *item: list->selectedItems()) picked.append(item->data(Qt::UserRole).toString());
    addRules(picked);
}

void RouteProfileSimpleEditor::addRules(const QStringList &rules) {
    int added = 0;
    for (const QString &rule: rules) {
        if (rules_[selectedAction_].contains(rule)) continue;
        rules_[selectedAction_].append(rule);
        ++added;
    }
    if (added == 0) {
        if (!rules.isEmpty()) omnibox_->setFeedback(tr("Already in this list."));
        return;
    }
    omnibox_->setFeedback(tr("%n rule(s) added.", "", added));
    updateTotalCount();
    emit rulesChanged(selectedAction_, this->rules(selectedAction_));
    updateActionButtons();
    rebuild();
}

void RouteProfileSimpleEditor::removeRule(const QString &rule) {
    rules_[selectedAction_].removeAll(rule);
    updateTotalCount();
    emit rulesChanged(selectedAction_, rules(selectedAction_));
    updateActionButtons();
    rebuild();
}

void RouteProfileSimpleEditor::addMoveTargets(QMenu *menu, int exclude, const std::function<void(int)> &pick) {
    QList<int> order{0, 2, 1, 3};
    for (const auto &[profileID, label]: viaBuckets_) order << viaAction(profileID);
    for (int action: order) {
        if (action == exclude || !actionButtons_.contains(action)) continue;
        const auto presentation = actionPresentation(action, viaLabelFor(action));
        const QString title = isViaAction(action) ? presentation.title
                              : action == 0       ? tr("Direct")
                              : action == 1       ? tr("Block")
                              : action == 3       ? tr("WARP bypass")
                                                  : tr("Proxy");
        menu->addAction(MaterialIcon::icon(presentation.glyph, presentation.tone, 16), title, this, [pick, action] { pick(action); });
    }
    if (viaCatalog_.size() <= viaBuckets_.size()) return;
    menu->addSeparator();
    menu->addAction(MaterialIcon::icon(MaterialIcon::Glyph::Add, QColor(Cyan), 16), tr("New profile group…"), this, [this, pick] {
        if (const int created = createViaBucket(); created >= 0) pick(created);
    });
}

void RouteProfileSimpleEditor::moveRules(int from, const QStringList &moved, int to) {
    if (from == to || moved.isEmpty()) return;
    auto &target = rules_[to];
    for (const QString &rule: moved) {
        rules_[from].removeAll(rule);
        if (!target.contains(rule)) target.append(rule);
    }
    emit rulesChanged(from, rules(from));
    emit rulesChanged(to, rules(to));
    updateTotalCount();
    updateActionButtons();
    rebuild();
}

void RouteProfileSimpleEditor::showRuleMenu(const QString &rule, const QPoint &globalPos) {
    QMenu menu(this);
    const int from = selectedAction_;
    auto *moveMenu = menu.addMenu(MaterialIcon::icon(MaterialIcon::Glyph::SwapVertical, QColor(Muted), 16), tr("Move to"));
    addMoveTargets(moveMenu, from, [this, from, rule](int to) { moveRules(from, {rule}, to); });
    moveMenu->setEnabled(!moveMenu->isEmpty());
    menu.addSeparator();
    menu.addAction(MaterialIcon::icon(MaterialIcon::Glyph::Delete, QColor(Red), 16), tr("Remove"), this, [this, rule] { removeRule(rule); });
    menu.exec(globalPos);
}

void RouteProfileSimpleEditor::showActionMenu(int action, const QPoint &globalPos, QWidget *anchor) {
    QMenu menu(this);
    const QStringList current = rules_.value(action);
    if (isViaAction(action)) {
        menu.addAction(MaterialIcon::icon(MaterialIcon::Glyph::Public, QColor(Cyan), 16), tr("Change profile…"), this,
                       [this, action] { changeViaProfile(viaProfileOf(action)); });
    }
    auto *moveMenu = menu.addMenu(MaterialIcon::icon(MaterialIcon::Glyph::SwapVertical, QColor(Muted), 16), tr("Move all rules to"));
    addMoveTargets(moveMenu, action, [this, action, current](int to) {
        moveRules(action, current, to);
        selectAction(to);
    });
    moveMenu->setEnabled(!current.isEmpty() && !moveMenu->isEmpty());
    if (isViaAction(action)) {
        menu.addSeparator();
        const QString label = viaLabelFor(action);
        menu.addAction(MaterialIcon::icon(MaterialIcon::Glyph::Delete, QColor(Red), 16), tr("Remove action…"), this, [this, action, label] {
            if (QMessageBox::question(this, tr("Remove action"),
                                      tr("Remove the action for %1 and every rule in it?").arg(label)) != QMessageBox::Yes)
                return;
            emit viaBucketRemoved(viaProfileOf(action));
        });
    }
    // Hung under the button by its right edge, so it opens over the cards instead of off the dialog.
    menu.exec(anchor != nullptr ? anchor->mapToGlobal(QPoint(anchor->width() - menu.sizeHint().width(), anchor->height() + 2)) : globalPos);
}

void RouteProfileSimpleEditor::changeViaProfile(int profileID) {
    QList<QPair<int, QString>> choices;
    for (const auto &entry: viaCatalog_) {
        if (entry.first != profileID) choices << entry;
    }
    if (choices.isEmpty()) {
        QMessageBox::information(this, tr("Change profile"), tr("There is no other profile to send these rules through."));
        return;
    }
    QStringList labels;
    for (const auto &[id, label]: choices) labels << label;
    bool picked = false;
    const auto choice = QInputDialog::getItem(this, tr("Change profile"),
                                              tr("Rules of %1 will leave through this profile instead:").arg(viaLabelFor(viaAction(profileID))),
                                              labels, 0, false, &picked);
    const int index = static_cast<int>(labels.indexOf(QStringView(choice)));
    if (!picked || index < 0) return;
    const int target = choices[index].first;
    const QStringList moved = rules_.value(viaAction(profileID));
    // The owner rebuilds the sidebar on each of these, so the new bucket exists before the rules move into it.
    if (!actionButtons_.contains(viaAction(target))) emit viaBucketAdded(target);
    moveRules(viaAction(profileID), moved, viaAction(target));
    emit viaBucketRemoved(profileID);
    selectAction(viaAction(target));
}

bool RouteProfileSimpleEditor::eventFilter(QObject *watched, QEvent *event) {
    // A rule dropped on "Add profile" makes the group and lands in it.
    if (watched == addViaButton_ && (event->type() == QEvent::DragEnter || event->type() == QEvent::Drop)) {
        auto *drop = static_cast<QDropEvent *>(event);
        if (!drop->mimeData()->hasFormat(kRuleMime)) return false;
        drop->acceptProposedAction();
        if (event->type() == QEvent::Drop) {
            const QString rule = QString::fromUtf8(drop->mimeData()->data(kRuleMime));
            QTimer::singleShot(0, this, [this, from = selectedAction_, rule] {
                if (const int created = createViaBucket(); created >= 0) moveRules(from, {rule}, created);
            });
        }
        return true;
    }
    auto *button = qobject_cast<ActionButton *>(watched);
    const int action = button != nullptr ? actionButtons_.key(button, -1) : -1;
    if (action < 0) return QWidget::eventFilter(watched, event);
    switch (event->type()) {
        case QEvent::DragEnter: {
            auto *drag = static_cast<QDragEnterEvent *>(event);
            if (!drag->mimeData()->hasFormat(kRuleMime) || action == selectedAction_) return false;
            drag->acceptProposedAction();
            button->setDropHighlight(true);
            return true;
        }
        case QEvent::DragLeave:
            button->setDropHighlight(false);
            return false;
        case QEvent::Drop: {
            auto *drop = static_cast<QDropEvent *>(event);
            button->setDropHighlight(false);
            if (!drop->mimeData()->hasFormat(kRuleMime) || action == selectedAction_) return false;
            const QString rule = QString::fromUtf8(drop->mimeData()->data(kRuleMime));
            drop->acceptProposedAction();
            // Deferred: the dragged chip is deleted by the rebuild, and it is still inside QDrag::exec.
            QTimer::singleShot(0, this, [this, from = selectedAction_, rule, action] { moveRules(from, {rule}, action); });
            return true;
        }
        default:
            return QWidget::eventFilter(watched, event);
    }
}

void RouteProfileSimpleEditor::updateTotalCount() {
    int total = advancedRuleCount_;
    for (auto it = rules_.cbegin(); it != rules_.cend(); ++it) total += it.value().size();
    totalLabel_->setText(QString::number(total));
}
