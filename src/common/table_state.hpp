// SPDX-License-Identifier: MIT
#pragma once

#include <QString>
#include <QVariantList>

namespace muxora {

struct TableState {
    QVariantList columns;
    QString sortRole;
    bool sortDescending = false;
};

// Deduplicates column entries, keeps `lockedRole` first and shown, and drops invalid widths.
[[nodiscard]] QVariantList normalizeTableColumns(const QVariantList& columns, const QString& lockedRole);

// Reads and writes per-page table state in runtime.json under `tables.<pageId>`.
[[nodiscard]] TableState loadTableState(const QString& runtimeFile, const QString& pageId, const QString& lockedRole);
void saveTableState(const QString& runtimeFile, const QString& pageId, const TableState& state, const QString& lockedRole);

} // namespace muxora
