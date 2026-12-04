#include "include/ui/setting/route/RuleListEditor.h"

#include "include/database/entities/RouteProfile.h"
#include "include/ui/setting/ThemeManager.hpp"
#include "include/ui/widget/MaterialIcon.h"

#include <QAbstractItemView>
#include <QAbstractTextDocumentLayout>
#include <QCompleter>
#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QSet>
#include <QStandardItemModel>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTimer>
#include <QToolTip>

namespace {

// Block states the highlighter records, so marks and the gutter never parse a line twice.
enum LineKind { Blank = 0,
                Comment,
                Invalid,
                Rule };

struct LineInfo {
    LineKind kind = Blank;
    QString rule;
};

LineInfo classify(const QString &text) {
    const QString clean = text.trimmed();
    if (clean.isEmpty()) return {};
    if (clean.startsWith(QLatin1Char('#')) || clean.startsWith(QStringLiteral("//"))) return {Comment, {}};
    QString rule = Configs::NormalizeRuleLine(clean);
    if (rule.isEmpty()) return {Invalid, {}};
    return {Rule, std::move(rule)};
}

// The card tones of the simple editor, so a line's tag matches the group it used to sit in.
const QColor kApps(0x23, 0x7A, 0xE9);
const QColor kDomains(0x29, 0xB6, 0xF6);
const QColor kNetwork(0x2E, 0xBC, 0x75);
const QColor kRuleSets(0xA6, 0x6C, 0xFF);

struct KindLook {
    QString tag;
    QColor tone;
    QString hint;
};

KindLook kindLook(const QString &rule) {
    const QString kind = rule.left(rule.indexOf(QLatin1Char(':')));
    const QString value = rule.mid(rule.indexOf(QLatin1Char(':')) + 1);
    if (kind == QStringLiteral("domain"))
        return {RuleListEditor::tr("domain"), kDomains, RuleListEditor::tr("Only this exact domain. Start it with a dot to include subdomains.")};
    if (kind == QStringLiteral("suffix"))
        return {RuleListEditor::tr("suffix"), kDomains, RuleListEditor::tr("This domain and every subdomain.")};
    if (kind == QStringLiteral("keyword"))
        return {RuleListEditor::tr("keyword"), kDomains, RuleListEditor::tr("Any domain that contains this text.")};
    if (kind == QStringLiteral("regex"))
        return {RuleListEditor::tr("regex"), kDomains, RuleListEditor::tr("Domains that match this regular expression.")};
    if (kind == QStringLiteral("ruleset") && value.startsWith(QStringLiteral("geoip-")))
        return {RuleListEditor::tr("GeoIP"), kNetwork, RuleListEditor::tr("Every address in this GeoIP list.")};
    if (kind == QStringLiteral("ruleset"))
        return {RuleListEditor::tr("rule set"), kRuleSets, RuleListEditor::tr("Every entry of this rule set.")};
    if (kind == QStringLiteral("ip"))
        return {RuleListEditor::tr("IP"), kNetwork, RuleListEditor::tr("This destination address or range.")};
    if (kind == QStringLiteral("processPath"))
        return {RuleListEditor::tr("app"), kApps, RuleListEditor::tr("Traffic of this executable.")};
    return {RuleListEditor::tr("app"), kApps, RuleListEditor::tr("Traffic of every process with this name.")};
}

QString unrecognisedHint() {
    return RuleListEditor::tr(
        "Not a rule, so it will not be saved. Start the line with a prefix: "
        "domain:, suffix:, keyword:, regex:, ruleset:, ip:, processName: or processPath:.");
}

const QStringList &canonicalPrefixes() {
    static const QStringList prefixes{QStringLiteral("domain:"), QStringLiteral("suffix:"), QStringLiteral("keyword:"),
                                      QStringLiteral("regex:"), QStringLiteral("ruleset:"), QStringLiteral("ip:"),
                                      QStringLiteral("processName:"), QStringLiteral("processPath:")};
    return prefixes;
}

QFont tagFont(const QFont &base) {
    QFont font = base;
    if (font.pointSizeF() > 0)
        font.setPointSizeF(font.pointSizeF() * 0.8);
    else
        font.setPixelSize(qMax(9, font.pixelSize() * 4 / 5));
    font.setWeight(QFont::DemiBold);
    return font;
}

class RuleListHighlighter final : public QSyntaxHighlighter {
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

protected:
    void highlightBlock(const QString &text) override {
        const auto info = classify(text);
        setCurrentBlockState(info.kind);
        if (info.kind == Blank) return;
        const auto colors = themeManager()->Colors();
        qsizetype start = 0;
        while (start < text.size() && text.at(start).isSpace()) ++start;
        const QString typed = text.mid(start).trimmed();
        if (info.kind == Comment) {
            QTextCharFormat comment;
            comment.setForeground(colors.textSubtle);
            comment.setFontItalic(true);
            setFormat(0, static_cast<int>(text.size()), comment);
            return;
        }
        if (info.kind == Invalid) {
            QTextCharFormat wrong;
            wrong.setUnderlineStyle(QTextCharFormat::WaveUnderline);
            wrong.setUnderlineColor(colors.danger);
            setFormat(static_cast<int>(start), static_cast<int>(typed.size()), wrong);
            return;
        }
        QTextCharFormat muted;
        muted.setForeground(colors.textMuted);
        // A typed prefix or a leading dot is syntax, not the value: it reads quieter.
        if (const qsizetype colon = typed.indexOf(QLatin1Char(':'));
            colon > 0 && Configs::ruleLineAliases().contains(typed.left(colon).trimmed().toLower())) {
            setFormat(static_cast<int>(start), static_cast<int>(colon + 1), muted);
        } else if (typed.startsWith(QStringLiteral("*."))) {
            setFormat(static_cast<int>(start), 2, muted);
        } else if (typed.startsWith(QLatin1Char('.'))) {
            setFormat(static_cast<int>(start), 1, muted);
        }
    }
};

} // namespace

