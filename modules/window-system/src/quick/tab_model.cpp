// SPDX-License-Identifier: MIT
#include "tab_model.hpp"

#include <algorithm>

namespace window_system::quick {
namespace {

enum Role { TabId = Qt::UserRole, Pinned, Folder, Head, Tint, Title, Symbol, Count, Folded };

// Never the id of a tab.
const QUuid& guestId()
{
    static const QUuid id = QUuid::createUuid();
    return id;
}

} // namespace

QHash<int, QByteArray> TabModel::roleNames() const
{
    return {{TabId, "tabId"}, {Pinned, "pinned"}, {Folder, "folder"}, {Head, "head"}, {Tint, "tint"},
            {Title, "title"}, {Symbol, "symbol"}, {Count, "count"}, {Folded, "folded"}};
}

QVariant TabModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid()) return {};
    const auto& row = rows_.at(index.row());
    switch (role) {
    case TabId: return number(row.id);
    case Pinned: return row.pinned;
    case Folder: return number(row.folder);
    case Head: return row.head;
    case Tint: return row.tint;
    case Title: return row.title;
    case Symbol: return row.symbol;
    case Count: return row.count;
    case Folded: return row.folded;
    default: return {};
    }
}

void TabModel::show(const QList<TabRow>& rows)
{
    auto all = rows;
    if (guest_) all.append(*guest_);
    apply(std::move(all));
}

void TabModel::apply(QList<TabRow> rows)
{
    const auto place = [](const QList<TabRow>& in, QUuid id) {
        return int(std::ranges::find(in, id, &TabRow::id) - in.begin());
    };
    for (const auto& row : rows)
        if (int& number = numbers_[row.id]; number == 0) number = ++last_;
    for (int index = int(rows_.size()) - 1; index >= 0; --index) {
        if (place(rows, rows_.at(index).id) < rows.size()) continue;
        const auto id = rows_.at(index).id;
        beginRemoveRows({}, index, index);
        rows_.removeAt(index);
        endRemoveRows();
        numbers_.remove(id);
    }
    for (int index = 0; index < rows.size(); ++index) {
        const int now = place(rows_, rows.at(index).id);
        if (now == rows_.size()) {
            beginInsertRows({}, index, index);
            rows_.insert(index, rows.at(index));
            endInsertRows();
        } else if (now == index + 1 && place(rows, rows_.at(index).id) > now) {
            // The one here goes further down: that is one move, not one for
            // each row that it passes.
            const int to = int(std::min<qsizetype>(place(rows, rows_.at(index).id), rows_.size() - 1));
            beginMoveRows({}, index, index, {}, to + 1);
            rows_.move(index, to);
            endMoveRows();
        } else if (now != index) {
            beginMoveRows({}, now, now, {}, index);
            rows_.move(now, index);
            endMoveRows();
        }
        if (rows_.at(index) == rows.at(index)) continue;
        rows_[index] = rows.at(index);
        emit dataChanged(this->index(index), this->index(index));
    }
}

int TabModel::welcome(TabRow guest)
{
    Q_ASSERT(!guest_);
    guest.id = guestId();
    if (guest.head) guest.folder = guest.id;
    guest_ = std::move(guest);
    show(QList<TabRow>(rows_));
    return number(guestId());
}

void TabModel::dismissGuest()
{
    if (!guest_) return;
    guest_.reset();
    apply(rows_.first(rows_.size() - 1));
}

void TabModel::adoptGuest(QUuid id)
{
    Q_ASSERT(guest_ && !numbers_.contains(id));
    guest_.reset();
    numbers_.insert(id, numbers_.take(guestId()));
    auto& row = rows_.last();
    row.id = id;
    if (row.head) row.folder = id;
}

} // namespace window_system::quick
