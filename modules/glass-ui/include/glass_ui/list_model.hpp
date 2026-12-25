// SPDX-License-Identifier: MIT
#pragma once

#include <QAbstractListModel>

#include <algorithm>

namespace glass_ui {

// For models of a Table or a list: takes new rows without a reset, so the
// view stays where it is and keeps what is selected.
class ListModel : public QAbstractListModel {
    Q_OBJECT

public:
    using QAbstractListModel::QAbstractListModel;

signals:
    // All rows are what they should be. Rows that were exchanged are others for
    // a view, so what is selected by what it is about is looked up again here.
    void updated();

protected:
    // Makes `rows`, what the model shows, the same as `now`. `same` tells
    // whether two rows are about the same thing, whatever is new about it.
    // Rows between the first and the last that differ are exchanged. Who hears
    // of the changes must not change the model; that has to wait for updated().
    template <typename Row, typename Same>
    void update(QList<Row>& rows, const QList<Row>& now, Same same)
    {
        Q_ASSERT(!updating_);
        updating_ = true;
        const int most = int(std::min(rows.size(), now.size()));
        int first = 0;
        while (first < most && same(rows[first], now[first]))
            ++first;
        int last = 0; // How many at the end are the same.
        while (last < most - first && same(rows[rows.size() - 1 - last], now[now.size() - 1 - last]))
            ++last;
        if (const int end = int(rows.size()) - last; end > first) {
            beginRemoveRows({}, first, end - 1);
            rows.remove(first, end - first);
            endRemoveRows();
        }
        if (const int end = int(now.size()) - last; end > first) {
            beginInsertRows({}, first, end - 1);
            rows = now;
            endInsertRows();
        } else {
            rows = now;
        }
        if (!rows.isEmpty())
            emit dataChanged(index(0), index(int(rows.size()) - 1));
        updating_ = false;
        emit updated();
    }

private:
    bool updating_ = false;
};

} // namespace glass_ui
