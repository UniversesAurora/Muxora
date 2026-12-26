// SPDX-License-Identifier: MIT
#include "quick/tab_model.hpp"
#include "support/test_main.hpp"

#include <QAbstractItemModelTester>
#include <QRandomGenerator>
#include <QSet>
#include <QSignalSpy>
#include <QStringList>
#include <QTest>

#include <optional>

using namespace window_system::quick;

namespace {

TabRow makeRow(QUuid id, const QString& title, bool pinned = false, QUuid folder = {}, bool head = false)
{
    return {
        .id = id,
        .pinned = pinned,
        .head = head,
        .folder = head ? id : folder,
        .tint = pinned ? QColor(0x20, 0x60, 0xc0) : QColor(Qt::transparent),
        .title = title,
        .symbol = head ? QStringLiteral("folder") : QStringLiteral("terminal"),
        .count = head ? 2 : 1,
        .folded = false,
    };
}

int roleOf(const TabModel& model, const QByteArray& name)
{
    return model.roleNames().key(name, -1);
}

bool rolesMatchRows(const TabModel& model, QString* mismatch = nullptr)
{
    const int tabIdRole = roleOf(model, "tabId");
    const int pinnedRole = roleOf(model, "pinned");
    const int folderRole = roleOf(model, "folder");
    const int headRole = roleOf(model, "head");
    const int tintRole = roleOf(model, "tint");
    const int titleRole = roleOf(model, "title");
    const int symbolRole = roleOf(model, "symbol");
    const int countRole = roleOf(model, "count");
    const int foldedRole = roleOf(model, "folded");
    if (model.rowCount() != model.rows().size()) {
        if (mismatch) *mismatch = QStringLiteral("rowCount %1 != rows %2").arg(model.rowCount()).arg(model.rows().size());
        return false;
    }
    QSet<int> numbers;
    for (int i = 0; i < model.rowCount(); ++i) {
        const auto& row = model.rows().at(i);
        const QModelIndex index = model.index(i, 0);
        const int number = model.number(row.id);
        if (number <= 0 || numbers.contains(number) || model.id(number) != row.id) {
            if (mismatch) *mismatch = QStringLiteral("bad number %1 at row %2").arg(number).arg(i);
            return false;
        }
        numbers.insert(number);
        const bool match = model.data(index, tabIdRole).toInt() == number
            && model.data(index, pinnedRole).toBool() == row.pinned
            && model.data(index, folderRole).toInt() == model.number(row.folder)
            && model.data(index, headRole).toBool() == row.head
            && model.data(index, tintRole).value<QColor>() == row.tint
            && model.data(index, titleRole).toString() == row.title
            && model.data(index, symbolRole).toString() == row.symbol
            && model.data(index, countRole).toInt() == row.count
            && model.data(index, foldedRole).toBool() == row.folded;
        if (!match) {
            if (mismatch) *mismatch = QStringLiteral("role mismatch at row %1").arg(i);
            return false;
        }
    }
    return true;
}

} // namespace

class TabModelTest final : public QObject {
    Q_OBJECT
private slots:
    void showUsesMinimalChangesAndKeepsNumbers_data()
    {
        QTest::addColumn<QString>("after");
        QTest::addColumn<int>("expectedInserts");
        QTest::addColumn<int>("expectedRemoves");
        QTest::addColumn<int>("expectedMoves");
        QTest::addColumn<int>("expectedUpdates");

        QTest::newRow("unchanged") << QStringLiteral("abcd") << 0 << 0 << 0 << 0;
        QTest::newRow("edit-one-row") << QStringLiteral("aBcd") << 0 << 0 << 0 << 1;
        QTest::newRow("insert-in-middle") << QStringLiteral("axbcd") << 1 << 0 << 0 << 0;
        QTest::newRow("remove-from-middle") << QStringLiteral("acd") << 0 << 1 << 0 << 0;
        QTest::newRow("move-backward") << QStringLiteral("adbc") << 0 << 0 << 1 << 0;
        QTest::newRow("move-forward") << QStringLiteral("bcda") << 0 << 0 << 1 << 0;
        QTest::newRow("replace-one") << QStringLiteral("axcd") << 1 << 1 << 0 << 0;
    }