class RuleListGutter final : public QWidget {
public:
    explicit RuleListGutter(RuleListEditor *editor) : QWidget(editor), editor_(editor) {}

    [[nodiscard]] QSize sizeHint() const override { return {editor_->gutterWidth(), 0}; }

protected:
    void paintEvent(QPaintEvent *event) override { editor_->paintGutter(event); }

private:
    RuleListEditor *editor_;
};

RuleListEditor::RuleListEditor(QWidget *parent) : QTextEdit(parent) {
    setObjectName(QStringLiteral("routeRuleList"));
    setAcceptRichText(false);
    setLineWrapMode(QTextEdit::NoWrap);
    setWordWrapMode(QTextOption::NoWrap);
    setTabChangesFocus(true);
    document()->setDocumentMargin(6);
    setPlaceholderText(tr(
        "# One rule per line, for example:\n"
        "example.com\n"
        ".example.org\n"
        "geosite-example\n"
        "198.51.100.0/24\n"
        "Example.exe"));

    gutter_ = new RuleListGutter(this);
    new RuleListHighlighter(document());
    setViewportMargins(gutterWidth(), 0, 0, 0);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, gutter_, qOverload<>(&QWidget::update));
    connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, gutter_, qOverload<>(&QWidget::update));
    connect(this, &QTextEdit::cursorPositionChanged, this, [this] {
        refreshMarks();
        // Leaving a line is when a typo on it becomes worth pointing out.
        if (const int line = textCursor().blockNumber(); line != typedLine_) {
            typedLine_ = line;
            gutter_->update();
            emit linesSettled();
        }
    });

    editedTimer_ = new QTimer(this);
    editedTimer_->setSingleShot(true);
    editedTimer_->setInterval(250);
    connect(editedTimer_, &QTimer::timeout, this, &RuleListEditor::rulesEdited);
    connect(this, &QTextEdit::textChanged, this, [this] {
        refreshMarks();
        gutter_->update();
        if (loading_) return;
        emit edited();
        editedTimer_->start();
    });

    completions_ = new QStandardItemModel(this);
    completer_ = new QCompleter(completions_, this);
    completer_->setWidget(this);
    completer_->setCompletionMode(QCompleter::PopupCompletion);
    completer_->setCaseSensitivity(Qt::CaseInsensitive);
    completer_->setFilterMode(Qt::MatchContains);
    completer_->setMaxVisibleItems(9);
    completer_->popup()->setObjectName(QStringLiteral("routeRuleCompletions"));
    completer_->popup()->setIconSize(QSize(16, 16));
    connect(completer_, qOverload<const QString &>(&QCompleter::activated), this, &RuleListEditor::insertCompletion);
    setRuleSetCatalog({});

    themeManager()->RegisterStyle(this, QStringLiteral(R"(
QTextEdit#routeRuleList {
    color: #F1F3F5; background: transparent; border: none;
    padding: 0; selection-background-color: #237AE9; selection-color: white;
}
)"));
    themeManager()->RegisterStyle(completer_->popup(), QStringLiteral(R"(
QListView#routeRuleCompletions {
    color: #F1F3F5; background: #1B1E23; border: 1px solid #3A4048; border-radius: %RADIUS_CONTROL%px;
    padding: 4px; outline: 0;
}
QListView#routeRuleCompletions::item { padding: 5px 8px; border-radius: %RADIUS_ITEM%px; }
QListView#routeRuleCompletions::item:selected { color: #F1F3F5; background: #263B55; }
)"));
    connect(themeManager(), &ThemeManager::themeChanged, this, &RuleListEditor::applyTheme);
}

