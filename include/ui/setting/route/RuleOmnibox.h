#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QList>
#include <QPointer>
#include <QStringList>
#include <QWidget>

#include <functional>

#include "include/ui/setting/ApplicationPickerDialog.h"
#include "include/ui/widget/MaterialIcon.h"

class QFrame;
class QLabel;
class QLineEdit;
class QScrollArea;
class QVariantAnimation;

// One field to find a rule or add one: it lists what already matches, and says in plain words what the typed text would add.
class RuleOmnibox final : public QWidget {
    Q_OBJECT

public:
    // A rule that already exists somewhere in the profile.
    struct Found {
        QString rule;
        int action = 0;
        // Shown beside it: which action holds it, and that action's tone.
        QString actionTitle;
        QString tone;
        // In the action on screen: its card already shows it, so it is only kept from being offered again.
        bool here = false;
    };

    explicit RuleOmnibox(QWidget *parent = nullptr);

    void setRuleSetCatalog(const QStringList &names);
    // Programs to offer by name. Left unset, the computer's own are scanned in the background whenever the field takes focus.
    void setApplications(const QList<InstalledApplications::Entry> &applications);
    void focusInput();
    // Shown under the field until the next edit.
    void setFeedback(const QString &text);
    [[nodiscard]] QString text() const;

    // Asked on every edit for the rules that match the typed text, in every action.
    std::function<QList<Found>(const QString &needle)> findExisting;

    // Canonical rules of a typed or pasted list; a bare site name means the site with its subdomains.
    [[nodiscard]] static QStringList rulesOfList(const QString &text, QStringList *unrecognised = nullptr);
    // What a rule is called on a row or a chip: its value, a path cut to the file name.
    [[nodiscard]] static QString displayValue(const QString &rule);

signals:
    void rulesChosen(const QStringList &rules);
    void foundChosen(const QString &rule, int action);
    // The typed text, for whoever narrows a view to it.
    void filterChanged(const QString &text);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    class Clip;

    struct Suggestion {
        QStringList rules;
        QString title;
        QString detail;
        QString tag;
        QString tone;
        MaterialIcon::Glyph glyph = MaterialIcon::Glyph::Public;
        QColor glyphTone;
        // Set for a program found on this computer, whose own icon then replaces the glyph.
        QString executable;
        // Found on this computer: listed in a block of its own, ahead of the rest.
        bool program = false;
    };

    [[nodiscard]] QList<Suggestion> suggestionsFor(const QString &typed) const;
    [[nodiscard]] Suggestion describe(const QString &rule) const;
    QWidget *addRow(const Suggestion &look, int index);
    void addHeader(const QString &text);
    // keepCurrent: the rows are rebuilt behind the user's back, so the selection must not jump.
    void refresh(bool keepCurrent = false);
    [[nodiscard]] QStringList rulesAt(int index) const;
    void loadApplications();
    void setCurrent(int index);
    void choose(int index);
    void showPopup();
    void hidePopup();
    void revealPopup();
    void scrollToCurrent();

    // The one frame around the field and its suggestions, so the two read as a single control.
    QFrame *shell_ = nullptr;
    QFrame *field_ = nullptr;
    QLineEdit *edit_ = nullptr;
    QLabel *feedback_ = nullptr;
    // Part of the layout, not an overlay: the cards move down, so what the search narrows them to stays in view.
    Clip *popup_ = nullptr;
    // The rows scroll here: laid out bare, a short window squeezed them until their two lines overlapped.
    QScrollArea *list_ = nullptr;
    QWidget *rowsHost_ = nullptr;
    QVariantAnimation *reveal_ = nullptr;
    // Still visible while it folds away, so isVisible() would call a closing popup open.
    bool popupOpen_ = false;
    // Selectable rows: the found ones first, then the suggestions.
    QList<QWidget *> rows_;
    QList<QWidget *> headers_;
    QList<Found> found_;
    QList<Suggestion> suggestions_;
    QStringList catalog_;
    QList<InstalledApplications::Entry> applications_;
    // A list handed in is never replaced by a scan, and its icons must not send anyone scanning the machine.
    bool applicationsFixed_ = false;
    bool applicationsScanned_ = false;
    bool scanning_ = false;
    QElapsedTimer sinceScan_;
    int current_ = 0;
    // Moved there by the user, rather than left on the first suggestion.
    bool currentPicked_ = false;
    bool focused_ = false;
};
