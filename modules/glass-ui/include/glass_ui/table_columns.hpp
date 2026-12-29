// SPDX-License-Identifier: MIT
#pragma once

#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <cmath>
#include <utility>

namespace glass_ui {

inline constexpr double maxTableColumnWidth = 4000.0;

// Deduplicates column entries from persisted or QML input, keeps `lockedRole`
// first and shown, and drops non-finite, non-positive or oversized widths.
[[nodiscard]] inline QVariantList normalizeTableColumns(const QVariantList& columns, const QString& lockedRole)
{
    QVariantList result;
    QSet<QString> seen;
    QVariantMap lockedEntry;
    for (const QVariant& item : columns) {
        if (item.typeId() != QMetaType::QVariantMap)
            continue;
        const QVariantMap map = item.toMap();
        const QVariant rawRole = map.value(QStringLiteral("role"));
        if (rawRole.typeId() != QMetaType::QString)
            continue;
        const QString role = rawRole.toString();
        if (role.isEmpty() || seen.contains(role))
            continue;
        seen.insert(role);
        const bool locked = !lockedRole.isEmpty() && role == lockedRole;
        const QVariant rawShown = map.value(QStringLiteral("shown"));
        const bool shown = locked || (rawShown.typeId() == QMetaType::Bool ? rawShown.toBool() : true);
        QVariantMap clean{{QStringLiteral("role"), role}, {QStringLiteral("shown"), shown}};
        const QVariant rawWidth = map.value(QStringLiteral("width"));
        const int type = rawWidth.typeId();
        const bool numeric = type == QMetaType::Double || type == QMetaType::Float || type == QMetaType::Int
            || type == QMetaType::UInt || type == QMetaType::LongLong || type == QMetaType::ULongLong;
        if (numeric) {
            const double width = rawWidth.toDouble();
            if (std::isfinite(width) && width > 0.0 && width <= maxTableColumnWidth)
                clean.insert(QStringLiteral("width"), width);
        }
        if (locked)
            lockedEntry = std::move(clean);
        else
            result.append(std::move(clean));
    }
    if (!lockedEntry.isEmpty())
        result.prepend(std::move(lockedEntry));
    return result;
}

// Keeps `role` and `descending` only when `role` is among the page's sortable
// columns; unknown or removed columns fall back to default ascending order.
[[nodiscard]] inline std::pair<QString, bool> normalizeTableSort(const QString& role, bool descending,
                                                                 const QStringList& allowedRoles,
                                                                 const QString& defaultRole = {})
{
    if (!role.isEmpty() && allowedRoles.contains(role))
        return {role, descending};
    return {defaultRole, false};
}

} // namespace glass_ui
