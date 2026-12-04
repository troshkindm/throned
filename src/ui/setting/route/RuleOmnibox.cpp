#include "include/ui/setting/route/RuleOmnibox.h"

#include "include/configs/ProcessRules.h"
#include "include/database/entities/RouteProfile.h"
#include "include/ui/setting/ThemeManager.hpp"

#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <algorithm>
#include <utility>

namespace {

const QColor kAppTone(0x23, 0x7A, 0xE9);
const QColor kSiteTone(0x29, 0xB6, 0xF6);
const QColor kNetworkTone(0x2E, 0xBC, 0x75);
const QColor kRuleSetTone(0xA6, 0x6C, 0xFF);
constexpr int kMaxSuggestions = 6;
constexpr int kMaxPrograms = 5;
constexpr int kMaxCopies = 3;
// Between scans: each one walks the registry or the application folders and the process table.
constexpr qint64 kRescanPauseMs = 5000;
// Paced by distance: a fixed 180 ms moved a full popup 70 px a frame at the start, which read as stutter.
constexpr int kRevealMinMs = 140;
constexpr int kRevealMaxMs = 260;
// About three rows: a shorter window scrolls the rest instead of squeezing them.
constexpr int kMinListHeight = 150;

// Sized by its rows rather than QScrollArea's guess from the font, and willing to shrink to a few of them.
class SuggestionList final : public QScrollArea {
public:
    explicit SuggestionList(QWidget *parent) : QScrollArea(parent) {
        connect(verticalScrollBar(), &QScrollBar::rangeChanged, this, [this] { keepGutter(); });
        keepGutter();
    }
    QSize sizeHint() const override { return {QScrollArea::sizeHint().width(), contentHeight()}; }
    QSize minimumSizeHint() const override { return {0, qMin(contentHeight(), kMinListHeight)}; }

private:
    [[nodiscard]] int contentHeight() const { return widget() != nullptr ? widget()->sizeHint().height() : 0; }
    // The bar's width is kept free while it is hidden, so the rows do not reflow when it appears.
    void keepGutter() {
        const QScrollBar *bar = verticalScrollBar();
        setViewportMargins(0, 0, bar->maximum() > bar->minimum() ? 0 : bar->sizeHint().width(), 0);
    }
};

bool hasTypedPrefix(const QString &token) {
    const qsizetype colon = token.indexOf(QLatin1Char(':'));
    return colon > 0 && Configs::ruleLineAliases().contains(token.left(colon).trimmed().toLower());
}

// A bare site name means the site with its subdomains here: that is what someone typing "example.com" expects.
QString ruleOfToken(const QString &token) {
    const QString rule = Configs::NormalizeRuleLine(token);
    if (rule.startsWith(QStringLiteral("domain:")) && !hasTypedPrefix(token) && !rule.contains(QLatin1Char('*')))
        return QStringLiteral("suffix:") + rule.mid(7);
    return rule;
}

QStringList tokensOf(const QString &text) {
    static const QRegularExpression separators(QStringLiteral("[\\n\\r,;]+"));
    static const QRegularExpression blanks(QStringLiteral("\\s+"));
    QStringList tokens;
    for (const QString &part: text.split(separators, Qt::SkipEmptyParts)) {
        const QString clean = part.trimmed();
        if (clean.isEmpty()) continue;
        // Only a path may hold spaces; anything else with spaces is several entries on one line.
        if (clean.contains(QLatin1Char(' ')) && Configs::NormalizeRuleLine(clean).isEmpty() && !hasTypedPrefix(clean))
            tokens.append(clean.split(blanks, Qt::SkipEmptyParts));
        else
            tokens.append(clean);
    }
    return tokens;
}

QString kindOf(const QString &rule) {
    return rule.left(rule.indexOf(QLatin1Char(':')));
}

QString valueOf(const QString &rule) {
    return rule.mid(rule.indexOf(QLatin1Char(':')) + 1);
}

bool sameApplications(const QList<InstalledApplications::Entry> &a, const QList<InstalledApplications::Entry> &b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const InstalledApplications::Entry &x, const InstalledApplications::Entry &y) {
        return x.running == y.running && x.name == y.name && x.executable == y.executable && x.path == y.path && x.package == y.package;
    });
}

// A process known only from the process table is named after its file, which tells the reader nothing more.
bool namedAfterFile(const InstalledApplications::Entry &app) {
    return app.name.isEmpty() || app.name.compare(app.executable, Qt::CaseInsensitive) == 0 ||
           app.name.compare(QFileInfo(app.executable).completeBaseName(), Qt::CaseInsensitive) == 0;
}

// The label a service is usually known by: "music.example.com" is looked up as "example".
QString siteLabel(const QString &site) {
    const QStringList labels = site.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    return labels.size() >= 2 ? labels.at(labels.size() - 2) : labels.value(0);
}

} // namespace