QString RuleListEditor::displayLine(const QString &rule) {
    const auto [kind, value] = Configs::SplitRuleLine(rule);
    if (kind.isEmpty()) return rule;
    const QString bare = kind == QStringLiteral("suffix") ? QLatin1Char('.') + value : value;
    return Configs::NormalizeRuleLine(bare) == rule ? bare : rule;
}

QStringList RuleListEditor::parseText(const QString &text) {
    QStringList rules;
    QSet<QString> seen;
    for (const QString &line: text.split(QLatin1Char('\n'))) {
        auto info = classify(line);
        if (info.kind != Rule || seen.contains(info.rule)) continue;
        seen.insert(info.rule);
        rules.append(std::move(info.rule));
    }
    return rules;
}

QString RuleListEditor::withRules(const QString &text, const QStringList &rules) {
    const QStringList present = parseText(text);
    QStringList lines;
    for (const QString &rule: rules) {
        if (!present.contains(rule) && !lines.contains(displayLine(rule))) lines.append(displayLine(rule));
    }
    if (lines.isEmpty()) return text;
    QString result = text;
    if (!result.isEmpty() && !result.endsWith(QLatin1Char('\n'))) result += QLatin1Char('\n');
    return result + lines.join(QLatin1Char('\n'));
}

QString RuleListEditor::withoutRules(const QString &text, const QStringList &rules) {
    QStringList kept;
    for (const QString &line: text.split(QLatin1Char('\n'))) {
        const auto info = classify(line);
        if (info.kind == Rule && rules.contains(info.rule)) continue;
        kept.append(line);
    }
    return kept.join(QLatin1Char('\n'));
}

void RuleListEditor::setRules(const QStringList &rules) {
    QStringList lines;
    lines.reserve(rules.size());
    for (const QString &rule: rules) lines.append(displayLine(rule));
    load(lines.join(QLatin1Char('\n')));
}

void RuleListEditor::setDraft(const QString &text) {
    load(text);
}

void RuleListEditor::load(const QString &text) {
    loading_ = true;
    setPlainText(text);
    // Lines typed or pasted later take the format of the line they split from.
    document()->setUndoRedoEnabled(false);
    QTextCursor all(document());
    all.select(QTextCursor::Document);
    QTextBlockFormat spaced;
    spaced.setLineHeight(140, QTextBlockFormat::ProportionalHeight);
    all.mergeBlockFormat(spaced);
    document()->setUndoRedoEnabled(true);
    loading_ = false;
    editedTimer_->stop();
}

