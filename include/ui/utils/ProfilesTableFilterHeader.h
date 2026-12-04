#pragma once

#include <algorithm>
#include <array>

#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QVector>
#include <QScrollBar>
#include <QToolButton>
#include <QStyle>

#include "include/ui/utils/ProfilesTableModel.h"

class ProfilesTableFilterHeader : public QHeaderView {
    Q_OBJECT
public:
    explicit ProfilesTableFilterHeader(QWidget *parent = nullptr)
        : QHeaderView(Qt::Horizontal, parent) {
        setSectionsClickable(true);
        setSortIndicatorShown(true);
        setDefaultAlignment(Qt::AlignHCenter | Qt::AlignTop);

        type_filter = new QLineEdit(this->viewport());
        type_filter->setPlaceholderText(tr("Filter..."));
        type_filter->setClearButtonEnabled(true);
        connect(type_filter, &QLineEdit::textChanged, [this](const QString &text) {
            emit typeFilterChanged(text);
        });

        address_filter = new QLineEdit(this->viewport());
        address_filter->setPlaceholderText(tr("Filter..."));
        address_filter->setClearButtonEnabled(true);
        connect(address_filter, &QLineEdit::textChanged, [this](const QString &text) {
            emit addressFilterChanged(text);
        });

        name_filter = new QLineEdit(this->viewport());
        name_filter->setPlaceholderText(tr("Filter..."));
        name_filter->setClearButtonEnabled(true);
        connect(name_filter, &QLineEdit::textChanged, [this](const QString &text) {
            emit nameFilterChanged(text);
        });

        test_filter = new QLineEdit(this->viewport());
        test_filter->setPlaceholderText(tr("Filter by country or service..."));
        test_filter->setToolTip(tr("Countries or working services, e.g. \"!RU gemini+US\" (Gemini sees US); \"!netflix\" finds refusals."));
        test_filter->setClearButtonEnabled(true);
        connect(test_filter, &QLineEdit::textChanged, [this](const QString &text) {
            emit testFilterChanged(text);
        });

        for (QLineEdit *edit: filterEdits()) edit->installEventFilter(this);

        connect(this, &QHeaderView::sectionResized, this, &ProfilesTableFilterHeader::adjustPositions);
        connect(this, &QHeaderView::sectionMoved, this, [this] {
            adjustPositions();
            updateFilterTabOrder();
        });

        setFiltersVisible(false);
    }

    void setLastFilterColumn(int column) {
        // The former combined test column (3) held the country filter.
        if (!m_comfortable && column == ProfilesTableModel::ColLatency) column = ProfilesTableModel::ColExitIP;
        const int fallback = m_comfortable ? ProfilesTableModel::ColcServer : ProfilesTableModel::ColName;
        m_lastFilterColumn = editForColumn(column) ? column : fallback;
    }

    bool filtersVisible() const { return m_filtersVisible; }

    // Comfortable rows expose two filter fields: the Server column and the country one.
    void setRowStyle(bool comfortable) {
        if (m_comfortable == comfortable) return;
        m_comfortable = comfortable;
        m_lastFilterColumn = comfortable ? ProfilesTableModel::ColcServer : ProfilesTableModel::ColName;
        setFiltersVisible(m_filtersVisible);
    }

    // Logical columns in display order; empty while that is the model order.
    QList<int> columnOrder() const {
        QList<int> order;
        bool moved = false;
        for (int visual = 0; visual < count(); ++visual) {
            order << logicalIndex(visual);
            moved |= order.last() != visual;
        }
        return moved ? order : QList<int>{};
    }

    // Unknown and repeated columns are skipped; the ones left out follow in model order.
    void setColumnOrder(const QList<int> &order) {
        QList<int> wanted;
        for (const int column: order) {
            if (column >= 0 && column < count() && !wanted.contains(column)) wanted << column;
        }
        for (int column = 0; column < count(); ++column) {
            if (!wanted.contains(column)) wanted << column;
        }
        bool moved = false;
        for (int visual = 0; visual < wanted.size(); ++visual) {
            const int from = visualIndex(wanted[visual]);
            if (from == visual) continue;
            moveSection(from, visual);
            moved = true;
        }
        if (moved) emit columnOrderChanged();
    }