// The popup's frame: its body is laid out once at the final height and only the clip moves, so no row is squeezed mid-way.
class RuleOmnibox::Clip final : public QFrame {
public:
    explicit Clip(QWidget *parent) : QFrame(parent), body_(new QWidget(this)) {}
    [[nodiscard]] QWidget *body() const { return body_; }
    [[nodiscard]] int extent() const { return extent_ >= 0 ? extent_ : height(); }
    // -1 lets the layout decide, as when nothing moves.
    void setExtent(int extent) {
        extent_ = extent;
        updateGeometry();
    }
    void setBodyHeight(int height) {
        bodyHeight_ = height;
        place();
    }
    QSize sizeHint() const override { return {body_->sizeHint().width(), extent_ >= 0 ? extent_ : body_->sizeHint().height() + frameHeight()}; }
    QSize minimumSizeHint() const override { return {0, extent_ >= 0 ? extent_ : body_->minimumSizeHint().height() + frameHeight()}; }

protected:
    void resizeEvent(QResizeEvent *event) override {
        QFrame::resizeEvent(event);
        place();
    }
    bool event(QEvent *event) override {
        // The body is in no layout of ours, so its size changes arrive here as a request.
        if (event->type() == QEvent::LayoutRequest) {
            updateGeometry();
            place();
        }
        return QFrame::event(event);
    }

private:
    [[nodiscard]] int frameHeight() const { return height() - contentsRect().height(); }
    void place() {
        const QRect inner = contentsRect();
        body_->setGeometry(inner.x(), inner.y(), inner.width(), bodyHeight_ >= 0 ? bodyHeight_ - frameHeight() : inner.height());
    }

    QWidget *body_;
    int extent_ = -1;
    int bodyHeight_ = -1;
};

RuleOmnibox::RuleOmnibox(QWidget *parent) : QWidget(parent) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(5);

    shell_ = new QFrame(this);
    shell_->setObjectName(QStringLiteral("ruleOmniboxShell"));
    auto *shell = new QVBoxLayout(shell_);
    // Inside the frame's own pixel, so no child paints over the rounded border.
    shell->setContentsMargins(1, 1, 1, 1);
    shell->setSpacing(0);
    root->addWidget(shell_);

    field_ = new QFrame(shell_);
    field_->setObjectName(QStringLiteral("ruleOmnibox"));
    auto *row = new QHBoxLayout(field_);
    row->setContentsMargins(13, 0, 6, 0);
    row->setSpacing(10);
    auto *plus = new QLabel(field_);
    plus->setPixmap(MaterialIcon::pixmap(MaterialIcon::Glyph::Add, QColor(0x8F, 0xA2, 0xFF), 18));
    plus->setFixedSize(18, 18);
    row->addWidget(plus);
    edit_ = new QLineEdit(field_);
    edit_->setObjectName(QStringLiteral("ruleOmniboxEdit"));
    edit_->setFrame(false);
    edit_->setPlaceholderText(tr("Find or add: a site, an app, an IP address, or paste a whole list"));
    edit_->installEventFilter(this);
    row->addWidget(edit_, 1);
    auto *add = new QPushButton(tr("Add"), field_);
    add->setObjectName(QStringLiteral("routePrimaryButton"));
    add->setFocusPolicy(Qt::NoFocus);
    add->setCursor(Qt::PointingHandCursor);
    connect(add, &QPushButton::clicked, this, [this] {
        refresh();
        choose(current_);
    });
    row->addWidget(add);
    field_->setFixedHeight(44);
    shell->addWidget(field_);

    popup_ = new Clip(shell_);
    popup_->setObjectName(QStringLiteral("ruleOmniboxPopup"));
    auto *panel = new QVBoxLayout(popup_->body());
    panel->setContentsMargins(6, 6, 6, 6);
    panel->setSpacing(2);
    list_ = new SuggestionList(popup_->body());
    list_->setObjectName(QStringLiteral("ruleOmniboxList"));
    list_->setFrameShape(QFrame::NoFrame);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setWidgetResizable(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->viewport()->setAutoFillBackground(false);
    rowsHost_ = new QWidget(list_);
    rowsHost_->setAutoFillBackground(false);
    auto *rowsLayout = new QVBoxLayout(rowsHost_);
    rowsLayout->setContentsMargins(0, 0, 0, 0);
    rowsLayout->setSpacing(2);
    list_->setWidget(rowsHost_);
    panel->addWidget(list_, 1);
    auto *footer = new QLabel(tr("A whole list can be pasted here too: every line lands in its own card."), popup_->body());
    footer->setObjectName(QStringLiteral("ruleOmniboxFooter"));
    footer->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    panel->addWidget(footer);
    popup_->hide();
    shell->addWidget(popup_);
    reveal_ = new QVariantAnimation(this);
    reveal_->setEasingCurve(QEasingCurve::OutQuad);
    connect(reveal_, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) { popup_->setExtent(value.toInt()); });
    connect(reveal_, &QVariantAnimation::finished, this, [this] {
        if (!popupOpen_) popup_->hide();
        popup_->setExtent(-1);
        popup_->setBodyHeight(-1);
    });
    themeManager()->RegisterStyle(popup_, QStringLiteral(R"(
QFrame#ruleOmniboxPopup { background: transparent; border: none; border-top: 1px solid #2F3136; }
QScrollArea#ruleOmniboxList, QScrollArea#ruleOmniboxList > QWidget > QWidget { background: transparent; border: none; }
QFrame#ruleOmniboxRow { background: transparent; border: none; border-radius: %RADIUS_ITEM%px; }
/* Neutral, not accent-tinted: an unframed blue tag would vanish into a blue row. */
QFrame#ruleOmniboxRow[current="true"] { background: #292E35; }
QLabel#ruleOmniboxTitle { color: #F1F3F5; font-weight: 600; background: transparent; }
QLabel#ruleOmniboxDetail { color: #A4ABB4; font-size: 12px; background: transparent; }
QLabel#ruleOmniboxSection { color: #8B929B; font-size: 10px; font-weight: 700; background: transparent; padding: 6px 10px 2px 10px; }
QLabel#ruleOmniboxKey { color: #A4ABB4; background: #1B1E23; border: none; border-radius: %RADIUS_PILL%px; padding: 0 8px; font-size: 11px; }
QLabel#ruleOmniboxTag {
    color: #CFE6FF; background: #193452; border: none; border-radius: %RADIUS_PILL%px; padding: 0 8px; font-size: 11px;
}
QLabel#ruleOmniboxTag[tone="green"] { color: #BDF7D6; background: #17392A; }
QLabel#ruleOmniboxTag[tone="red"] { color: #FFD0D4; background: #402126; }
QLabel#ruleOmniboxTag[tone="purple"] { color: #E2D1FF; background: #2B2142; }
QLabel#ruleOmniboxTag[tone="cyan"] { color: #C9F4FF; background: #173744; }
QLabel#ruleOmniboxTag[tone="neutral"] { color: #A4ABB4; background: #272C33; }
QLabel#ruleOmniboxFooter { color: #8B929B; font-size: 12px; background: transparent; border-top: 1px solid #2F3136; padding: 8px 10px 4px 10px; margin-top: 4px; }
)"));

    feedback_ = new QLabel(this);
    feedback_->hide();
    feedback_->setObjectName(QStringLiteral("ruleOmniboxHint"));
    feedback_->setWordWrap(true);
    feedback_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    root->addWidget(feedback_);

    connect(edit_, &QLineEdit::textEdited, this, [this] {
        feedback_->hide();
        refresh();
    });
    connect(edit_, &QLineEdit::textChanged, this, &RuleOmnibox::filterChanged);

    themeManager()->RegisterStyle(this, QStringLiteral(R"(
QFrame#ruleOmniboxShell { background: #171B21; border: 1px solid #343941; border-radius: %RADIUS_PANEL%px; }
QFrame#ruleOmniboxShell[focused="true"] { border-color: #237AE9; }
QFrame#ruleOmnibox { background: transparent; border: none; }
QLineEdit#ruleOmniboxEdit { background: transparent; border: none; color: #F1F3F5; padding: 0; font-size: 14px; }
QLabel#ruleOmniboxHint { color: #747C86; font-size: 12px; }
)"));
}

