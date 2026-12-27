// SPDX-License-Identifier: MIT
#pragma once

#include "commands/menu_description.hpp"

#include <glass_ui/list_model.hpp>

namespace window_system::quick {

// The buttons that a strip shows.
class ToolStripModel final : public glass_ui::ListModel {
    Q_OBJECT
public:
    enum Role { Command = Qt::UserRole, Title, Icon, Tip, Enabled, Checked };
    using ListModel::ListModel;

    void show(const QVector<MenuItemDescription>& buttons);
    [[nodiscard]] const QVector<MenuItemDescription>& buttons() const { return buttons_; }

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(buttons_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    QVector<MenuItemDescription> buttons_;
};

} // namespace window_system::quick