    void focusLastFilterField() {
        if (!m_filtersVisible) return;
        QLineEdit *edit = editForColumn(m_lastFilterColumn);
        // A column index saved under the other row style has no field here.
        if (edit == nullptr) edit = editForColumn(m_comfortable ? ProfilesTableModel::ColcServer
                                                                : ProfilesTableModel::ColName);
        if (!edit || isSectionHidden(columnOf(edit))) {
            edit = nullptr;
            for (auto *candidate: filterEditsOnScreen()) {
                if (editForColumn(columnOf(candidate)) == candidate && !isSectionHidden(columnOf(candidate))) {
                    edit = candidate;
                    break;
                }
            }
        }
        if (!edit) {
            emit focusTableRequested(false);
            return;
        }
        // Tab/Backtab/Shortcut focus reasons make QLineEdit select all; OtherFocusReason does not.
        edit->setFocus(Qt::OtherFocusReason);
        edit->end(false);
    }

    QSize sizeHint() const override {
        QSize s = QHeaderView::sizeHint();
        // Keep a right-clickable header even when every column has been unchecked.
        s.setHeight(qMax(s.height(), fontMetrics().height() + 2 * style()->pixelMetric(QStyle::PM_HeaderMargin, nullptr, this)));
        if (m_filtersVisible) {
            s.setHeight(s.height() + 32);
        }
        return s;
    }

protected:
    void updateGeometries() override {
        QHeaderView::updateGeometries();
        adjustPositions();
    }

    bool eventFilter(QObject *obj, QEvent *event) override {
        if (!qobject_cast<QLineEdit *>(obj)) return QHeaderView::eventFilter(obj, event);

        // Window shortcuts resolve before the key reaches the field, so bare Return/Del would fire menu actions.
        if (event->type() == QEvent::ShortcutOverride) {
            if (!isTextEditingKey(static_cast<QKeyEvent *>(event))) {
                return QHeaderView::eventFilter(obj, event);
            }
            event->accept();
            return true;
        }

        if (event->type() == QEvent::KeyPress) {
            switch (static_cast<QKeyEvent *>(event)->key()) {
                case Qt::Key_Escape:
                    emit closeRequested();
                    return true;
                case Qt::Key_Down:
                    emit focusTableRequested(true);
                    return true;
                default:
                    break;
            }
        }
        return QHeaderView::eventFilter(obj, event);
    }

public slots:
    void setFiltersVisible(bool visible) {
        m_filtersVisible = visible;

        QLineEdit *focused = focusedEdit();
        if (!visible) {
            if (focused) {
                m_lastFilterColumn = columnOf(focused);
                emit lastFilterColumnChanged(m_lastFilterColumn);
            }
            for (QLineEdit *edit: filterEdits()) edit->clear();
        }

        if (auto btn = qobject_cast<QToolButton *>(sender())) {
            btn->setToolTip(QString("%1 (%2)").arg(visible ? tr("Disable Filter") : tr("Enable Filter"), QKeySequence(QKeySequence::Find).toString(QKeySequence::NativeText)));
        }

        for (QLineEdit *edit: filterEdits()) edit->setVisible(visible && editForColumn(columnOf(edit)) == edit);

        emit geometriesChanged();
        adjustPositions();

        if (visible)
            focusLastFilterField();
        else if (focused)
            emit focusTableRequested(false);
    }

