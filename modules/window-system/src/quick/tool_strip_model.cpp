// SPDX-License-Identifier: MIT
#include "tool_strip_model.hpp"

namespace window_system::quick {

void ToolStripModel::show(const QVector<MenuItemDescription>& buttons)
{
    update(buttons_, buttons, [](const auto& a, const auto& b) { return a.id == b.id; });
}

QVariant ToolStripModel::data(const QModelIndex& index, int role) const
{
    const auto& button = buttons_.at(index.row());
    switch (role) {
    case Command: return button.id;
    case Title: return button.action.title;
    case Icon: return button.iconName;
    case Tip: return button.tooltip;
    case Enabled: return button.action.enabled;
    case Checked: return button.action.checked.value_or(false);
    default: return {};
    }
}

QHash<int, QByteArray> ToolStripModel::roleNames() const
{
    return {{Command, "command"}, {Title, "title"}, {Icon, "symbol"}, {Tip, "tip"}, {Enabled, "available"}, {Checked, "on"}};
}

} // namespace window_system::quick
