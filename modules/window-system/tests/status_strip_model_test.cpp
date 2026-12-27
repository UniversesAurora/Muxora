// SPDX-License-Identifier: MIT
// What the status strip says, without any window: host items first, then the
// message (with a transient one taking over until cleared, and no row at all
// when empty), then the workspace summary; hidden or empty items left out;
// updates in place; and plural tab counts in each language.
#include "quick/status_strip_model.hpp"
#include "support/test_main.hpp"

#include <window_system/localization.hpp>

#include <QAbstractItemModelTester>
#include <QSignalSpy>
#include <QTest>

using namespace window_system;
using namespace window_system::quick;

namespace {

struct Row {
    QString id;
    QString title;
    QString tip;
    QString command;
    bool operator==(const Row&) const = default;
};

QVector<Row> rowsOf(const StatusStripModel& model)
{
    const auto names = model.roleNames();
    const int idRole = names.key("itemId", -1);
    const int titleRole = names.key("title", -1);
    const int tipRole = names.key("tip", -1);
    const int commandRole = names.key("command", -1);
    QVector<Row> result;
    for (int row = 0; row < model.rowCount(); ++row) {
        const QModelIndex index = model.index(row, 0);
        result.append({
            .id = model.data(index, idRole).toString(),
            .title = model.data(index, titleRole).toString(),
            .tip = model.data(index, tipRole).toString(),
            .command = model.data(index, commandRole).toString(),
        });
    }
    return result;
}

} // namespace

Q_DECLARE_METATYPE(QVector<Row>)

class StatusStripModelTest final : public QObject {
    Q_OBJECT
private slots:
    void itemsMessageAndWorkspaceFollowPriorityAndVisibility_data()
    {
        QTest::addColumn<QVector<StatusItem>>("items");
        QTest::addColumn<QStringList>("hidden");
        QTest::addColumn<QString>("message");
        QTest::addColumn<QString>("transient");
        QTest::addColumn<QString>("tabTitle");
        QTest::addColumn<int>("tabCount");
        QTest::addColumn<QVector<Row>>("expected");

        QTest::newRow("no-message-shows-only-workspace")
            << QVector<StatusItem>{} << QStringList{} << QString{} << QString{}
            << QStringLiteral("First") << 2
            << QVector<Row>{{QStringLiteral("workspace"), QStringLiteral("First  ·  2 tabs"), {}, {}}};

        QTest::newRow("host-items-precede-message-and-workspace")
            << QVector<StatusItem>{{QStringLiteral("a"), QStringLiteral("Alpha"), QStringLiteral("Tip A"), QStringLiteral("cmd.a")},
                                   {QStringLiteral("b"), QStringLiteral("Beta"), {}, {}}}
            << QStringList{} << QStringLiteral("Saved") << QString{}
            << QStringLiteral("First") << 1
            << QVector<Row>{{QStringLiteral("a"), QStringLiteral("Alpha"), QStringLiteral("Tip A"), QStringLiteral("cmd.a")},
                            {QStringLiteral("b"), QStringLiteral("Beta"), {}, {}},
                            {QStringLiteral("message"), QStringLiteral("Saved"), {}, {}},
                            {QStringLiteral("workspace"), QStringLiteral("First  ·  1 tab"), {}, {}}};

        QTest::newRow("transient-overrides-message")
            << QVector<StatusItem>{{QStringLiteral("a"), QStringLiteral("Alpha"), {}, {}}}
            << QStringList{} << QStringLiteral("Saved") << QStringLiteral("Ctrl+K…")
            << QStringLiteral("First") << 1
            << QVector<Row>{{QStringLiteral("a"), QStringLiteral("Alpha"), {}, {}},
                            {QStringLiteral("message"), QStringLiteral("Ctrl+K…"), {}, {}},
                            {QStringLiteral("workspace"), QStringLiteral("First  ·  1 tab"), {}, {}}};

        QTest::newRow("empty-and-hidden-items-are-omitted")
            << QVector<StatusItem>{{QStringLiteral("empty"), {}, QStringLiteral("Tip"), QStringLiteral("cmd.a")},
                                   {QStringLiteral("hidden"), QStringLiteral("Hidden"), {}, {}},
                                   {QStringLiteral("shown"), QStringLiteral("Shown"), QStringLiteral("Tip S"), {}}}
            << QStringList{QStringLiteral("hidden"), QStringLiteral("workspace")}
            << QStringLiteral("Saved") << QString{}
            << QStringLiteral("First") << 3
            << QVector<Row>{{QStringLiteral("shown"), QStringLiteral("Shown"), QStringLiteral("Tip S"), {}},
                            {QStringLiteral("message"), QStringLiteral("Saved"), {}, {}}};

        QTest::newRow("all-hidden-leaves-empty-model")
            << QVector<StatusItem>{{QStringLiteral("a"), QStringLiteral("Alpha"), {}, {}}}
            << QStringList{QStringLiteral("a"), QStringLiteral("message"), QStringLiteral("workspace")}
            << QStringLiteral("Saved") << QStringLiteral("Ctrl+K…")
            << QStringLiteral("First") << 2
            << QVector<Row>{};
    }