    void showUsesMinimalChangesAndKeepsNumbers()
    {
        QFETCH(QString, after);
        QFETCH(int, expectedInserts);
        QFETCH(int, expectedRemoves);
        QFETCH(int, expectedMoves);
        QFETCH(int, expectedUpdates);

        const QUuid a = QUuid::createUuid();
        const QUuid b = QUuid::createUuid();
        const QUuid c = QUuid::createUuid();
        const QUuid d = QUuid::createUuid();
        const QUuid x = QUuid::createUuid();

        const QHash<QChar, TabRow> catalog{
            {QLatin1Char('a'), makeRow(a, QStringLiteral("Alpha"), true)},
            {QLatin1Char('b'), makeRow(b, QStringLiteral("Bravo"))},
            {QLatin1Char('B'), {.id = b, .tint = QColor(0xa0, 0x30, 0x30), .title = QStringLiteral("Bravo edited"), .symbol = QStringLiteral("folder")}},
            {QLatin1Char('c'), makeRow(c, QStringLiteral("Work"), false, c, true)},
            {QLatin1Char('d'), makeRow(d, QStringLiteral("Delta"), false, c)},
            {QLatin1Char('x'), makeRow(x, QStringLiteral("Extra"))},
        };

        const QList<TabRow> initial{catalog[QLatin1Char('a')], catalog[QLatin1Char('b')], catalog[QLatin1Char('c')], catalog[QLatin1Char('d')]};
        QList<TabRow> target;
        for (const QChar key : after) target.append(catalog.value(key));

        TabModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.show(initial);

        QHash<QUuid, int> beforeNumbers;
        for (const auto& row : initial) {
            const int number = model.number(row.id);
            QVERIFY(number > 0);
            beforeNumbers.insert(row.id, number);
        }

        QSignalSpy inserts(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removes(&model, &QAbstractItemModel::rowsRemoved);
        QSignalSpy moves(&model, &QAbstractItemModel::rowsMoved);
        QSignalSpy updates(&model, &QAbstractItemModel::dataChanged);
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);

        model.show(target);

        QCOMPARE(resets.count(), 0);
        QCOMPARE(inserts.count(), expectedInserts);
        QCOMPARE(removes.count(), expectedRemoves);
        QCOMPARE(moves.count(), expectedMoves);
        QCOMPARE(updates.count(), expectedUpdates);
        QCOMPARE(model.rows(), target);

        QString mismatch;
        QVERIFY2(rolesMatchRows(model, &mismatch), qPrintable(mismatch));

        QSet<QUuid> kept;
        for (const auto& row : target) kept.insert(row.id);
        for (auto it = beforeNumbers.cbegin(); it != beforeNumbers.cend(); ++it) {
            if (kept.contains(it.key())) {
                QCOMPARE(model.number(it.key()), it.value());
                QCOMPARE(model.id(it.value()), it.key());
            } else {
                QCOMPARE(model.number(it.key()), 0);
                QVERIFY(model.id(it.value()).isNull());
            }
        }
        if (kept.contains(x)) QVERIFY(!beforeNumbers.values().contains(model.number(x)));
    }

    void guestStaysAtTheEndAndLeavesWithoutATrace_data()
    {
        QTest::addColumn<bool>("folderHead");
        QTest::newRow("tab") << false;
        QTest::newRow("folder") << true;
    }

    void guestStaysAtTheEndAndLeavesWithoutATrace()
    {
        QFETCH(bool, folderHead);
        const QUuid a = QUuid::createUuid();
        const QUuid b = QUuid::createUuid();
        const QUuid c = QUuid::createUuid();
        const TabRow rowA = makeRow(a, QStringLiteral("Alpha"), true);
        const TabRow rowB = makeRow(b, QStringLiteral("Bravo"));
        const TabRow rowC = makeRow(c, QStringLiteral("Charlie"));

        TabModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.show({rowA, rowB});
        const int numberA = model.number(a);
        const int numberB = model.number(b);

        TabRow guest;
        guest.head = folderHead;
        guest.title = QStringLiteral("Carried");
        guest.symbol = QStringLiteral("terminal");
        guest.count = folderHead ? 3 : 1;

        const int guestNumber = model.welcome(guest);
        QVERIFY(guestNumber > 0);
        QVERIFY(guestNumber != numberA && guestNumber != numberB);
        QVERIFY(model.guest().has_value());
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(model.data(model.index(2, 0), roleOf(model, "tabId")).toInt(), guestNumber);
        QCOMPARE(model.data(model.index(2, 0), roleOf(model, "folder")).toInt(), folderHead ? guestNumber : 0);

        // Changes through show() keep the guest at the end with the same number.
        model.show({rowB, rowC, rowA});
        QVERIFY(model.guest().has_value());
        QCOMPARE(model.rowCount(), 4);
        QCOMPARE(model.rows().first(3), (QList<TabRow>{rowB, rowC, rowA}));
        QCOMPARE(model.number(a), numberA);
        QCOMPARE(model.number(b), numberB);
        QCOMPARE(model.data(model.index(3, 0), roleOf(model, "tabId")).toInt(), guestNumber);

        const QUuid temporaryId = model.id(guestNumber);
        QVERIFY(!temporaryId.isNull());
        model.dismissGuest();
        QVERIFY(!model.guest().has_value());
        QCOMPARE(model.rows(), (QList<TabRow>{rowB, rowC, rowA}));
        QCOMPARE(model.number(temporaryId), 0);
        QVERIFY(model.id(guestNumber).isNull());

        QString mismatch;
        QVERIFY2(rolesMatchRows(model, &mismatch), qPrintable(mismatch));
    }

