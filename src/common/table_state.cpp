// SPDX-License-Identifier: MIT
#include "table_state.hpp"

#include "json_file.hpp"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto tablesKey = u"tables"_s;
const auto columnsKey = u"columns"_s;
const auto sortRoleKey = u"sortRole"_s;
const auto sortDescendingKey = u"sortDescending"_s;

QJsonObject readRuntime(const QString& path)
{
    if (path.isEmpty())
        return {};
    JsonFile file;
    QString error;
    return file.read(path, &error) ? file.value.toObject() : QJsonObject();
}

} // namespace

QVariantList normalizeTableColumns(const QVariantList& columns, const QString& lockedRole)
{
    QVariantList result;
    QSet<QString> seen;
    QVariantMap lockedEntry;
    for (const QVariant& item : columns) {
        const QVariantMap map = item.toMap();
        const QString role = map.value(u"role"_s).toString();
        if (role.isEmpty() || seen.contains(role))
            continue;
        seen.insert(role);
        const bool locked = !lockedRole.isEmpty() && role == lockedRole;
        QVariantMap clean{{u"role"_s, role}, {u"shown"_s, locked ? true : map.value(u"shown"_s, true).toBool()}};
        if (const double width = map.value(u"width"_s).toDouble(); width > 0)
            clean.insert(u"width"_s, width);
        if (locked)
            lockedEntry = clean;
        else
            result.append(clean);
    }
    if (!lockedEntry.isEmpty())
        result.prepend(lockedEntry);
    return result;
}

TableState loadTableState(const QString& runtimeFile, const QString& pageId, const QString& lockedRole)
{
    if (runtimeFile.isEmpty() || pageId.isEmpty())
        return {};
    const QJsonObject entry = readRuntime(runtimeFile).value(tablesKey).toObject().value(pageId).toObject();
    if (entry.isEmpty())
        return {};
    QVariantList parsed;
    for (const QJsonValue& item : entry.value(columnsKey).toArray()) {
        if (item.isObject())
            parsed.append(item.toObject().toVariantMap());
    }
    return {normalizeTableColumns(parsed, lockedRole), entry.value(sortRoleKey).toString(), entry.value(sortDescendingKey).toBool()};
}

void saveTableState(const QString& runtimeFile, const QString& pageId, const TableState& state, const QString& lockedRole)
{
    if (runtimeFile.isEmpty() || pageId.isEmpty())
        return;
    QJsonObject all = readRuntime(runtimeFile);
    QJsonObject tables = all.value(tablesKey).toObject();
    QJsonArray columnsArray;
    for (const QVariant& item : normalizeTableColumns(state.columns, lockedRole))
        columnsArray.append(QJsonObject::fromVariantMap(item.toMap()));
    QJsonObject entry{{columnsKey, columnsArray}};
    if (!state.sortRole.isEmpty()) {
        entry.insert(sortRoleKey, state.sortRole);
        entry.insert(sortDescendingKey, state.sortDescending);
    }
    tables.insert(pageId, entry);
    all.insert(tablesKey, tables);
    QString error;
    if (!JsonFile::write(runtimeFile, QJsonDocument(all).toJson(), &error))
        qWarning().noquote() << error;
}

} // namespace muxora