void RuleOmnibox::setRuleSetCatalog(const QStringList &names) {
    catalog_ = names;
}

void RuleOmnibox::setApplications(const QList<InstalledApplications::Entry> &applications) {
    applications_ = applications;
    applicationsFixed_ = true;
    applicationsScanned_ = false;
}

void RuleOmnibox::loadApplications() {
    // On every focus, not once: a program started a moment ago is the one about to be typed.
    if (applicationsFixed_ || scanning_ || (sinceScan_.isValid() && sinceScan_.elapsed() < kRescanPauseMs)) return;
    scanning_ = true;
    const QPointer<RuleOmnibox> guard(this);
    QThreadPool::globalInstance()->start([guard] {
        const auto found = InstalledApplications::Scan();
        // Through the application object: this one may be gone by the time the scan returns.
        QMetaObject::invokeMethod(qApp, [guard, found] {
            if (guard == nullptr) return;
            guard->scanning_ = false;
            guard->sinceScan_.start();
            const bool changed = !guard->applicationsScanned_ || !sameApplications(guard->applications_, found);
            guard->applications_ = found;
            guard->applicationsScanned_ = true;
            if (changed && guard->focused_) guard->refresh(true); }, Qt::QueuedConnection);
    });
}

void RuleOmnibox::focusInput() {
    edit_->setFocus(Qt::OtherFocusReason);
    edit_->selectAll();
}

QString RuleOmnibox::text() const {
    return edit_->text().trimmed();
}

QString RuleOmnibox::displayValue(const QString &rule) {
    const QString value = valueOf(rule);
    // By either separator: a profile made on Windows is read on Linux too, where QFileInfo keeps the whole path.
    if (rule.startsWith(QStringLiteral("processPath:")))
        return value.mid(qMax(value.lastIndexOf(QLatin1Char('/')), value.lastIndexOf(QLatin1Char('\\'))) + 1);
    if (rule.startsWith(QStringLiteral("suffix:"))) return QLatin1Char('.') + value;
    return value;
}