void RuleListEditor::appendRules(const QStringList &rules) {
    const QString current = toPlainText();
    const QString next = withRules(current, rules);
    if (next == current) return;
    QTextCursor cursor(document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(next.mid(current.size()));
    setTextCursor(cursor);
    ensureCursorVisible();
}

void RuleListEditor::removeRules(const QStringList &rules) {
    const QString current = toPlainText();
    const QString next = withoutRules(current, rules);
    if (next == current) return;
    QTextCursor cursor(document());
    cursor.select(QTextCursor::Document);
    cursor.insertText(next);
}

QStringList RuleListEditor::rules() const {
    return parseText(toPlainText());
}

QStringList RuleListEditor::selectedRules() const {
    const QTextCursor cursor = textCursor();
    QTextBlock block = document()->findBlock(cursor.selectionStart());
    QTextBlock last = document()->findBlock(cursor.selectionEnd());
    // A selection ending at the start of a line does not take that line along.
    if (cursor.hasSelection() && last != block && cursor.selectionEnd() == last.position()) last = last.previous();
    QStringList picked;
    for (; block.isValid(); block = block.next()) {
        auto info = classify(block.text());
        if (info.kind == Rule && !picked.contains(info.rule)) picked.append(std::move(info.rule));
        if (block == last) break;
    }
    return picked;
}

QList<int> RuleListEditor::unrecognisedLines() const {
    QList<int> lines;
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        if (!isBeingTyped(block) && classify(block.text()).kind == Invalid) lines.append(block.blockNumber() + 1);
    }
    return lines;
}

bool RuleListEditor::isBeingTyped(const QTextBlock &block) const {
    return hasFocus() && block == textCursor().block();
}

void RuleListEditor::setRuleSetCatalog(const QStringList &names) {
    completions_->clear();
    const auto colors = themeManager()->Colors();
    const auto add = [this](const QString &text, MaterialIcon::Glyph glyph, const QColor &tone) {
        completions_->appendRow(new QStandardItem(MaterialIcon::icon(glyph, tone, 16), text));
    };
    for (const QString &prefix: canonicalPrefixes()) add(prefix, MaterialIcon::Glyph::Code, colors.textMuted);
    for (const QString &name: names) {
        const bool geoip = name.startsWith(QStringLiteral("geoip-"));
        add(name, geoip ? MaterialIcon::Glyph::Public : MaterialIcon::Glyph::List, geoip ? kNetwork : kRuleSets);
    }
}

int RuleListEditor::gutterWidth() const {
    const QFontMetrics metrics(tagFont(font()));
    int widest = metrics.horizontalAdvance(QStringLiteral("?"));
    for (const QString &rule: {QStringLiteral("domain:a"), QStringLiteral("suffix:a"), QStringLiteral("keyword:a"),
                               QStringLiteral("regex:a"), QStringLiteral("ruleset:a"), QStringLiteral("ruleset:geoip-a"),
                               QStringLiteral("ip:a"), QStringLiteral("processName:a")}) {
        widest = qMax(widest, metrics.horizontalAdvance(kindLook(rule).tag));
    }
    return widest + 12 + 18;
}

