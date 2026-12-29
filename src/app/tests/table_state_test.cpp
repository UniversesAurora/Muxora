// SPDX-License-Identifier: MIT
#include "table_state.hpp"

#include <glass_ui/table_columns.hpp>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <limits>

using namespace Qt::StringLiterals;
using namespace muxora;

class TableStateTest final : public QObject {
    Q_OBJECT

private slots:
    // Prevents non-map entries, non-string roles, duplicates, oversized/non-finite
    // widths, or unlocked first columns from surviving column normalization.
    void normalizesColumnsAndSortInput()
    {
        const QVariantList dirty{
            QVariant(42),
            QVariantMap{{u"role"_s, 123}, {u"shown"_s, true}, {u"width"_s, 100}},
            QVariantMap{{u"role"_s, u""_s}, {u"shown"_s, true}, {u"width"_s, 100}},
            QVariantMap{{u"role"_s, u"size"_s}, {u"shown"_s, false}, {u"width"_s, 1e9}},
            QVariantMap{{u"role"_s, u"size"_s}, {u"shown"_s, true}, {u"width"_s, 120}},
            QVariantMap{{u"role"_s, u"kind"_s}, {u"shown"_s, u"no"_s}, {u"width"_s, u"150"_s}},
            QVariantMap{{u"role"_s, u"date"_s}, {u"shown"_s, true}, {u"width"_s, std::numeric_limits<double>::quiet_NaN()}},
            QVariantMap{{u"role"_s, u"extra"_s}, {u"shown"_s, true}, {u"width"_s, -10}},
            QVariantMap{{u"role"_s, u"name"_s}, {u"shown"_s, false}, {u"width"_s, 220}},
        };
        const QVariantList clean = glass_ui::normalizeTableColumns(dirty, u"name"_s);
        QCOMPARE(clean.size(), 5);

        // Locked column is forced first and shown, keeping its valid width.
        QCOMPARE(clean.at(0).toMap().value(u"role"_s).toString(), u"name"_s);
        QCOMPARE(clean.at(0).toMap().value(u"shown"_s).toBool(), true);
        QCOMPARE(clean.at(0).toMap().value(u"width"_s).toDouble(), 220.0);

        // Oversized width is dropped while the first occurrence's shown flag wins over duplicates.
        QCOMPARE(clean.at(1).toMap().value(u"role"_s).toString(), u"size"_s);
        QCOMPARE(clean.at(1).toMap().value(u"shown"_s).toBool(), false);
        QVERIFY(!clean.at(1).toMap().contains(u"width"_s));

        // Non-boolean shown defaults to true; string, NaN and negative widths are dropped.
        QCOMPARE(clean.at(2).toMap().value(u"role"_s).toString(), u"kind"_s);
        QCOMPARE(clean.at(2).toMap().value(u"shown"_s).toBool(), true);
        QVERIFY(!clean.at(2).toMap().contains(u"width"_s));
        QVERIFY(!clean.at(3).toMap().contains(u"width"_s));
        QVERIFY(!clean.at(4).toMap().contains(u"width"_s));

        const QStringList allowed{u"name"_s, u"size"_s};
        QCOMPARE(glass_ui::normalizeTableSort(u"size"_s, true, allowed, u"name"_s), std::pair(u"size"_s, true));
        QCOMPARE(glass_ui::normalizeTableSort(u"deletedColumn"_s, true, allowed, u"name"_s), std::pair(u"name"_s, false));
        QCOMPARE(glass_ui::normalizeTableSort(u""_s, true, allowed, u""_s), std::pair(u""_s, false));
    }

