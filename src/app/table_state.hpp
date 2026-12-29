// SPDX-License-Identifier: MIT
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

namespace muxora {

// Reads a runtime.json object, returning an empty object when missing or invalid.
[[nodiscard]] QJsonObject readRuntimeJson(const QString& path);

// Shared column and sort state for all open instances of a table page type,
// persisted under `tables.<pageId>` in runtime.json.
class SharedTableState final : public QObject {
    Q_OBJECT

public:
    SharedTableState(QString runtimeFile, QString pageId, QString lockedRole,
                     QStringList sortRoles, QString defaultSortRole = {}, QObject* parent = nullptr);

    [[nodiscard]] const QVariantList& columns() const { return columns_; }
    [[nodiscard]] const QString& sortRole() const { return sortRole_; }
    [[nodiscard]] bool sortDescending() const { return sortDescending_; }

    void setColumns(const QVariantList& columns);
    void setSort(const QString& role, bool descending);

signals:
    void columnsChanged();
    void sortChanged();

private:
    void save() const;

    const QString runtimeFile_;
    const QString pageId_;
    const QString lockedRole_;
    const QStringList sortRoles_;
    const QString defaultSortRole_;
    QVariantList columns_;
    QString sortRole_;
    bool sortDescending_ = false;
};

} // namespace muxora