void RuleOmnibox::setFeedback(const QString &text) {
    feedback_->setText(text);
    feedback_->setVisible(!text.isEmpty());
}

QStringList RuleOmnibox::rulesOfList(const QString &text, QStringList *unrecognised) {
    QStringList rules;
    for (const QString &token: tokensOf(text)) {
        const QString rule = ruleOfToken(token);
        if (rule.isEmpty()) {
            if (unrecognised != nullptr) unrecognised->append(token);
        } else if (!rules.contains(rule)) {
            rules.append(rule);
        }
    }
    return rules;
}

RuleOmnibox::Suggestion RuleOmnibox::describe(const QString &rule) const {
    const QString kind = kindOf(rule);
    const QString value = valueOf(rule);
    Suggestion s;
    s.rules = {rule};
    s.tag = tr("Site");
    s.tone = QStringLiteral("cyan");
    s.glyphTone = kSiteTone;
    if (kind == QStringLiteral("suffix")) {
        s.title = tr("%1 and all its subdomains").arg(value);
        s.detail = tr("Usually what you want: www, m and every other part of the site.");
    } else if (kind == QStringLiteral("domain")) {
        s.title = tr("Only %1").arg(value);
        s.detail = tr("This exact address; subdomains are left alone.");
        s.tag = tr("Exact");
        s.tone = QStringLiteral("neutral");
        s.glyphTone = themeManager()->Colors().textMuted;
    } else if (kind == QStringLiteral("keyword")) {
        s.title = tr("Every site with \"%1\" in its address").arg(value);
        s.detail = tr("Broad: it catches any address that contains this text.");
    } else if (kind == QStringLiteral("regex")) {
        s.title = tr("Sites matching %1").arg(value);
        s.detail = tr("A regular expression over the address.");
    } else if (kind == QStringLiteral("ruleset")) {
        const bool geoip = value.startsWith(QStringLiteral("geoip-"));
        const QString name = value.mid(value.indexOf(QLatin1Char('-')) + 1);
        s.title = geoip ? tr("Addresses of \"%1\"").arg(name) : tr("Ready-made set \"%1\"").arg(name);
        s.detail = tr("%1: a maintained list, matched as a whole and kept up to date.").arg(value);
        s.tag = geoip ? tr("Address") : tr("Set");
        s.tone = geoip ? QStringLiteral("green") : QStringLiteral("purple");
        s.glyph = geoip ? MaterialIcon::Glyph::Process : MaterialIcon::Glyph::List;
        s.glyphTone = geoip ? kNetworkTone : kRuleSetTone;
    } else if (kind == QStringLiteral("ip")) {
        s.title = tr("Address %1").arg(value);
        s.detail = tr("This destination address or range.");
        s.tag = tr("Address");
        s.tone = QStringLiteral("green");
        s.glyph = MaterialIcon::Glyph::Process;
        s.glyphTone = kNetworkTone;
    } else {
        const bool path = kind == QStringLiteral("processPath");
        s.title = tr("Application %1").arg(path ? QFileInfo(value).fileName() : value);
        s.detail = path ? value : tr("All traffic of every program with this name.");
        s.tag = tr("App");
        s.tone = QString();
        s.glyph = MaterialIcon::Glyph::Apps;
        s.glyphTone = kAppTone;
    }
    return s;
}

