// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/toolbar_layout.hpp>
#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QStringList>
#include <QVector>
#include <optional>
#include <span>

namespace window_system {

// Widths in the stored format are authored lengths, before interface scaling.
struct StripPreferences {
    bool visible = true;
    int width = -1;
    QStringList excluded;
};

struct StripRow {
    ToolbarArea area = ToolbarArea::Top;
    QStringList strips;
    bool operator==(const StripRow&) const = default;
};

struct StripLayoutSnapshot {
    QVector<StripRow> rows; // Of each area from the outer edge.
    QHash<QString, StripPreferences> strips;
    bool locked = false;
};

// Blanks are strips that the user adds, of which only the layout knows.
[[nodiscard]] QString blankStrip(int number);
[[nodiscard]] bool isBlankStrip(const QString& id);

// Those with the panels that are put away at the top or bottom.
[[nodiscard]] QString panelStrip(ToolbarArea side);
[[nodiscard]] bool isPanelStrip(const QString& id);

// The row with this number in its area, or -1.
[[nodiscard]] int stripRowIndex(std::span<const StripRow> rows, ToolbarArea area, int row);
int ensureStripRow(QVector<StripRow>& rows, ToolbarArea area, int row);
[[nodiscard]] QJsonObject encodeStripLayout(const StripLayoutSnapshot& snapshot);
// Strips that are not there now are left out, those of `defaults` that were not
// there then keep their row, but no blanks.
[[nodiscard]] std::optional<StripLayoutSnapshot> decodeStripLayout(const QJsonObject& json, const StripLayoutSnapshot& defaults);

// Keep dormant providers in their stored slots while updating live strips.
[[nodiscard]] QJsonObject mergeRenderedStripLayout(const QJsonObject& cached, const QJsonObject& rendered);
// Publish only the edited fields, retaining newer edits from other windows.
[[nodiscard]] QJsonObject mergeToolbarEdit(QJsonObject latest, const QJsonObject& before, const QJsonObject& after);

} // namespace window_system