    void adjustPositions() {
        if (m_comfortable) {
            if (!m_filtersVisible || count() <= ProfilesTableModel::ColcPing) return;
            const int comfortableHeight = 24;
            const int comfortableTop = height() - comfortableHeight - 4;
            const auto placeComfortable = [&](QLineEdit *edit, int section) {
                edit->setGeometry(sectionViewportPosition(section) + 2, comfortableTop,
                                  sectionSize(section) - 4, comfortableHeight);
            };
            placeComfortable(name_filter, ProfilesTableModel::ColcServer);
            placeComfortable(test_filter, ProfilesTableModel::ColcPing);
            return;
        }
        if (!m_filtersVisible || !address_filter || !name_filter || !type_filter || !test_filter || count() <= ProfilesTableModel::ColExitIP) {
            return;
        }

        const int editHeight = 24;
        const int topPos = height() - editHeight - 4;
        QLineEdit *hiddenFocus = nullptr;

        auto place = [&](QLineEdit *edit, int section) {
            const bool visible = !isSectionHidden(section);
            if (!visible) {
                if (edit->hasFocus()) hiddenFocus = edit;
                edit->clear();
            }
            edit->setVisible(visible);
            if (!visible) return;
            edit->setGeometry(sectionViewportPosition(section) + 2, topPos, sectionSize(section) - 4, editHeight);
        };
        place(type_filter, ProfilesTableModel::ColType);
        place(address_filter, ProfilesTableModel::ColAddress);
        place(name_filter, ProfilesTableModel::ColName);
        place(test_filter, ProfilesTableModel::ColExitIP);
        if (hiddenFocus) focusLastFilterField();
    }

signals:
    void typeFilterChanged(const QString &text);
    void addressFilterChanged(const QString &text);
    void nameFilterChanged(const QString &text);
    void testFilterChanged(const QString &text);
    void focusTableRequested(bool selectFirst);
    void lastFilterColumnChanged(int column);
    void columnOrderChanged();
    // The checkable toolbutton owns the visible state, so it has to be the one to untoggle us.
    void closeRequested();

private:
    std::array<QLineEdit *, 4> filterEdits() const {
        return {type_filter, address_filter, name_filter, test_filter};
    }

    std::array<QLineEdit *, 4> filterEditsOnScreen() const {
        auto edits = filterEdits();
        std::ranges::sort(edits, {}, [this](QLineEdit *edit) { return visualIndex(columnOf(edit)); });
        return edits;
    }

    void updateFilterTabOrder() {
        const auto edits = filterEditsOnScreen();
        for (size_t i = 1; i < edits.size(); ++i) setTabOrder(edits[i - 1], edits[i]);
    }

    static bool isTextEditingKey(QKeyEvent *key) {
        if (!(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
            return key->key() < Qt::Key_F1 || key->key() > Qt::Key_F35;
        }
        for (auto standard: {QKeySequence::SelectAll, QKeySequence::Copy, QKeySequence::Cut,
                             QKeySequence::Paste, QKeySequence::Undo, QKeySequence::Redo,
                             QKeySequence::MoveToStartOfLine, QKeySequence::MoveToEndOfLine,
                             QKeySequence::SelectStartOfLine, QKeySequence::SelectEndOfLine,
                             QKeySequence::DeleteStartOfWord, QKeySequence::DeleteEndOfWord}) {
            if (key->matches(standard)) return true;
        }
        return false;
    }

    QLineEdit *focusedEdit() const {
        for (QLineEdit *edit: filterEdits()) {
            if (edit->hasFocus()) return edit;
        }
        return nullptr;
    }

    QLineEdit *editForColumn(int column) const {
        if (m_comfortable) {
            // Type and address fold into the Server column, where the global search covers them.
            if (column == ProfilesTableModel::ColcServer) return name_filter;
            if (column == ProfilesTableModel::ColcPing) return test_filter;
            return nullptr;
        }
        switch (column) {
            case ProfilesTableModel::ColType:
                return type_filter;
            case ProfilesTableModel::ColAddress:
                return address_filter;
            case ProfilesTableModel::ColName:
                return name_filter;
            case ProfilesTableModel::ColExitIP:
                return test_filter;
            default:
                return nullptr;
        }
    }

    int columnOf(QLineEdit *edit) const {
        if (m_comfortable) {
            if (edit == name_filter) return ProfilesTableModel::ColcServer;
            if (edit == test_filter) return ProfilesTableModel::ColcPing;
            return -1;
        }
        if (edit == type_filter) return ProfilesTableModel::ColType;
        if (edit == address_filter) return ProfilesTableModel::ColAddress;
        if (edit == name_filter) return ProfilesTableModel::ColName;
        if (edit == test_filter) return ProfilesTableModel::ColExitIP;
        return -1;
    }

    QLineEdit *type_filter;
    QLineEdit *address_filter;
    QLineEdit *name_filter;
    QLineEdit *test_filter;
    bool m_filtersVisible = false;
    bool m_comfortable = false;
    int m_lastFilterColumn = ProfilesTableModel::ColName;
};