QList<RuleOmnibox::Suggestion> RuleOmnibox::suggestionsFor(const QString &typed) const {
    QList<Suggestion> out;
    const QStringList tokens = tokensOf(typed);
    if (tokens.isEmpty()) return out;
    const auto add = [&out](const Suggestion &s) {
        int programs = 0;
        for (const auto &known: out) {
            if (known.rules == s.rules) return;
            // The typed spelling of a program already offered as this computer spells it.
            if (known.program && s.rules.size() == 1 && known.rules.first().compare(s.rules.first(), Qt::CaseInsensitive) == 0) return;
            if (known.program) ++programs;
        }
        if (s.program ? programs < kMaxPrograms : out.size() - programs < kMaxSuggestions) out.append(s);
    };
    // sitesOnly: a site name is looked up among site sets; an address list of the same name is a different thing.
    const auto addSets = [this, &add](const QString &needle, int limit, bool sitesOnly) {
        if (needle.size() < 2) return;
        QStringList exactSites;
        QStringList exactAddresses;
        QStringList sites;
        QStringList addresses;
        for (const QString &name: catalog_) {
            const bool geoip = name.startsWith(QStringLiteral("geoip-"));
            if (geoip && sitesOnly) continue;
            // "name@ads" and the like are slices of a set for people who know to ask for them.
            if (name.contains(QLatin1Char('@')) && !needle.contains(QLatin1Char('@'))) continue;
            const QString shortName = name.mid(name.indexOf(QLatin1Char('-')) + 1);
            if (shortName.compare(needle, Qt::CaseInsensitive) == 0)
                (geoip ? exactAddresses : exactSites).append(name);
            else if (name.contains(needle, Qt::CaseInsensitive))
                (geoip ? addresses : sites).append(name);
        }
        for (const QString &name: (exactSites + exactAddresses + sites + addresses).mid(0, limit)) add(describe(QStringLiteral("ruleset:") + name));
    };

    const auto addApplications = [this, &add](const QString &needle) {
        if (needle.size() < 2) return false;
        // Ranked: a name that starts with the text, then one that holds it; in each, what runs now is the likelier one meant.
        QList<const InstalledApplications::Entry *> ranked[4];
        for (const auto &app: applications_) {
            if (app.executable.isEmpty()) continue;
            const bool leading = app.name.startsWith(needle, Qt::CaseInsensitive) || app.executable.startsWith(needle, Qt::CaseInsensitive);
            if (!leading && !app.name.contains(needle, Qt::CaseInsensitive) && !app.executable.contains(needle, Qt::CaseInsensitive)) continue;
            ranked[(leading ? 0 : 2) + (app.running ? 0 : 1)].append(&app);
        }
        // One row per file name, which is all the rule matches on.
        QStringList executables;
        for (const auto &rank: ranked) {
            for (const auto *app: rank) {
                if (!executables.contains(app->executable, Qt::CaseInsensitive)) executables.append(app->executable);
            }
        }
        for (const QString &executable: executables.mid(0, kMaxPrograms)) {
            // Every program started from this file, matched or not: the rule catches them all.
            QList<const InstalledApplications::Entry *> sharing;
            QStringList names;
            bool running = false;
            for (const auto &app: applications_) {
                if (app.executable.compare(executable, Qt::CaseInsensitive) != 0) continue;
                sharing.append(&app);
                running = running || app.running;
                if (!namedAfterFile(app) && !names.contains(app.name, Qt::CaseInsensitive)) names.append(app.name);
            }
            // "Suite", "Suite Calc", "Suite Writer" is one program under its shortest name.
            if (names.size() > 1) {
                const QString shortest = *std::min_element(names.cbegin(), names.cend(), [](const QString &a, const QString &b) { return a.size() < b.size(); });
                if (std::all_of(names.cbegin(), names.cend(), [&shortest](const QString &name) { return name.startsWith(shortest, Qt::CaseInsensitive); }))
                    names = {shortest};
            }
            Suggestion s = describe(QStringLiteral("processName:") + executable);
            s.program = true;
            s.executable = executable;
            if (names.size() > 1) {
                // Named by the file: any one program's name would hide that the rule takes the others too.
                s.title = executable;
                s.detail = tr("Shared by %1. All of their traffic.").arg(names.mid(0, 3).join(QStringLiteral(", ")) + (names.size() > 3 ? QStringLiteral("…") : QString()));
            } else {
                s.title = names.value(0, sharing.first()->name.isEmpty() ? executable : sharing.first()->name);
                s.detail = running ? tr("%1, running now. All of its traffic.").arg(executable) : tr("%1, installed here. All of its traffic.").arg(executable);
            }
            add(s);
            // Narrowed to one file: now there is room to offer each copy of it alone.
            if (executables.size() > 1) continue;
            QStringList paths;
            for (const auto *app: std::as_const(sharing)) {
                // A Store package or a versioned folder moves with every update, and a rule on its path would die with it.
                if (app->path.isEmpty() || !app->package.isEmpty() || Configs::ProcessRules::HasVersionedFolder(app->path)) continue;
                if (paths.size() >= kMaxCopies || paths.contains(app->path, Qt::CaseInsensitive)) continue;
                paths.append(app->path);
                // Its own name only when nothing else is started from this very file.
                QStringList owners;
                for (const auto *other: std::as_const(sharing)) {
                    if (other->path.compare(app->path, Qt::CaseInsensitive) == 0 && !namedAfterFile(*other) && !owners.contains(other->name, Qt::CaseInsensitive))
                        owners.append(other->name);
                }
                Suggestion copy = describe(QStringLiteral("processPath:") + app->path);
                copy.program = true;
                copy.executable = executable;
                copy.title = tr("Only this copy of %1").arg(owners.size() == 1 ? owners.first() : s.title);
                copy.tag = tr("Exact");
                copy.tone = QStringLiteral("neutral");
                add(copy);
            }
        }
        return !executables.isEmpty();
    };

    if (tokens.size() > 1) {
        QStringList unrecognised;
        const QStringList rules = rulesOfList(typed, &unrecognised);
        if (rules.isEmpty()) return out;
        int sites = 0;
        int sets = 0;
        int addresses = 0;
        int apps = 0;
        for (const QString &rule: rules) {
            const QString kind = kindOf(rule);
            if (kind == QStringLiteral("ruleset") && valueOf(rule).startsWith(QStringLiteral("geoip-")))
                ++addresses;
            else if (kind == QStringLiteral("ruleset"))
                ++sets;
            else if (kind == QStringLiteral("ip"))
                ++addresses;
            else if (kind.startsWith(QStringLiteral("process")))
                ++apps;
            else
                ++sites;
        }
        QStringList parts;
        if (sites > 0) parts << tr("sites: %1").arg(sites);
        if (sets > 0) parts << tr("sets: %1").arg(sets);
        if (addresses > 0) parts << tr("addresses: %1").arg(addresses);
        if (apps > 0) parts << tr("apps: %1").arg(apps);
        Suggestion s;
        s.rules = rules;
        s.title = tr("Add %n rule(s)", "", static_cast<int>(rules.size()));
        s.detail = parts.join(QStringLiteral(" · "));
        if (!unrecognised.isEmpty())
            s.detail += QStringLiteral(" · ") + tr("not recognised: %1").arg(unrecognised.mid(0, 3).join(QStringLiteral(", ")));
        s.tag = tr("List");
        s.glyph = MaterialIcon::Glyph::List;
        s.glyphTone = kSiteTone;
        out.append(s);
        return out;
    }

    const QString token = tokens.first();
    const QString rule = Configs::NormalizeRuleLine(token);
    if (hasTypedPrefix(token)) {
        if (!rule.isEmpty()) add(describe(rule));
        if (kindOf(rule) == QStringLiteral("ruleset") || token.section(QLatin1Char(':'), 1).trimmed().isEmpty())
            addSets(token.section(QLatin1Char(':'), 1).trimmed(), kMaxSuggestions, false);
        return out;
    }
    if (rule.startsWith(QStringLiteral("domain:")) && !rule.contains(QLatin1Char('*'))) {
        const QString site = valueOf(rule);
        add(describe(QStringLiteral("suffix:") + site));
        addSets(siteLabel(site), 2, true);
        add(describe(rule));
        return out;
    }
    if (!rule.isEmpty()) {
        // A typed executable name: the program it belongs to, when it is one of this computer's.
        if (kindOf(rule) == QStringLiteral("processName")) addApplications(valueOf(rule));
        add(describe(rule));
        if (kindOf(rule) == QStringLiteral("ruleset")) addSets(valueOf(rule), kMaxSuggestions, false);
        return out;
    }
    // A bare word: a program on this computer first, then a service by that name.
    const bool program = addApplications(token);
    addSets(token, 2, false);
    add(describe(QStringLiteral("keyword:") + token));
    if (!program) add(describe(QStringLiteral("processName:") + token));
    return out;
}

