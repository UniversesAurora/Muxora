// SPDX-License-Identifier: MIT
#pragma once

#include <QAbstractListModel>
#include <QColor>
#include <QHash>
#include <QUuid>

#include <optional>

namespace window_system::quick {

// A tab in a bar, or the head of a folder of them.
struct TabRow {
    QUuid id;
    bool pinned = false;
    bool head = false;
    QUuid folder; // Of its head as well.
    QColor tint = Qt::transparent;
    QString title;
    QString symbol; // A name in the SymbolSet of GlassUi.
    int count = 1;  // Of the tabs in a folder, or of all that are carried as one.
    bool folded = false;
    bool operator==(const TabRow&) const = default;
};

// What a TabBar of GlassUi shows. It knows its tabs by a number, which stays
// the same as long as the tab is in it.
class TabModel final : public QAbstractListModel {
    Q_OBJECT
public:
    using QAbstractListModel::QAbstractListModel;

    // Moves, adds and removes single rows, so that the tabs glide.
    void show(const QList<TabRow>& rows);
    // Tabs that are carried over the bar, as one: at the end, whatever show()
    // gets, until they leave or turn into the tab or folder of the next show().
    int welcome(TabRow guest);
    void dismissGuest();
    void adoptGuest(QUuid id);
    [[nodiscard]] const std::optional<TabRow>& guest() const { return guest_; }

    [[nodiscard]] const QList<TabRow>& rows() const { return rows_; }
    [[nodiscard]] int number(QUuid id) const { return numbers_.value(id); } // 0 for none
    [[nodiscard]] QUuid id(int number) const { return numbers_.key(number); }

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(rows_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    void apply(const QList<TabRow>& rows);

    QList<TabRow> rows_;
    std::optional<TabRow> guest_;
    QHash<QUuid, int> numbers_;
    int last_ = 0;
};

} // namespace window_system::quick
