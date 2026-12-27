// SPDX-License-Identifier: MIT
#include "status_strip_model.hpp"

#include <QCoreApplication>

namespace window_system::quick {

void StatusStripModel::setMessage(const QString& message, const QString& transient)
{
    message_ = transient.isEmpty() ? message : transient;
    show();
}

void StatusStripModel::setWorkspace(const QString& title, int tabCount)
{
    workspace_ = title.isEmpty() ? QCoreApplication::translate("WindowSystem", "%n tabs", nullptr, tabCount)
        : QCoreApplication::translate("WindowSystem", "%1  ·  %n tabs", nullptr, tabCount).arg(title);
    show();
}

void StatusStripModel::setItems(const QVector<StatusItem>& items, const QStringList& hidden)
{
    items_ = items;
    hidden_ = hidden;
    show();
}

void StatusStripModel::show()
{
    auto shown = items_;
    shown.append({QStringLiteral("message"), message_, {}, {}});
    shown.append({QStringLiteral("workspace"), workspace_, {}, {}});
    shown.removeIf([this](const auto& item) { return item.text.isEmpty() || hidden_.contains(item.id); });
    update(shown_, shown, [](const auto& a, const auto& b) { return a.id == b.id; });
}

QVariant StatusStripModel::data(const QModelIndex& index, int role) const
{
    const auto& item = shown_.at(index.row());
    switch (role) {
    case Id: return item.id;
    case Text: return item.text;
    case Tip: return item.tooltip;
    case Command: return item.command;
    default: return {};
    }
}

QHash<int, QByteArray> StatusStripModel::roleNames() const
{
    return {{Id, "itemId"}, {Text, "title"}, {Tip, "tip"}, {Command, "command"}};
}

} // namespace window_system::quick
