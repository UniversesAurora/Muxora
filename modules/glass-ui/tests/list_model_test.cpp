// SPDX-License-Identifier: MIT
#include <glass_ui/list_model.hpp>

#include <QAbstractItemModelTester>
#include <QTest>

using namespace Qt::StringLiterals;

namespace {

// Rows of one letter that tells them apart and what may change about them.
struct Letters final : glass_ui::ListModel {
    QStringList rows;
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(rows.size()); }
    QVariant data(const QModelIndex& index, int role) const override { return role == Qt::DisplayRole ? rows[index.row()] : QVariant(); }
    void show(const QStringList& now)
    {
        update(rows, now, [](const QString& a, const QString& b) { return a.front() == b.front(); });
    }
};

} // namespace

class ListModelTest final : public QObject {
    Q_OBJECT

private slots:
    // What a view holds on to stays the same row, or goes with it.
    void takesNewRowsAndKeepsTheOthers_data()
    {
        QTest::addColumn<QStringList>("now");
        QTest::addColumn<int>("first"); // Where they are then.
        QTest::addColumn<int>("last");
        QTest::newRow("changed") << QStringList{u"a1"_s, u"b1"_s, u"c1"_s} << 0 << 2;
        QTest::newRow("inserted") << QStringList{u"a"_s, u"x"_s, u"b"_s, u"c"_s} << 0 << 3;
        QTest::newRow("removed") << QStringList{u"a"_s, u"c"_s} << 0 << 1;
        QTest::newRow("in front") << QStringList{u"x"_s, u"a"_s, u"b"_s, u"c"_s} << 1 << 3;
        QTest::newRow("another of the same") << QStringList{u"a"_s, u"a"_s, u"b"_s, u"c"_s} << 0 << 3;
        QTest::newRow("only the last") << QStringList{u"c"_s} << -1 << 0;
        QTest::newRow("none") << QStringList() << -1 << -1;
    }
    void takesNewRowsAndKeepsTheOthers()
    {
        QFETCH(QStringList, now);
        Letters model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.show({u"a"_s, u"b"_s, u"c"_s});
        const QPersistentModelIndex first = model.index(0), last = model.index(2);
        QStringList told; // Once, when all of them are there.
        connect(&model, &glass_ui::ListModel::updated, this, [&] { told += model.rows; });
        model.show(now);
        QCOMPARE(model.rows, now);
        QCOMPARE(told, now);
        QTEST(first.row(), "first");
        QTEST(last.row(), "last");
    }
};

QTEST_GUILESS_MAIN(ListModelTest)
#include "list_model_test.moc"