QWidget *RuleOmnibox::addRow(const Suggestion &look, int index) {
    auto *layout = static_cast<QVBoxLayout *>(rowsHost_->layout());
    auto *row = new QFrame(rowsHost_);
    row->setObjectName(QStringLiteral("ruleOmniboxRow"));
    row->setCursor(Qt::PointingHandCursor);
    row->setProperty("index", index);
    row->installEventFilter(this);
    auto *line = new QHBoxLayout(row);
    line->setContentsMargins(10, 7, 10, 7);
    line->setSpacing(12);
    auto *icon = new QLabel(row);
    icon->setPixmap(MaterialIcon::pixmap(look.glyph, look.glyphTone, 18));
    icon->setFixedSize(18, 18);
    if (applicationsScanned_ && !look.executable.isEmpty())
        ApplicationIcons::resolve(look.executable, icon, [icon](const QIcon &own) { icon->setPixmap(own.pixmap(18, 18)); });
    line->addWidget(icon);
    auto *texts = new QVBoxLayout;
    texts->setSpacing(1);
    auto *title = new QLabel(look.title, row);
    title->setObjectName(QStringLiteral("ruleOmniboxTitle"));
    title->setTextFormat(Qt::PlainText);
    auto *detail = new QLabel(look.detail, row);
    detail->setObjectName(QStringLiteral("ruleOmniboxDetail"));
    detail->setTextFormat(Qt::PlainText);
    // Clipped rather than widening the popup past the field: a pasted list or a long path can run far.
    for (QLabel *label: {title, detail}) label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    texts->addWidget(title);
    texts->addWidget(detail);
    line->addLayout(texts, 1);
    auto *tag = new QLabel(look.tag, row);
    tag->setObjectName(QStringLiteral("ruleOmniboxTag"));
    tag->setProperty("tone", look.tone);
    auto *key = new QLabel(QStringLiteral("Enter"), row);
    key->setObjectName(QStringLiteral("ruleOmniboxKey"));
    // One height for both, centred: left to the row they stretch to it, and two font sizes made them jump.
    for (QLabel *pill: {tag, key}) {
        pill->setFixedHeight(18);
        pill->setAlignment(Qt::AlignCenter);
        line->addWidget(pill, 0, Qt::AlignVCenter);
    }
    layout->addWidget(row);
    // Explicit: a child made while the popup is already showing stays hidden, and the layout then ignores it.
    row->show();
    rows_.append(row);
    return row;
}

void RuleOmnibox::addHeader(const QString &text) {
    auto *layout = static_cast<QVBoxLayout *>(rowsHost_->layout());
    auto *header = new QLabel(text.toUpper(), rowsHost_);
    header->setObjectName(QStringLiteral("ruleOmniboxSection"));
    layout->addWidget(header);
    header->show();
    headers_.append(header);
}

