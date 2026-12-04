#pragma once

#include <QTextEdit>
#include <QStringList>

#include <functional>

class QCompleter;
class QMenu;
class QStandardItemModel;
class QTextBlock;
class QTimer;

// The simple editor's rules as plain text: one rule per line, recognised while it is typed.
class RuleListEditor final : public QTextEdit {
    Q_OBJECT

public:
    explicit RuleListEditor(QWidget *parent = nullptr);

    // The shortest line that reads back as `rule`: the prefix goes wherever the value alone says what it is.
    [[nodiscard]] static QString displayLine(const QString &rule);
    // Rules in line order, without duplicates, comments or lines that are not rules.
    [[nodiscard]] static QStringList parseText(const QString &text);
    // Appends the display lines of `rules` to `text`, skipping rules it already holds.
    [[nodiscard]] static QString withRules(const QString &text, const QStringList &rules);
    // Drops the lines holding `rules`; every other line stays as typed.
    [[nodiscard]] static QString withoutRules(const QString &text, const QStringList &rules);

    void setRules(const QStringList &rules);
    void setDraft(const QString &text);
    // Adds the rules as typed lines, so the addition can be undone.
    void appendRules(const QStringList &rules);
    // Takes the lines holding `rules` out, as an edit that can be undone.
    void removeRules(const QStringList &rules);
    [[nodiscard]] QStringList rules() const;
    // Rules on the lines the selection touches, or on the cursor's line.
    [[nodiscard]] QStringList selectedRules() const;
    // One-based numbers of the lines that are neither rules, comments nor blank.
    [[nodiscard]] QList<int> unrecognisedLines() const;
    void setRuleSetCatalog(const QStringList &names);

    // Called with the context menu before it opens.
    std::function<void(QMenu *)> extendContextMenu;

signals:
    // Every user edit, at once; programmatic loads stay silent.
    void edited();
    // After a pause in typing.
    void rulesEdited();
    // The cursor left a line or the editor, so which lines count as unrecognised may have changed.
    void linesSettled();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    bool event(QEvent *event) override;

private:
    friend class RuleListGutter;
    void load(const QString &text);
    void paintGutter(QPaintEvent *event);
    [[nodiscard]] int gutterWidth() const;
    void refreshMarks();
    void updateCompletion(bool force);
    void insertCompletion(const QString &completion);
    // The line's text from its first non-blank character to the cursor, and where it starts.
    [[nodiscard]] QString tokenBeforeCursor(int *start) const;
    void applyTheme();
    // The cursor's line while the editor has focus: it is still being typed, so it is not marked wrong yet.
    [[nodiscard]] bool isBeingTyped(const QTextBlock &block) const;

    QWidget *gutter_ = nullptr;
    QCompleter *completer_ = nullptr;
    QStandardItemModel *completions_ = nullptr;
    QTimer *editedTimer_ = nullptr;
    bool loading_ = false;
    int typedLine_ = -1;
};
