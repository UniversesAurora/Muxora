// SPDX-License-Identifier: MIT
#include "table_state.hpp"

#include "common/json_file.hpp"

#include <glass_ui/table_columns.hpp>

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto tablesKey = u"tables"_s;
const auto columnsKey = u"columns"_s;
const auto sortRoleKey = u"sortRole"_s;
const auto sortDescendingKey = u"sortDescending"_s;

} // namespace

QJsonObject readRuntimeJson(const QString& path)
{
    if (path.isEmpty())
        return {};
    JsonFile file;
    QString error;
    return file.read(path, &error) ? file.value.toObject() : QJsonObject();
}

SharedTableState::SharedTableState(QString runtimeFile, QString pageId, QString lockedRole,
                                   QStringList sortRoles, QString defaultSortRole, QObject* parent)
    : QObject(parent)
    , runtimeFile_(std::move(runtimeFile))
    , pageId_(std::move(pageId))
    , lockedRole_(std::move(lockedRole))
    , sortRoles_(std::move(sortRoles))
    , defaultSortRole_(std::move(defaultSortRole))
    , sortRole_(defaultSortRole_)
{
    if (runtimeFile_.isEmpty() || pageId_.isEmpty())
        return;
    const QJsonObject entry = readRuntimeJson(runtimeFile_).value(tablesKey).toObject().value(pageId_).toObject();
    if (entry.isEmpty())
        return;
    QVariantList parsed;
    for (const QJsonValue& item : entry.value(columnsKey).toArray()) {
        if (item.isObject())
            parsed.append(item.toObject().toVariantMap());
    }
    columns_ = glass_ui::normalizeTableColumns(parsed, lockedRole_);
    const QJsonValue rawRole = entry.value(sortRoleKey);
    const QJsonValue rawDesc = entry.value(sortDescendingKey);
    std::tie(sortRole_, sortDescending_) = glass_ui::normalizeTableSort(
        rawRole.isString() ? rawRole.toString() : QString(), rawDesc.isBool() && rawDesc.toBool(), sortRoles_, defaultSortRole_);
}

void SharedTableState::setColumns(const QVariantList& columns)
{
    const QVariantList normalized = glass_ui::normalizeTableColumns(columns, lockedRole_);
    if (columns_ == normalized)
        return;
    columns_ = normalized;
    save();
    emit columnsChanged();
}

void SharedTableState::setSort(const QString& role, bool descending)
{
    if (role.isEmpty() || !sortRoles_.contains(role))
        return;
    if (sortRole_ == role && sortDescending_ == descending)
        return;
    sortRole_ = role;
    sortDescending_ = descending;
    save();
    emit sortChanged();
}

void SharedTableState::save() const
{
    if (runtimeFile_.isEmpty() || pageId_.isEmpty())
        return;
    QJsonObject all = readRuntimeJson(runtimeFile_);
    QJsonObject tables = all.value(tablesKey).toObject();
    QJsonArray columnsArray;
    for (const QVariant& item : columns_)
        columnsArray.append(QJsonObject::fromVariantMap(item.toMap()));
    QJsonObject entry{{columnsKey, columnsArray}};
    if (!sortRole_.isEmpty()) {
        entry.insert(sortRoleKey, sortRole_);
        entry.insert(sortDescendingKey, sortDescending_);
    }
    tables.insert(pageId_, entry);
    all.insert(tablesKey, tables);
    QString error;
    if (!JsonFile::write(runtimeFile_, QJsonDocument(all).toJson(), &error))
        qWarning().noquote() << error;
}

} // namespace muxora