QStringList RuleOmnibox::rulesAt(int index) const {
    if (index < 0 || index >= found_.size() + suggestions_.size()) return {};
    return index < found_.size() ? QStringList{found_.at(index).rule} : suggestions_.at(index - found_.size()).rules;
}

void RuleOmnibox::refresh(bool keepCurrent) {
    currentPicked_ = currentPicked_ && keepCurrent && popupOpen_;
    const QStringList kept = currentPicked_ ? rulesAt(current_) : QStringList();
    const QString typed = edit_->text().trimmed();
    suggestions_ = suggestionsFor(typed);
    // Programs first, so the rows of each block stay together.
    std::stable_partition(suggestions_.begin(), suggestions_.end(), [](const Suggestion &s) { return s.program; });
    found_.clear();
    // A single entry is looked up among the existing rules; a pasted list is only ever being added.
    if (findExisting && typed.size() >= 2 && tokensOf(typed).size() == 1) {
        const QString needle = hasTypedPrefix(typed) ? typed.section(QLatin1Char(':'), 1).trimmed() : typed;
        if (needle.size() >= 2) found_ = findExisting(needle);
        // A program found by what it is called has its rules under a file name the typed text may not hold.
        for (const Suggestion &s: std::as_const(suggestions_)) {
            if (!s.program || !s.rules.first().startsWith(QStringLiteral("processName:"))) continue;
            for (const Found &hit: findExisting(s.executable)) {
                if (!hit.rule.startsWith(QStringLiteral("process")) || displayValue(hit.rule).compare(s.executable, Qt::CaseInsensitive) != 0) continue;
                if (std::none_of(found_.cbegin(), found_.cend(), [&hit](const Found &known) { return known.rule == hit.rule && known.action == hit.action; }))
                    found_.append(hit);
            }
        }
    }
    if ((suggestions_.isEmpty() && found_.isEmpty()) || !focused_) {
        hidePopup();
        return;
    }
    qDeleteAll(rows_);
    rows_.clear();
    qDeleteAll(headers_);
    headers_.clear();

    // Adding what this list already holds would do nothing, so such a suggestion is dropped.
    QStringList existing;
    for (const Found &hit: std::as_const(found_)) {
        if (hit.here) existing.append(hit.rule);
    }
    // Only what lives elsewhere is listed: the cards below already show this list's own matches.
    found_.erase(std::remove_if(found_.begin(), found_.end(), [](const Found &hit) { return hit.here; }), found_.end());
    suggestions_.erase(std::remove_if(suggestions_.begin(), suggestions_.end(),
                                      [&existing](const Suggestion &s) {
                                          if (s.rules.size() != 1) return false;
                                          // A program this list already takes whole gains nothing from one copy of it.
                                          return existing.contains(s.rules.first()) ||
                                                 (s.program && existing.contains(QStringLiteral("processName:") + s.executable, Qt::CaseInsensitive));
                                      }),
                       suggestions_.end());

    int index = 0;
    if (!found_.isEmpty()) addHeader(tr("In your other lists"));
    for (const Found &hit: std::as_const(found_)) {
        Suggestion look = describe(hit.rule);
        look.title = displayValue(hit.rule);
        look.detail = tr("%1, in \"%2\". Enter shows it.").arg(look.tag, hit.actionTitle);
        look.tag = hit.actionTitle;
        look.tone = hit.tone;
        addRow(look, index++);
    }
    const bool programs = !suggestions_.isEmpty() && suggestions_.first().program;
    if (programs) addHeader(tr("Programs on this computer"));
    bool rest = false;
    for (const Suggestion &s: std::as_const(suggestions_)) {
        if (!s.program && !std::exchange(rest, true)) {
            if (programs)
                addHeader(tr("Other options"));
            else if (!found_.isEmpty())
                addHeader(tr("Add"));
        }
        addRow(s, index++);
    }

    // The first thing to add is what Enter does, unless there is nothing to add.
    int current = suggestions_.isEmpty() ? 0 : static_cast<int>(found_.size());
    for (int i = 0; !kept.isEmpty() && i < rows_.size(); ++i) {
        if (rulesAt(i) == kept) current = i;
    }
    setCurrent(current);
    if (rows_.isEmpty()) {
        hidePopup();
        return;
    }
    // A new needle starts at the top; a background rescan leaves the reader where they were.
    if (!currentPicked_) list_->verticalScrollBar()->setValue(0);
    list_->updateGeometry();
    showPopup();
    if (currentPicked_) scrollToCurrent();
}

void RuleOmnibox::setCurrent(int index) {
    if (rows_.isEmpty()) return;
    current_ = qBound(0, index, static_cast<int>(rows_.size()) - 1);
    for (int i = 0; i < rows_.size(); ++i) {
        QWidget *row = rows_.at(i);
        const bool current = i == current_;
        if (auto *key = row->findChild<QLabel *>(QStringLiteral("ruleOmniboxKey"))) key->setVisible(current);
        if (row->property("current").toBool() == current) continue;
        row->setProperty("current", current);
        row->style()->unpolish(row);
        row->style()->polish(row);
    }
}