    void itemsMessageAndWorkspaceFollowPriorityAndVisibility()
    {
        QFETCH(QVector<StatusItem>, items);
        QFETCH(QStringList, hidden);
        QFETCH(QString, message);
        QFETCH(QString, transient);
        QFETCH(QString, tabTitle);
        QFETCH(int, tabCount);
        QFETCH(QVector<Row>, expected);

        TranslationManager translations;
        QVERIFY(translations.installLanguage(UiLanguage::English));

        StatusStripModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setWorkspace(tabTitle, tabCount);
        model.setMessage(message, transient);
        model.setItems(items, hidden);

        QCOMPARE(rowsOf(model), expected);
        if (!expected.isEmpty()) {
            QCOMPARE(model.rowCount(model.index(0, 0)), 0);
            QVERIFY(!model.data(model.index(0, 0), Qt::DisplayRole).isValid());
        }
    }

    void updatesInPlaceAndRestoresMessageAfterTransient()
    {
        TranslationManager translations;
        QVERIFY(translations.installLanguage(UiLanguage::English));

        StatusStripModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setWorkspace(QStringLiteral("Main"), 1);
        model.setMessage(QStringLiteral("Saved"), {});
        model.setItems({{QStringLiteral("a"), QStringLiteral("Initial"), QStringLiteral("Old tip"), QStringLiteral("cmd.a")}}, {});

        QSignalSpy inserts(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removes(&model, &QAbstractItemModel::rowsRemoved);
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        QSignalSpy updates(&model, &QAbstractItemModel::dataChanged);

        model.setMessage(QStringLiteral("Saved while waiting"), QStringLiteral("Ctrl+K…"));
        QCOMPARE(rowsOf(model).at(1).title, QStringLiteral("Ctrl+K…"));
        model.setMessage(QStringLiteral("Saved while waiting"), {});
        QCOMPARE(rowsOf(model).at(1).title, QStringLiteral("Saved while waiting"));
        model.setItems({{QStringLiteral("a"), QStringLiteral("Updated"), QStringLiteral("New tip"), QStringLiteral("cmd.a")}}, {});
        QCOMPARE(rowsOf(model).first(), (Row{QStringLiteral("a"), QStringLiteral("Updated"), QStringLiteral("New tip"), QStringLiteral("cmd.a")}));

        QCOMPARE(inserts.count(), 0);
        QCOMPARE(removes.count(), 0);
        QCOMPARE(resets.count(), 0);
        QCOMPARE(updates.count(), 3);
    }

    void tabsAreCountedInEachLanguage_data()
    {
        QTest::addColumn<bool>("chinese");
        QTest::addColumn<int>("count");
        for (const bool chinese : {false, true})
            for (const int count : {0, 1, 2})
                QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(chinese ? "zh" : "en").arg(count))) << chinese << count;
    }

    void tabsAreCountedInEachLanguage()
    {
        QFETCH(bool, chinese);
        QFETCH(int, count);
        TranslationManager translations;
        QVERIFY(translations.installLanguage(chinese ? UiLanguage::SimplifiedChinese : UiLanguage::English));

        StatusStripModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        const auto tabs = chinese ? QStringLiteral("%1 个标签").arg(count)
            : QStringLiteral("%1 %2").arg(count).arg(count == 1 ? "tab" : "tabs");

        model.setWorkspace(QStringLiteral("User title"), count);
        QCOMPARE(rowsOf(model), (QVector<Row>{{QStringLiteral("workspace"), QStringLiteral("User title  ·  ") + tabs, {}, {}}}));
        model.setWorkspace({}, count);
        QCOMPARE(rowsOf(model), (QVector<Row>{{QStringLiteral("workspace"), tabs, {}, {}}}));
    }
};

WINDOW_SYSTEM_TEST_MAIN(StatusStripModelTest, "status-strip-model", Core)
#include "status_strip_model_test.moc"