void RuleListEditor::paintGutter(QPaintEvent *event) {
    QPainter painter(gutter_);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto colors = themeManager()->Colors();
    const QRect area = event->rect();
    painter.setPen(colors.border);
    painter.drawLine(QPointF(gutter_->width() - 0.5, area.top()), QPointF(gutter_->width() - 0.5, area.bottom() + 1));

    const QFont font = tagFont(this->font());
    const QFontMetricsF metrics(font);
    painter.setFont(font);
    const qreal pillHeight = metrics.height() + 2;
    const qreal scrolled = verticalScrollBar()->value();
    for (QTextBlock block = cursorForPosition(QPoint(0, area.top())).block(); block.isValid(); block = block.next()) {
        const QTextLayout *layout = block.layout();
        if (layout == nullptr || layout->lineCount() == 0) continue;
        // The text line, not the block: proportional line height puts its extra room below the glyphs.
        const QRectF line = layout->lineAt(0).rect().translated(layout->position()).translated(0, -scrolled);
        if (line.top() > area.bottom()) break;
        if (line.bottom() < area.top()) continue;
        const auto info = classify(block.text());
        QString tag;
        QColor tone;
        if (info.kind == Rule) {
            const auto look = kindLook(info.rule);
            tag = look.tag;
            tone = look.tone;
        } else if (info.kind == Invalid && !isBeingTyped(block)) {
            tag = QStringLiteral("?");
            tone = colors.danger;
        }
        if (tag.isEmpty()) continue;
        // The card tones are tuned for dark surfaces; on a light one the tag text needs pulling darker to stay legible.
        tone = ContrastSeparated(tone, colors.surface, 4.5);
        const qreal width = metrics.horizontalAdvance(tag) + 12;
        const QRectF pill(gutter_->width() - 8 - width, line.center().y() - pillHeight / 2, width, pillHeight);
        QColor fill = tone;
        fill.setAlphaF(0.18f);
        const qreal radius = qMin<qreal>(colors.radiusPill, pillHeight / 2.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(pill, radius, radius);
        painter.setPen(tone);
        painter.drawText(pill, Qt::AlignCenter, tag);
    }
}

void RuleListEditor::refreshMarks() {
    const auto colors = themeManager()->Colors();
    QList<QTextEdit::ExtraSelection> marks;
    if (hasFocus()) {
        QTextEdit::ExtraSelection current;
        QColor line = colors.text;
        line.setAlphaF(0.045f);
        current.format.setBackground(line);
        current.format.setProperty(QTextFormat::FullWidthSelection, true);
        current.cursor = textCursor();
        current.cursor.clearSelection();
        marks.append(current);
    }
    QColor tint = colors.danger;
    tint.setAlphaF(0.12f);
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        if (block.userState() != Invalid || isBeingTyped(block)) continue;
        QTextEdit::ExtraSelection wrong;
        wrong.format.setBackground(tint);
        wrong.format.setProperty(QTextFormat::FullWidthSelection, true);
        wrong.cursor = QTextCursor(block);
        marks.append(wrong);
    }
    setExtraSelections(marks);
}

void RuleListEditor::resizeEvent(QResizeEvent *event) {
    QTextEdit::resizeEvent(event);
    const QRect contents = contentsRect();
    gutter_->setGeometry(contents.left(), contents.top(), gutterWidth(), contents.height());
}

QString RuleListEditor::tokenBeforeCursor(int *start) const {
    const QTextCursor cursor = textCursor();
    const QString line = cursor.block().text();
    const int position = cursor.positionInBlock();
    int first = 0;
    while (first < position && line.at(first).isSpace()) ++first;
    if (start != nullptr) *start = cursor.block().position() + first;
    return line.mid(first, position - first);
}

void RuleListEditor::updateCompletion(bool force) {
    auto *popup = completer_->popup();
    const QString token = tokenBeforeCursor(nullptr);
    QString prefix = token;
    // Past a prefix only rule-set names are worth offering.
    if (const qsizetype colon = token.indexOf(QLatin1Char(':')); colon > 0) {
        if (Configs::ruleLineAliases().value(token.left(colon).trimmed().toLower()) != QStringLiteral("ruleset")) {
            popup->hide();
            return;
        }
        prefix = token.mid(colon + 1).trimmed();
    }
    if (prefix.contains(QLatin1Char(' ')) || (!force && prefix.size() < 2)) {
        popup->hide();
        return;
    }
    completer_->setCompletionPrefix(prefix);
    const int count = completer_->completionCount();
    if (count == 0 || (count == 1 && completer_->currentCompletion().compare(prefix, Qt::CaseInsensitive) == 0)) {
        popup->hide();
        return;
    }
    popup->setCurrentIndex(completer_->completionModel()->index(0, 0));
    QRect at = cursorRect();
    at.translate(viewport()->geometry().topLeft());
    at.setWidth(qMax(260, popup->sizeHintForColumn(0) + popup->verticalScrollBar()->sizeHint().width() + 28));
    completer_->complete(at);
}

