// SPDX-License-Identifier: MIT
#include "layout_file.hpp"

#include <window_system/window_manager.hpp>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

using namespace window_system;

namespace {
// A saved workspace with two tabs.
QJsonObject savedLayout()
{
    WindowManager manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {"First", "label", {}});
    manager.addTab(window, {"Second", "label", {}});
    return manager.saveLayout();
}

bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QStringList copies(const QTemporaryDir& directory)
{
    return QDir(directory.path()).entryList({"window-layout-invalid-*.json"}, QDir::Files);
}
}

class LayoutFileTest : public QObject {
    Q_OBJECT
private slots:
    void validFileRestoresWithoutCopy();
    void missingFileIsNotAnError();
    void invalidSettingResetsOnlyItsSection_data();
    void invalidSettingResetsOnlyItsSection();
    void invalidShortcutsTableResetsOnlyTableState_data();
    void invalidShortcutsTableResetsOnlyTableState();
    void invalidFileKeepsTheFile_data();
    void invalidFileKeepsTheFile();
};

void LayoutFileTest::validFileRestoresWithoutCopy()
{
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const auto path = directory.filePath("window-layout.json");
    FolderId folder;
    QJsonObject layout;
    {
        WindowManager source;
        const auto window = source.createWindow();
        const auto first = source.addTab(window, {"First", "label", {}});
        const auto second = source.addTab(window, {"Second", "label", {}});
        folder = source.createTabFolder({first, second}, "Work", "blue");
        QVERIFY(!folder.isNull());
        QVERIFY(source.execute("tabFolder.setIcon", {{"folder", folder}, {"icon", "star"}}, window));
        layout = source.saveLayout();
    }
    QVERIFY(!layout.contains("behavior"));
    QVERIFY(!layout.contains("tabAppearance"));
    layout.insert("behavior", QJsonObject{{"newTabPosition", 99}});
    layout.insert("tabAppearance", QJsonObject{{"minimumTabWidth", -1}});
    QVERIFY(write(path, QJsonDocument(layout).toJson()));
    WindowManager manager;
    QVERIFY(manager.settings().setValue("tabs.minimumTabWidth", 220));
    QVERIFY(manager.settings().setValue("window.newTabPosition", "beginning"));
    const auto result = muxora::restoreLayoutFile(manager, path);
    QVERIFY(result.restored); QVERIFY(result.message.isEmpty());
    QCOMPARE(manager.behavior().newTabPosition, NewTabPosition::Beginning);
    QCOMPARE(manager.model().tabs().size(), 2);
    QCOMPARE(manager.model().folder(folder)->icon, QStringLiteral("star"));
    QCOMPARE(manager.tabAppearance().minimumTabWidth, 220);
    QVERIFY(copies(directory).isEmpty());
}

void LayoutFileTest::missingFileIsNotAnError()
{
    QTemporaryDir directory; QVERIFY(directory.isValid());
    WindowManager manager;
    const auto result = muxora::restoreLayoutFile(manager, directory.filePath("window-layout.json"));
    QVERIFY(!result.restored); QVERIFY(result.message.isEmpty()); QVERIFY(copies(directory).isEmpty());
}

void LayoutFileTest::invalidSettingResetsOnlyItsSection_data()
{
    QTest::addColumn<QString>("section");
    QTest::newRow("visibilityProfiles") << "visibilityProfiles";
    QTest::newRow("toolbarProfiles") << "toolbarProfiles";
}

void LayoutFileTest::invalidSettingResetsOnlyItsSection()
{
    QFETCH(QString, section);
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const auto path = directory.filePath("window-layout.json");
    auto layout = savedLayout();
    auto object = layout.value(section).toObject(); object.insert("workbench", false); layout.insert(section, object);
    const auto original = QJsonDocument(layout).toJson();
    QVERIFY(write(path, original));
    WindowManager manager;
    const auto result = muxora::restoreLayoutFile(manager, path);
    // The windows and tabs come back; only the broken section is reset.
    QVERIFY(result.restored);
    QCOMPARE(manager.model().tabs().size(), 2);
    QVERIFY(manager.saveLayout().value(section).toObject().isEmpty());
    QVERIFY2(!result.message.isEmpty(), "the user is told what was reset");
    const auto kept = copies(directory);
    QCOMPARE(kept.size(), 1); QCOMPARE(read(QDir(directory.path()).filePath(kept.first())), original);
    QVERIFY(result.message.contains(QDir::toNativeSeparators(QDir(directory.path()).filePath(kept.first()))));
}

void LayoutFileTest::invalidShortcutsTableResetsOnlyTableState_data()
{
    QTest::addColumn<QJsonValue>("value");
    QTest::newRow("null") << QJsonValue(QJsonValue::Null);
    QTest::newRow("array") << QJsonValue(QJsonArray{1, 2});
    QTest::newRow("string") << QJsonValue(QStringLiteral("bad"));
}

// Prevents a corrupt shortcutsTable field from discarding the saved windows and tabs.
void LayoutFileTest::invalidShortcutsTableResetsOnlyTableState()
{
    QFETCH(QJsonValue, value);
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const auto path = directory.filePath("window-layout.json");
    auto layout = savedLayout();
    layout.insert("shortcutsTable", value);
    QVERIFY(write(path, QJsonDocument(layout).toJson()));
    WindowManager manager;
    const auto result = muxora::restoreLayoutFile(manager, path);
    QVERIFY(result.restored);
    QVERIFY(result.message.isEmpty());
    QCOMPARE(manager.model().tabs().size(), 2);
    QVERIFY(manager.saveLayout().value("shortcutsTable").toObject().isEmpty());
    QVERIFY(copies(directory).isEmpty());
}

void LayoutFileTest::invalidFileKeepsTheFile_data()
{
    QTest::addColumn<QByteArray>("original");
    auto layout = savedLayout();
    layout.insert("schemaVersion", 99);
    QTest::newRow("invalidStructure") << QJsonDocument(layout).toJson();
    QTest::newRow("unreadableFile") << QByteArray("{ not json");
}

void LayoutFileTest::invalidFileKeepsTheFile()
{
    QFETCH(QByteArray, original);
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const auto path = directory.filePath("window-layout.json");
    QVERIFY(write(path, original));
    WindowManager manager;
    const auto result = muxora::restoreLayoutFile(manager, path);
    QVERIFY(!result.restored); QVERIFY(manager.model().windows().isEmpty()); QVERIFY(!result.message.isEmpty());
    const auto kept = copies(directory);
    QCOMPARE(kept.size(), 1); QCOMPARE(read(QDir(directory.path()).filePath(kept.first())), original);
}

QTEST_MAIN(LayoutFileTest)
#include "layout_file_test.moc"
