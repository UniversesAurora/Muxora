// SPDX-License-Identifier: MIT
#include "strip_layout_state.hpp"
#include "strip_layout.hpp"
#include <QJsonArray>
#include <algorithm>
#include <utility>

namespace window_system {
namespace {

QString areaKey(ToolbarArea area) { return area == ToolbarArea::Top ? QStringLiteral("top") : QStringLiteral("bottom"); }

} // namespace

QString blankStrip(int number) { return QStringLiteral("blank-%1").arg(number); }
bool isBlankStrip(const QString& id) { return id.startsWith(QLatin1String("blank-")); }

QString panelStrip(ToolbarArea side) { return side == ToolbarArea::Top ? QStringLiteral("panels-top") : QStringLiteral("panels-bottom"); }
bool isPanelStrip(const QString& id) { return id == panelStrip(ToolbarArea::Top) || id == panelStrip(ToolbarArea::Bottom); }

int stripRowIndex(std::span<const StripRow> rows, ToolbarArea area, int row)
{
    if (row < 0) return -1;
    for (int index = 0; index < int(rows.size()); ++index)
        if (rows[index].area == area && row-- == 0) return index;
    return -1;
}

int ensureStripRow(QVector<StripRow>& rows, ToolbarArea area, int row)
{
    Q_ASSERT(row >= 0);
    int index = stripRowIndex(rows, area, row);
    while (index < 0) {
        rows.append({area, {}});
        index = stripRowIndex(rows, area, row);
    }
    return index;
}

QJsonObject encodeStripLayout(const StripLayoutSnapshot& snapshot)
{
    QJsonObject result{{"locked", snapshot.locked}};
    for (const auto area : {ToolbarArea::Top, ToolbarArea::Bottom}) {
        QJsonArray rows;
        for (const auto& row : snapshot.rows)
            if (row.area == area) rows.append(QJsonArray::fromStringList(row.strips));
        while (!rows.isEmpty() && rows.last().toArray().isEmpty()) rows.removeLast();
        result.insert(areaKey(area), rows);
    }
    QJsonObject strips;
    for (const auto& row : snapshot.rows) for (const auto& id : row.strips) {
        const auto value = snapshot.strips.value(id);
        strips.insert(id, QJsonObject{{"visible", value.visible}, {"width", value.width},
            {"excluded", QJsonArray::fromStringList(value.excluded)}});
    }
    result.insert("strips", strips);
    return result;
}

std::optional<StripLayoutSnapshot> decodeStripLayout(const QJsonObject& json, const StripLayoutSnapshot& defaults)
{
    StripLayoutSnapshot result;
    QSet<QString> known, seen;
    for (const auto& row : defaults.rows)
        for (const auto& id : row.strips) known.insert(id);
    for (const auto area : {ToolbarArea::Top, ToolbarArea::Bottom}) {
        const auto rows = json.value(areaKey(area));
        if (!rows.isArray()) return std::nullopt;
        for (const auto& row : rows.toArray()) {
            if (!row.isArray()) return std::nullopt;
            QStringList strips;
            for (const auto& entry : row.toArray()) {
                const auto id = entry.toString();
                if (id.isEmpty()) return std::nullopt;
                if (!known.contains(id) && !isBlankStrip(id)) continue;
                if (seen.contains(id)) return std::nullopt;
                strips.append(id);
                seen.insert(id);
            }
            result.rows.append({area, strips});
        }
    }
    int counts[2] = {};
    for (const auto& row : defaults.rows) {
        const int number = counts[int(row.area)]++;
        for (const auto& id : row.strips)
            if (!isBlankStrip(id) && !seen.contains(id))
                result.rows[ensureStripRow(result.rows, row.area, number)].strips.append(id);
    }
    result.locked = json.value("locked").toBool();
    const auto settings = json.value("strips").toObject();
    for (const auto& row : std::as_const(result.rows)) for (const auto& id : row.strips) {
        if (!settings.contains(id)) {
            result.strips.insert(id, defaults.strips.value(id));
            continue;
        }
        const auto fields = settings.value(id).toObject();
        StripPreferences value;
        value.width = fields.value("width").toInt(-1);
        if (value.width != -1 && value.width < leastStripWidth) return std::nullopt;
        value.visible = fields.value("visible").toBool(true);
        for (const auto& excluded : fields.value("excluded").toArray()) if (excluded.isString()) value.excluded.append(excluded.toString());
        result.strips.insert(id, std::move(value));
    }
    return result;
}

namespace {

qsizetype newStripInsertion(const QJsonArray& merged, const QJsonArray& current, qsizetype index)
{
    for (qsizetype before = index; before-- > 0;)
        for (qsizetype position = 0; position < merged.size(); ++position)
            if (merged[position] == current[before]) return position + 1;
    for (qsizetype after = index + 1; after < current.size(); ++after)
        for (qsizetype position = 0; position < merged.size(); ++position)
            if (merged[position] == current[after]) return position;
    return merged.size();
}

QJsonArray mergeStripRow(const QJsonArray& previous, const QJsonArray& current,
                        const QSet<QString>& present, const QSet<QString>& cachedIds)
{
    QJsonArray currentExisting;
    for (const auto& entry : current)
        if (cachedIds.contains(entry.toString())) currentExisting.append(entry);
    QJsonArray merged;
    qsizetype next = 0;
    // Reuse shared slots while keeping dormant provider strips in place.
    for (const auto& entry : previous) {
        if (!present.contains(entry.toString())) merged.append(entry);
        else if (next < currentExisting.size()) merged.append(currentExisting[next++]);
    }
    while (next < currentExisting.size()) merged.append(currentExisting[next++]);
    // New presentations are inserted beside their renderer neighbours after
    // merging. They cannot consume a shared strip's original slot.
    for (qsizetype index = 0; index < current.size(); ++index) {
        const auto entry = current[index];
        if (!cachedIds.contains(entry.toString())) merged.insert(newStripInsertion(merged, current, index), entry);
    }
    return merged;
}

} // namespace

QJsonObject mergeRenderedStripLayout(const QJsonObject& cached, const QJsonObject& rendered)
{
    if (cached.isEmpty()) return rendered;
    QSet<QString> present;
    QSet<QString> cachedIds;
    for (const auto* field : {"top", "bottom"})
        for (const auto& row : cached.value(field).toArray())
            for (const auto& entry : row.toArray()) {
                cachedIds.insert(entry.toString());
                // One that is no longer there was taken away.
                if (isBlankStrip(entry.toString())) present.insert(entry.toString());
            }
    auto settings = cached.value("strips").toObject();
    const auto renderedSettings = rendered.value("strips").toObject();
    for (const auto& id : std::as_const(present)) settings.remove(id);
    for (auto entry = renderedSettings.begin(); entry != renderedSettings.end(); ++entry) {
        present.insert(entry.key()); settings.insert(entry.key(), entry.value());
    }
    auto result = cached;
    for (const auto* field : {"top", "bottom"}) {
        const auto cachedRows = cached.value(field).toArray();
        const auto renderedRows = rendered.value(field).toArray();
        QJsonArray rows;
        for (qsizetype row = 0; row < qMax(cachedRows.size(), renderedRows.size()); ++row) {
            const auto current = row < renderedRows.size() ? renderedRows.at(row).toArray() : QJsonArray{};
            const auto previous = row < cachedRows.size() ? cachedRows.at(row).toArray() : QJsonArray{};
            const auto merged = mergeStripRow(previous, current, present, cachedIds);
            if (!merged.isEmpty()) rows.append(merged);
        }
        result.insert(field, rows);
    }
    result.insert("locked", rendered.value("locked"));
    result.insert("strips", settings);
    return result;
}

QJsonObject mergeToolbarEdit(QJsonObject latest, const QJsonObject& before, const QJsonObject& after)
{
    if (latest.isEmpty()) return after;
    // A row transfer changes both areas as one operation. Unrelated edits in
    // an older live window must retain the newer profile's ordering.
    if (before.value("top") != after.value("top") || before.value("bottom") != after.value("bottom"))
        for (const auto* field : {"top", "bottom"}) latest.insert(field, after.value(field));
    if (before.value("locked") != after.value("locked")) latest.insert("locked", after.value("locked"));
    auto settings = latest.value("strips").toObject();
    const auto oldSettings = before.value("strips").toObject();
    const auto newSettings = after.value("strips").toObject();
    for (auto strip = newSettings.begin(); strip != newSettings.end(); ++strip) {
        const auto oldFields = oldSettings.value(strip.key()).toObject();
        const auto newFields = strip->toObject();
        auto merged = settings.value(strip.key()).toObject();
        QSet<QString> fields;
        for (auto field = oldFields.begin(); field != oldFields.end(); ++field) fields.insert(field.key());
        for (auto field = newFields.begin(); field != newFields.end(); ++field) fields.insert(field.key());
        for (const auto& field : fields) if (oldFields.value(field) != newFields.value(field)) {
            if (field == "excluded") {
                auto excluded = merged.value(field).toArray();
                const auto oldExcluded = oldFields.value(field).toArray(), newExcluded = newFields.value(field).toArray();
                for (const auto& id : oldExcluded) if (!newExcluded.contains(id))
                    for (qsizetype index = excluded.size(); index-- > 0;) if (excluded[index] == id) excluded.removeAt(index);
                for (const auto& id : newExcluded) if (!oldExcluded.contains(id) && !excluded.contains(id)) excluded.append(id);
                merged.insert(field, excluded); continue;
            }
            if (newFields.contains(field)) merged.insert(field, newFields.value(field));
            else merged.remove(field);
        }
        if (!merged.isEmpty()) settings.insert(strip.key(), merged);
    }
    for (const auto& id : oldSettings.keys())
        if (isBlankStrip(id) && !newSettings.contains(id)) settings.remove(id);
    latest.insert("strips", settings);
    return latest;
}

} // namespace window_system