void RuleListEditor::insertCompletion(const QString &completion) {
    int start = 0;
    const QString token = tokenBeforeCursor(&start);
    QTextCursor cursor = textCursor();
    const int end = cursor.position();
    int from = start;
    // A rule-set name after a typed prefix replaces only the value.
    if (const qsizetype colon = token.indexOf(QLatin1Char(':')); colon > 0 && !completion.endsWith(QLatin1Char(':')))
        from = start + static_cast<int>(colon) + 1;
    cursor.setPosition(from);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    cursor.insertText(completion);
    setTextCursor(cursor);
    if (completion.endsWith(QLatin1Char(':'))) QTimer::singleShot(0, this, [this] { updateCompletion(true); });
}

void RuleListEditor::keyPressEvent(QKeyEvent *event) {
    if (completer_->popup()->isVisible()) {
        switch (event->key()) {
            case Qt::Key_Enter:
            case Qt::Key_Return:
            case Qt::Key_Escape:
            case Qt::Key_Tab:
            case Qt::Key_Backtab:
                // The completer takes these from its popup.
                event->ignore();
                return;
            default:
                break;
        }
    }
    if (event->key() == Qt::Key_Space && (event->modifiers() & Qt::ControlModifier)) {
        updateCompletion(true);
        return;
    }
    QTextEdit::keyPressEvent(event);
    const bool typed = (!event->text().isEmpty() && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) ||
                       event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete;
    if (typed) updateCompletion(false);
}

void RuleListEditor::contextMenuEvent(QContextMenuEvent *event) {
    // Outside the selection a right-click acts on the line it lands on, as in a list.
    // Delivered through the viewport, so the position is already in its coordinates.
    const QTextCursor clicked = cursorForPosition(event->pos());
    const QTextCursor current = textCursor();
    if (!current.hasSelection() || clicked.position() < current.selectionStart() || clicked.position() > current.selectionEnd())
        setTextCursor(clicked);
    QMenu *menu = createStandardContextMenu(event->pos());
    if (extendContextMenu) extendContextMenu(menu);
    menu->exec(event->globalPos());
    delete menu;
}

bool RuleListEditor::event(QEvent *event) {
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        // Over the tags too: the gutter shares the line's height, so only the line is looked up.
        const QPoint inViewport(0, viewport()->mapFrom(this, help->pos()).y());
        const QTextBlock block = cursorForPosition(inViewport).block();
        const QRectF blockRect = document()->documentLayout()->blockBoundingRect(block).translated(0, -verticalScrollBar()->value());
        const bool onLine = inViewport.y() >= blockRect.top() && inViewport.y() <= blockRect.bottom();
        const auto info = classify(block.text());
        if (info.kind == Invalid && onLine) {
            QToolTip::showText(help->globalPos(), unrecognisedHint(), this);
        } else if (info.kind == Rule && onLine) {
            QToolTip::showText(help->globalPos(), QStringLiteral("<b>%1</b><br>%2").arg(info.rule.toHtmlEscaped(), kindLook(info.rule).hint.toHtmlEscaped()), this);
        } else {
            QToolTip::hideText();
        }
        return true;
    }
    if (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut) {
        refreshMarks();
        gutter_->update();
        emit linesSettled();
    }
    return QTextEdit::event(event);
}

void RuleListEditor::applyTheme() {
    if (auto *highlighter = document()->findChild<QSyntaxHighlighter *>()) highlighter->rehighlight();
    QStringList names;
    for (int row = 0; row < completions_->rowCount(); ++row) {
        const QString text = completions_->item(row)->text();
        if (!canonicalPrefixes().contains(text)) names.append(text);
    }
    setRuleSetCatalog(names);
    refreshMarks();
    gutter_->update();
}