    void adoptedGuestBecomesTheDroppedTabWithTheSameNumber_data()
    {
        QTest::addColumn<bool>("folderHead");
        QTest::newRow("tab") << false;
        QTest::newRow("folder") << true;
    }

    void adoptedGuestBecomesTheDroppedTabWithTheSameNumber()
    {
        QFETCH(bool, folderHead);
        const QUuid a = QUuid::createUuid();
        const QUuid b = QUuid::createUuid();
        const QUuid dropped = QUuid::createUuid();
        const TabRow rowA = makeRow(a, QStringLiteral("Alpha"));
        const TabRow rowB = makeRow(b, QStringLiteral("Bravo"));

        TabModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.show({rowA, rowB});

        TabRow guest;
        guest.head = folderHead;
        guest.title = QStringLiteral("Carried");
        guest.count = folderHead ? 2 : 1;
        const int guestNumber = model.welcome(guest);
        const QUuid temporaryId = model.id(guestNumber);

        model.adoptGuest(dropped);
        QVERIFY(!model.guest().has_value());
        QCOMPARE(model.number(temporaryId), 0);
        QCOMPARE(model.number(dropped), guestNumber);
        QCOMPARE(model.id(guestNumber), dropped);
        QCOMPARE(model.rows().last().id, dropped);
        if (folderHead) QCOMPARE(model.rows().last().folder, dropped);

        const TabRow landed = makeRow(dropped, QStringLiteral("Carried"), false, folderHead ? dropped : QUuid{}, folderHead);
        QSignalSpy inserts(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removes(&model, &QAbstractItemModel::rowsRemoved);
        QSignalSpy moves(&model, &QAbstractItemModel::rowsMoved);
        model.show({rowA, landed, rowB});

        QCOMPARE(inserts.count(), 0);
        QCOMPARE(removes.count(), 0);
        QCOMPARE(moves.count(), 1);
        QCOMPARE(model.number(dropped), guestNumber);
        QCOMPARE(model.id(guestNumber), dropped);
        QCOMPARE(model.rows(), (QList<TabRow>{rowA, landed, rowB}));

        QString mismatch;
        QVERIFY2(rolesMatchRows(model, &mismatch), qPrintable(mismatch));
    }

    void randomOperationsKeepInvariants_data()
    {
        QTest::addColumn<quint32>("seed");
        for (const quint32 seed : {1u, 7u, 42u, 2026u, 31337u})
            QTest::newRow(qPrintable(QString::number(seed))) << seed;
    }

    void randomOperationsKeepInvariants()
    {
        QFETCH(quint32, seed);
        QRandomGenerator random{seed};

        TabModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);

        QList<QUuid> pool;
        for (int i = 0; i < 14; ++i) pool.append(QUuid::createUuid());

        QList<TabRow> shown;
        std::optional<int> guestNumber;
        std::optional<TabRow> pendingAdopted;
        QStringList trace;

        const auto freshId = [&] {
            for (const QUuid candidate : pool) {
                const bool inShown = std::ranges::any_of(shown, [&](const TabRow& r) { return r.id == candidate; });
                if (!inShown && model.number(candidate) == 0) return candidate;
            }
            const QUuid created = QUuid::createUuid();
            pool.append(created);
            return created;
        };

        for (int step = 0; step < 200; ++step) {
            QHash<QUuid, int> previousNumbers;
            for (const auto& row : model.rows()) previousNumbers.insert(row.id, model.number(row.id));

            const int choice = random.bounded(10);
            if (choice == 0 && !guestNumber) {
                const bool head = random.bounded(2) == 1;
                TabRow guest;
                guest.head = head;
                guest.title = QStringLiteral("Guest %1").arg(step);
                guest.count = head ? 2 : 1;
                guestNumber = model.welcome(guest);
                pendingAdopted.reset();
                trace.append(QStringLiteral("%1:welcome(%2)").arg(step).arg(head ? "folder" : "tab"));
            } else if (choice == 1) {
                model.dismissGuest();
                guestNumber.reset();
                trace.append(QStringLiteral("%1:dismiss").arg(step));
            } else if (choice == 2 && guestNumber) {
                const QUuid adopted = freshId();
                const int keptNumber = *guestNumber;
                model.adoptGuest(adopted);
                guestNumber.reset();
                pendingAdopted = model.rows().last();
                QCOMPARE(model.number(adopted), keptNumber);
                trace.append(QStringLiteral("%1:adopt").arg(step));
            } else {
                QList<TabRow> next = shown;
                if (pendingAdopted && random.bounded(4) != 0) {
                    const int at = random.bounded(int(next.size()) + 1);
                    next.insert(at, *pendingAdopted);
                }
                pendingAdopted.reset();

                const int edits = 1 + random.bounded(4);
                for (int e = 0; e < edits; ++e) {
                    const int action = random.bounded(5);
                    if (action == 0 && next.size() < 10) {
                        const QUuid id = freshId();
                        if (std::ranges::none_of(next, [&](const TabRow& r) { return r.id == id; })) {
                            const bool head = random.bounded(4) == 0;
                            const int at = random.bounded(int(next.size()) + 1);
                            next.insert(at, makeRow(id, QStringLiteral("Tab %1").arg(step * 10 + e), random.bounded(3) == 0, {}, head));
                        }
                    } else if (action == 1 && !next.isEmpty()) {
                        next.removeAt(random.bounded(int(next.size())));
                    } else if (action == 2 && next.size() >= 2) {
                        const int from = random.bounded(int(next.size()));
                        const int to = random.bounded(int(next.size()));
                        next.move(from, to);
                    } else if (action == 3 && !next.isEmpty()) {
                        auto& row = next[random.bounded(int(next.size()))];
                        row.title = QStringLiteral("Renamed %1").arg(step);
                        row.folded = !row.folded;
                        if (!row.head) row.pinned = random.bounded(2) == 1;
                    } else if (action == 4 && random.bounded(6) == 0) {
                        next.clear();
                    }
                }
                // Folder references only name heads present in the list.
                QList<QUuid> heads;
                for (const auto& row : next)
                    if (row.head) heads.append(row.id);
                for (auto& row : next) {
                    if (row.head) row.folder = row.id;
                    else if (!heads.isEmpty() && !row.pinned && random.bounded(3) == 0)
                        row.folder = heads.at(random.bounded(int(heads.size())));
                    else row.folder = {};
                }

                shown = next;
                model.show(shown);
                trace.append(QStringLiteral("%1:show(%2)").arg(step).arg(shown.size()));
            }

            const auto context = [&] {
                return QStringLiteral("seed=%1 trace=%2").arg(seed).arg(trace.join(QLatin1Char(' ')));
            };

            QVERIFY2(model.guest().has_value() == guestNumber.has_value(), qPrintable(context()));
            if (guestNumber) {
                QVERIFY2(model.rows().size() == shown.size() + 1, qPrintable(context()));
                QVERIFY2(model.rows().first(shown.size()) == shown, qPrintable(context()));
                QVERIFY2(model.number(model.rows().last().id) == *guestNumber, qPrintable(context()));
            } else if (pendingAdopted) {
                QVERIFY2(model.rows().size() == shown.size() + 1, qPrintable(context()));
                QVERIFY2(model.rows().first(shown.size()) == shown, qPrintable(context()));
                QVERIFY2(model.rows().last() == *pendingAdopted, qPrintable(context()));
            } else {
                QVERIFY2(model.rows() == shown, qPrintable(context()));
            }

            for (const auto& row : model.rows()) {
                if (previousNumbers.contains(row.id))
                    QVERIFY2(model.number(row.id) == previousNumbers.value(row.id), qPrintable(context()));
            }

            QString mismatch;
            QVERIFY2(rolesMatchRows(model, &mismatch), qPrintable(mismatch + QLatin1Char(' ') + context()));
        }
    }
};

WINDOW_SYSTEM_TEST_MAIN(TabModelTest, "tab-model", Core)
#include "tab_model_test.moc"
