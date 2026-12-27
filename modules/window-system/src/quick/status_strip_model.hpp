// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/custom_chrome.hpp>

#include <glass_ui/list_model.hpp>

#include <QStringList>

namespace window_system::quick {

// What the status strip of a window says, the most important first: the items of
// the host, the message (or a transient one) and what the window holds.
class StatusStripModel final : public glass_ui::ListModel {
    Q_OBJECT
public:
    enum Role { Id = Qt::UserRole, Text, Tip, Command };
    using ListModel::ListModel;

    void setMessage(const QString& message, const QString& transient);
    void setWorkspace(const QString& title, int tabCount);
    void setItems(const QVector<StatusItem>& items, const QStringList& hidden);

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(shown_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    void show();
    QString message_, workspace_;
    QVector<StatusItem> items_;
    QStringList hidden_;
    QVector<StatusItem> shown_;
};

} // namespace window_system::quick