void RuleOmnibox::choose(int index) {
    if (index < 0 || index >= found_.size() + suggestions_.size()) return;
    if (index < found_.size()) {
        const Found hit = found_.at(index);
        hidePopup();
        emit foundChosen(hit.rule, hit.action);
        return;
    }
    const QStringList rules = suggestions_.at(index - found_.size()).rules;
    edit_->clear();
    suggestions_.clear();
    found_.clear();
    hidePopup();
    emit rulesChosen(rules);
}

void RuleOmnibox::showPopup() {
    popupOpen_ = true;
    revealPopup();
}

void RuleOmnibox::hidePopup() {
    if (!popupOpen_ && !popup_->isVisible()) return;
    popupOpen_ = false;
    revealPopup();
}

// Grows or folds from wherever it stands, so typing mid-way turns it around instead of restarting.
void RuleOmnibox::revealPopup() {
    const auto settle = [] { QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest); };
    const int from = popup_->isVisible() ? popup_->extent() : 0;
    reveal_->stop();
    popup_->setExtent(-1);
    popup_->setBodyHeight(-1);
    int target = 0;
    if (popupOpen_ && isVisible()) {
        // Measured by laying the window out in its end state: a short window grants less than the rows ask for.
        popup_->show();
        settle();
        target = popup_->height();
    }
    if (target == from || !isVisible()) {
        popup_->setVisible(popupOpen_);
        return;
    }
    // Opening, the body sits where it will end; closing, where it was. Only the clip between them moves.
    popup_->setBodyHeight(popupOpen_ ? target : from);
    popup_->setExtent(from);
    popup_->show();
    settle();
    reveal_->setStartValue(from);
    reveal_->setEndValue(target);
    reveal_->setDuration(qBound(kRevealMinMs, 120 + qAbs(target - from) * 2 / 5, kRevealMaxMs));
    reveal_->start();
}

void RuleOmnibox::scrollToCurrent() {
    if (current_ < 0 || current_ >= rows_.size()) return;
    // The first row has a section heading above it, which ensureWidgetVisible would leave scrolled off.
    if (current_ == 0)
        list_->verticalScrollBar()->setValue(0);
    else
        list_->ensureWidgetVisible(rows_.at(current_), 0, 4);
}

bool RuleOmnibox::eventFilter(QObject *watched, QEvent *event) {
    if (watched != edit_) {
        // A suggestion row: it never takes focus, so the field keeps the caret through the click.
        const int index = watched->property("index").toInt();
        if (event->type() == QEvent::Enter) {
            setCurrent(index);
            currentPicked_ = true;
        }
        if (event->type() == QEvent::MouseButtonRelease) {
            choose(index);
            return true;
        }
        return QWidget::eventFilter(watched, event);
    }
    switch (event->type()) {
        case QEvent::FocusIn:
        case QEvent::FocusOut: {
            const bool focused = event->type() == QEvent::FocusIn;
            focused_ = focused;
            shell_->setProperty("focused", focused);
            shell_->style()->unpolish(shell_);
            shell_->style()->polish(shell_);
            if (focused) {
                loadApplications();
                refresh();
            } else {
                hidePopup();
            }
            break;
        }
        case QEvent::KeyPress: {
            auto *key = static_cast<QKeyEvent *>(event);
            const bool open = popupOpen_;
            if (key->matches(QKeySequence::Paste)) {
                // A line edit drops line breaks, which would glue a pasted list into one unreadable entry.
                const QString pasted = QApplication::clipboard()->text();
                if (pasted.contains(QLatin1Char('\n'))) {
                    edit_->insert(tokensOf(pasted).join(QStringLiteral(", ")));
                    feedback_->hide();
                    refresh();
                    return true;
                }
            }
            switch (key->key()) {
                case Qt::Key_Down:
                case Qt::Key_Up:
                    if (open) {
                        setCurrent(current_ + (key->key() == Qt::Key_Down ? 1 : -1));
                        scrollToCurrent();
                    }
                    currentPicked_ = open;
                    return true;
                case Qt::Key_Return:
                case Qt::Key_Enter:
                    // Always taken: in a dialog Enter would otherwise press the default button.
                    if (suggestions_.isEmpty() && found_.isEmpty()) refresh();
                    if (suggestions_.isEmpty() && found_.isEmpty() && !edit_->text().trimmed().isEmpty())
                        setFeedback(tr("Not recognised. Try a site (example.com), an app (Example.exe) or an address (198.51.100.0/24)."));
                    choose(current_);
                    return true;
                case Qt::Key_Escape:
                    if (!open && edit_->text().isEmpty()) break;
                    if (open)
                        hidePopup();
                    else
                        edit_->clear();
                    return true;
                default:
                    break;
            }
            break;
        }
        default:
            break;
    }
    return QWidget::eventFilter(watched, event);
}