    // Prevents persisted corrupt/unknown sort roles or bad column widths from
    // poisoning SharedTableState on reload.
    void sanitizesPersistedTableStateOnLoad()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"runtime.json"_s);
        const QJsonObject root{{u"tables"_s, QJsonObject{{u"tunnels"_s, QJsonObject{
            {u"sortRole"_s, u"removedColumn"_s},
            {u"sortDescending"_s, true},
            {u"columns"_s, QJsonArray{
                QJsonObject{{u"role"_s, u"server"_s}, {u"shown"_s, false}, {u"width"_s, 999999}},
                QJsonObject{{u"role"_s, u"name"_s}, {u"shown"_s, false}, {u"width"_s, 180}},
                QJsonObject{{u"role"_s, u"server"_s}, {u"shown"_s, true}, {u"width"_s, 120}},
            }},
        }}}}};
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(root).toJson());
        file.close();

        const SharedTableState state(path, u"tunnels"_s, u"name"_s, {u"name"_s, u"server"_s}, u"name"_s);
        QCOMPARE(state.sortRole(), u"name"_s);
        QCOMPARE(state.sortDescending(), false);
        QCOMPARE(state.columns().size(), 2);
        QCOMPARE(state.columns().at(0).toMap().value(u"role"_s).toString(), u"name"_s);
        QCOMPARE(state.columns().at(0).toMap().value(u"shown"_s).toBool(), true);
        QCOMPARE(state.columns().at(0).toMap().value(u"width"_s).toDouble(), 180.0);
        QCOMPARE(state.columns().at(1).toMap().value(u"role"_s).toString(), u"server"_s);
        QCOMPARE(state.columns().at(1).toMap().value(u"shown"_s).toBool(), false);
        QVERIFY(!state.columns().at(1).toMap().contains(u"width"_s));
    }

    // Prevents interleaved column and sort updates from overwriting each other on
    // disk or failing to notify open views sharing the state.
    void sharedStateNotifiesAndPreservesBothColumnsAndSort()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"runtime.json"_s);

        SharedTableState state(path, u"keys"_s, u"name"_s, {u"name"_s, u"type"_s, u"bits"_s}, u"name"_s);
        QSignalSpy columnsSpy(&state, &SharedTableState::columnsChanged);
        QSignalSpy sortSpy(&state, &SharedTableState::sortChanged);

        state.setColumns({
            QVariantMap{{u"role"_s, u"bits"_s}, {u"shown"_s, false}, {u"width"_s, 110}},
            QVariantMap{{u"role"_s, u"name"_s}, {u"shown"_s, true}, {u"width"_s, 200}},
            QVariantMap{{u"role"_s, u"type"_s}, {u"shown"_s, true}, {u"width"_s, 140}},
        });
        QCOMPARE(columnsSpy.count(), 1);
        QCOMPARE(sortSpy.count(), 0);

        state.setSort(u"type"_s, true);
        QCOMPARE(sortSpy.count(), 1);
        QCOMPARE(columnsSpy.count(), 1);

        // No-op updates do not emit duplicate signals.
        state.setSort(u"type"_s, true);
        QCOMPARE(sortSpy.count(), 1);

        // Reloading from disk preserves both the column layout and the sort order.
        const SharedTableState reloaded(path, u"keys"_s, u"name"_s, {u"name"_s, u"type"_s, u"bits"_s}, u"name"_s);
        QCOMPARE(reloaded.sortRole(), u"type"_s);
        QCOMPARE(reloaded.sortDescending(), true);
        QCOMPARE(reloaded.columns().size(), 3);
        QCOMPARE(reloaded.columns().at(0).toMap().value(u"role"_s).toString(), u"name"_s);
        QCOMPARE(reloaded.columns().at(1).toMap().value(u"role"_s).toString(), u"bits"_s);
        QCOMPARE(reloaded.columns().at(1).toMap().value(u"shown"_s).toBool(), false);
        QCOMPARE(reloaded.columns().at(2).toMap().value(u"role"_s).toString(), u"type"_s);
        QCOMPARE(reloaded.columns().at(2).toMap().value(u"width"_s).toDouble(), 140.0);
    }
};

QTEST_GUILESS_MAIN(TableStateTest)
#include "table_state_test.moc"
