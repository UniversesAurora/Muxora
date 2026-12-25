// SPDX-License-Identifier: MIT
#include "chrome/strip_constraints.hpp"
#include "quick/command_strip_host_item.hpp"
#include "quick/command_strip_item.hpp"
#include "quick/picture_item.hpp"
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/ui_scale.hpp>

#include <QGuiApplication>
#include <QJsonArray>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

namespace {
QJsonObject profile(const QJsonObject& snapshot, bool floating)
{
    return snapshot.value("toolbarProfiles").toObject().value(floating ? "floating" : "workbench").toObject();
}

QJsonObject windowRecord(const QJsonObject& snapshot, WindowId id)
{
    for (const auto& value : snapshot.value("windows").toArray()) {
        const auto record = value.toObject();
        if (record.value("id").toString() == id.toString(QUuid::WithoutBraces)) return record;
    }
    return {};
}

bool initializeQuickToolbars(WindowManager& manager, QuickWorkspace& workspace)
{
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    for (const auto id : manager.model().windowOrder()) {
        // Materialize the same complete default layout used by the old fixture.
        if (!manager.setToolbarsLocked(id, false) || !manager.setToolbarsLocked(id, true)) return false;
    }
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    return true;
}

QJsonObject quickLayout(WindowManager& manager, QuickWorkspace& workspace, WindowId id)
{
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    return windowRecord(manager.saveLayout(), id).value("strips").toObject();
}

// Caption controls have a fixed width; width edits use the window's menu strip.
QString menuStrip(bool floating)
{
    return floating ? QStringLiteral("floating-menu") : QStringLiteral("menu");
}

quick::CommandStripItem* stripItem(QQuickWindow* view, const QString& id)
{
    for (auto* item : view->contentItem()->findChildren<quick::CommandStripItem*>())
        if (item->property("stripId").toString() == id) return item;
    return nullptr;
}
} // namespace

class ToolbarProfileTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    void latestEditSurvivesSavingOlderWindows();
    void unrelatedEditsInOlderWindowsKeepTheNewestOrder();
    void windowKindsRestoreTheirOwnLayoutAndLiveContent();
    void closingEveryFloatingWindowKeepsItsDefault();
    void incompleteSnapshotsDoNotReconstructProfiles();
    void malformedProfilesLeaveTheManagerUntouched_data();
    void malformedProfilesLeaveTheManagerUntouched();
    void cancellingToolbarDragDoesNotPublish();
    void exclusionsMergePerButton();
    void synchronousSavingObservesOnlyTheCompletedRestore();
};

// Each edit becomes its window kind's profile and the latest one wins.
// Moving, resizing and saving an older window publish nothing, and the other
// kind keeps its own profile.
void ToolbarProfileTest::latestEditSurvivesSavingOlderWindows()
{
    WindowManager manager;
    QuickWorkspace managerWorkspace(manager);
    const auto root = manager.createWindow();
    const auto first = manager.createWindow(WindowKind::Floating, {}, root);
    const auto second = manager.createWindow(WindowKind::Floating, {}, root);
    const auto opposite = manager.createWindow(WindowKind::Workbench, {}, root);
    QVERIFY(initializeQuickToolbars(manager, managerWorkspace));
    QVERIFY(manager.setToolbarWidth(opposite, menuStrip(false), 211));
    const auto oppositeEdit = quickLayout(manager, managerWorkspace, opposite);
    QVERIFY(manager.moveToolbar(first, "caption-controls", ToolbarArea::Top, 0, 0));
    const auto firstEdit = quickLayout(manager, managerWorkspace, first);
    QCOMPARE(profile(manager.saveLayout(), true), firstEdit);
    QVERIFY(manager.setToolbarWidth(second, menuStrip(true), 236));
    QVERIFY(manager.moveToolbar(second, "caption-controls", ToolbarArea::Bottom, 0, 0));
    const auto newestEdit = quickLayout(manager, managerWorkspace, second);
    QVERIFY(newestEdit != firstEdit);
    QCOMPARE(profile(manager.saveLayout(), true), newestEdit);

    auto* older = managerWorkspace.window(first);
    QVERIFY(older);
    older->resize(820, 540); older->setPosition(90, 70);
    QTRY_COMPARE(older->size(), QSize(820, 540));
    const auto snapshot = manager.saveLayout();
    QCOMPARE(profile(snapshot, true), newestEdit);
    QCOMPARE(profile(snapshot, false), oppositeEdit);
    QCOMPARE(windowRecord(snapshot, first).value("strips").toObject(), firstEdit);
    QCOMPARE(windowRecord(snapshot, second).value("strips").toObject(), newestEdit);
    const auto third = manager.createWindow(WindowKind::Floating, {}, root);
    QCOMPARE(quickLayout(manager, managerWorkspace, third), newestEdit);
    QCOMPARE(quickLayout(manager, managerWorkspace, first), firstEdit);

    WindowManager restarted;
    QuickWorkspace restartedWorkspace(restarted);
    QVERIFY(restarted.restoreLayout(snapshot));
    QCOMPARE(quickLayout(restarted, restartedWorkspace, first), firstEdit);
    QCOMPARE(quickLayout(restarted, restartedWorkspace, second), newestEdit);
    const auto fourth = restarted.createWindow(WindowKind::Floating, {}, root);
    QCOMPARE(quickLayout(restarted, restartedWorkspace, fourth), newestEdit);
    QCOMPARE(profile(restarted.saveLayout(), true), newestEdit);
    QCOMPARE(profile(restarted.saveLayout(), false), oppositeEdit);

    // A later width edit updates that field without restoring the old order.
    QVERIFY(manager.setToolbarWidth(first, menuStrip(true), 244));
    const auto latest = profile(manager.saveLayout(), true);
    QCOMPARE(latest.value("rows"), newestEdit.value("rows"));
    QCOMPARE(latest.value("bottomRows"), newestEdit.value("bottomRows"));
    QCOMPARE(latest.value("strips").toObject().value(menuStrip(true)).toObject().value("width"), QJsonValue(244));
}

void ToolbarProfileTest::unrelatedEditsInOlderWindowsKeepTheNewestOrder()
{
    WindowManager manager;
    QuickWorkspace managerWorkspace(manager);
    const auto owner = manager.createWindow();
    const auto first = owner;
    const auto second = manager.createWindow(WindowKind::Workbench, {}, owner);
    QVERIFY(initializeQuickToolbars(manager, managerWorkspace));
    const auto oldOrder = quickLayout(manager, managerWorkspace, second).value("rows");
    QVERIFY(manager.moveToolbar(first, "caption-controls", ToolbarArea::Top, 0, 0));
    QVERIFY(manager.setToolbarWidth(first, "menu", 232));
    const auto sorted = quickLayout(manager, managerWorkspace, first);
    QVERIFY(sorted.value("rows") != oldOrder);

    manager.setToolbarsLocked(second, false);
    const auto menu = "menu";
    QVERIFY(manager.setToolbarItemVisible(second, menu, "view", false));
    const auto updated = profile(manager.saveLayout(), false);
    QCOMPARE(updated.value("rows"), sorted.value("rows"));
    QCOMPARE(updated.value("locked"), QJsonValue(false));
    const auto settings = updated.value("strips").toObject();
    QCOMPARE(settings.value(menu).toObject().value("width"), QJsonValue(232));
    QVERIFY(settings.value(menu).toObject().value("excluded").toArray().contains(QStringLiteral("view")));
    // The old window can keep its displayed order without publishing it.
    QCOMPARE(quickLayout(manager, managerWorkspace, second).value("rows"), oldOrder);
    WindowManager restarted;
    QuickWorkspace restartedWorkspace(restarted);
    QVERIFY(restarted.restoreLayout(manager.saveLayout()));
    const auto fresh = restarted.createWindow(WindowKind::Workbench, {}, owner);
    const auto freshLayout = quickLayout(restarted, restartedWorkspace, fresh);
    QCOMPARE(freshLayout.value("rows"), sorted.value("rows"));
    QCOMPARE(freshLayout.value("locked"), QJsonValue(false));
    QVERIFY(restarted.toolbarState(fresh, menu)->hiddenItems.contains("view"));

    // Moving a strip in the old instance explicitly replaces the order
    // dimension, while retaining a newer width it has never adjusted.
    QVERIFY(manager.moveToolbar(second, menu, ToolbarArea::Bottom, 0, 0));
    const auto moved = profile(manager.saveLayout(), false);
    QCOMPARE(moved.value("rows"), quickLayout(manager, managerWorkspace, second).value("rows"));
    QCOMPARE(moved.value("bottomRows"), quickLayout(manager, managerWorkspace, second).value("bottomRows"));
    QCOMPARE(moved.value("strips").toObject().value(menu).toObject().value("width"), QJsonValue(232));
}

void ToolbarProfileTest::windowKindsRestoreTheirOwnLayoutAndLiveContent()
{
    WindowManager manager;
    QuickWorkspace managerWorkspace(manager);
    const auto root = manager.createWindow(); const auto owner = manager.createWindow();
    managerWorkspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto tab = manager.addTab(root, {"content", "label", {}});
    const auto pane = manager.model().tab(tab)->activePane;
    QVERIFY(initializeQuickToolbars(manager, managerWorkspace));
    QPointer<QQuickItem> content = managerWorkspace.content(pane);
    QVERIFY(manager.moveToolbar(root, "menu", ToolbarArea::Bottom, 0, 0));
    QVERIFY(manager.setToolbarItemVisible(root, "menu", "view", false));
    QVERIFY(manager.setToolbarVisible(root, "workspace", false));
    const auto workbench = quickLayout(manager, managerWorkspace, root);
    QVERIFY(manager.demoteWindow(root, owner));
    QCoreApplication::sendPostedEvents(&managerWorkspace, QEvent::MetaCall);
    QVERIFY(manager.moveToolbar(root, "caption-controls", ToolbarArea::Top, 0, 1));
    QVERIFY(manager.moveToolbar(root, "title", ToolbarArea::Top, 0, 0));
    QVERIFY(manager.setToolbarWidth(root, "floating-menu", 214));
    const auto floating = quickLayout(manager, managerWorkspace, root);
    QCOMPARE(floating.value("rows").toArray().first().toArray(), (QJsonArray{"title", "floating-menu", "caption-controls"}));
    QVERIFY(!floating.value("strips").toObject().contains("menu"));
    QVERIFY(!floating.value("strips").toObject().contains("workspace"));
    QCOMPARE(profile(manager.saveLayout(), false), workbench);
    QCOMPARE(profile(manager.saveLayout(), true), floating);
    for (int cycle = 0; cycle < 3; ++cycle) {
        QVERIFY(manager.promoteWindow(root)); QCOMPARE(quickLayout(manager, managerWorkspace, root), workbench);
        QCOMPARE(managerWorkspace.content(pane), content.data());
        QVERIFY(manager.demoteWindow(root, owner)); QCOMPARE(quickLayout(manager, managerWorkspace, root), floating);
        QCOMPARE(managerWorkspace.content(pane), content.data());
    }
    const auto snapshot = manager.saveLayout();
    WindowManager restarted;
    QuickWorkspace restartedWorkspace(restarted);
    restartedWorkspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    QVERIFY(restarted.restoreLayout(snapshot));
    QCOMPARE(quickLayout(restarted, restartedWorkspace, root), floating);
    QVERIFY(restarted.promoteWindow(root)); QCOMPARE(quickLayout(restarted, restartedWorkspace, root), workbench);
    QVERIFY(restarted.demoteWindow(root, owner)); QCOMPARE(quickLayout(restarted, restartedWorkspace, root), floating);
    QCOMPARE(profile(restarted.saveLayout(), false), workbench);
    QCOMPARE(profile(restarted.saveLayout(), true), floating);
}

void ToolbarProfileTest::closingEveryFloatingWindowKeepsItsDefault()
{
    WindowManager manager;
    QuickWorkspace managerWorkspace(manager);
    const auto root = manager.createWindow();
    const auto floating = manager.createWindow(WindowKind::Floating, {}, root);
    QVERIFY(initializeQuickToolbars(manager, managerWorkspace));
    QVERIFY(manager.moveToolbar(floating, "caption-controls", ToolbarArea::Top, 0, 0));
    QVERIFY(manager.setToolbarWidth(floating, "floating-menu", 221));
    const auto customized = quickLayout(manager, managerWorkspace, floating);
    QVERIFY(manager.requestCloseWindow(floating));
    QVERIFY(!manager.model().window(floating));
    const auto snapshot = manager.saveLayout();
    QCOMPARE(profile(snapshot, true), customized);
    WindowManager restarted;
    QuickWorkspace restartedWorkspace(restarted);
    QVERIFY(restarted.restoreLayout(snapshot));
    const auto next = restarted.createWindow(WindowKind::Floating, {}, root);
    QCOMPARE(quickLayout(restarted, restartedWorkspace, next), customized);
    QVERIFY(!quickLayout(restarted, restartedWorkspace, root).value("strips").toObject().contains("floating-menu"));
}

void ToolbarProfileTest::incompleteSnapshotsDoNotReconstructProfiles()
{
    WindowManager manager;
    QuickWorkspace managerWorkspace(manager);
    const auto owner = manager.createWindow();
    const auto floating = manager.createWindow(WindowKind::Floating, {}, owner);
    int created = 0;
    managerWorkspace.setContentFactory([&created](const TabOptions&, PaneId) { ++created; return new QQuickItem; });
    const auto tab = manager.addTab(owner, {"retained", "label", {}});
    const auto pane = manager.model().tab(tab)->activePane;
    QVERIFY(initializeQuickToolbars(manager, managerWorkspace));
    QPointer<QQuickItem> content = managerWorkspace.content(pane);
    created = 0;
    const auto before = manager.saveLayout();
    for (const auto* field : {"toolbarProfiles", "visibilityProfiles"}) {
        auto incomplete = before; incomplete.remove(field);
        QVERIFY(!manager.restoreLayout(incomplete));
        QCoreApplication::sendPostedEvents(&managerWorkspace, QEvent::MetaCall);
        QCOMPARE(created, 0);
        QCOMPARE(manager.saveLayout(), before);
        QCOMPARE(managerWorkspace.content(pane), content.data());
    }
    auto mixed = before;
    auto records = mixed.value("windows").toArray();
    for (qsizetype i = 0; i < records.size(); ++i) {
        auto record = records[i].toObject();
        if (record.value("id").toString() != floating.toString(QUuid::WithoutBraces)) continue;
        auto hybrid = quickLayout(manager, managerWorkspace, owner);
        auto rows = hybrid.value("rows").toArray();
        rows[0] = QJsonArray{"caption-controls", "floating-menu", "title", "menu"};
        hybrid.insert("rows", rows);
        auto settings = hybrid.value("strips").toObject();
        settings.insert("floating-menu", quickLayout(manager, managerWorkspace, floating).value("strips").toObject().value("floating-menu"));
        hybrid.insert("strips", settings); record.insert("strips", hybrid);
        records[i] = record;
    }
    mixed.insert("windows", records);
    QVERIFY(!manager.restoreLayout(mixed));
    QCoreApplication::sendPostedEvents(&managerWorkspace, QEvent::MetaCall);
    QCOMPARE(created, 0);
    QCOMPARE(manager.saveLayout(), before);
    QCOMPARE(managerWorkspace.content(pane), content.data());
}

void ToolbarProfileTest::malformedProfilesLeaveTheManagerUntouched_data()
{
    QTest::addColumn<QString>("place");
    for (const auto* place : {"not-object", "unknown-kind", "profile", "current", "inactive", "inactive-of-other-kind"})
        QTest::newRow(place) << QString::fromLatin1(place);
}

// A toolbar layout is checked wherever it is saved: the profile of a kind,
// the window's own and the one it keeps for its other kind. What makes one
// bad is in toolbar-layout and view-state.
void ToolbarProfileTest::malformedProfilesLeaveTheManagerUntouched()
{
    QFETCH(QString, place);
    WindowManager manager;
    QuickWorkspace workspace(manager);
    const auto root = manager.createWindow();
    int created = 0;
    workspace.setContentFactory([&created](const TabOptions&, PaneId) { ++created; return new QQuickItem; });
    manager.addTab(root, {"content", "label", {}});
    QVERIFY(initializeQuickToolbars(manager, workspace));
    QVERIFY(manager.setToolbarWidth(root, "workspace", 224));
    created = 0;
    const auto before = manager.saveLayout();
    const auto good = profile(before, false);
    auto bad = good;
    auto strips = bad.value("strips").toObject(); strips.insert("floating-menu", QJsonObject{}); bad.insert("strips", strips);
    auto malformed = before;
    auto profiles = before.value("toolbarProfiles").toObject();
    auto records = before.value("windows").toArray(); auto record = records[0].toObject();
    if (place == "unknown-kind") profiles.insert("tool", good);
    if (place == "profile") profiles.insert("workbench", bad);
    if (place == "current") record.insert("strips", bad);
    if (place == "inactive") record.insert("stripLayouts", QJsonObject{{"workbench", bad}});
    if (place == "inactive-of-other-kind") record.insert("stripLayouts", QJsonObject{{"floating", good}});
    records[0] = record; malformed.insert("windows", records);
    malformed.insert("toolbarProfiles", place == "not-object" ? QJsonValue(QJsonArray{}) : QJsonValue(profiles));
    QVERIFY(malformed != before);
    QVERIFY(!manager.restoreLayout(malformed));
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    QCOMPARE(created, 0);
    QCOMPARE(manager.saveLayout(), before);
}

// A toolbar drag publishes nothing while it moves; Esc keeps the window's
// layout and the same strip.
void ToolbarProfileTest::cancellingToolbarDragDoesNotPublish()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto owner = manager.createWindow();
    const auto id = owner;
    manager.addTab(id, {QStringLiteral("Content")});
    QTRY_VERIFY(workspace.window(id));
    const QPointer<QQuickWindow> view(workspace.window(id));
    view->resize(1000, 600);
    view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
    QVERIFY(manager.setToolbarsLocked(id, false));
    QPointer<quick::CommandStripItem> controls;
    QTRY_VERIFY((controls = stripItem(view, "caption-controls")));
    const auto* host = view->contentItem()->findChild<quick::CommandStripHostItem*>();
    QVERIFY(host);
    QTRY_COMPARE(qRound(host->width()), view->width());
    const auto before = windowRecord(manager.saveLayout(), id).value("strips").toObject();
    const auto profilesBefore = manager.saveLayout().value("toolbarProfiles");
    const auto preview = [&] {
        for (auto* item : view->contentItem()->childItems())
            if (qobject_cast<quick::PictureItem*>(item)) return item;
        return static_cast<QQuickItem*>(nullptr);
    };
    const auto handle = controls->mapToScene(QPointF(uiPixels(stripHandleWidth) / 2.0, controls->height() / 2)).toPoint();
    const auto target = host->bottomArea()->mapToScene(QPointF(70, -uiPixels(compactRowHeight) / 2.0)).toPoint();
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, handle);
    QTest::mouseMove(view, handle + QPoint(12, 0));
    QTest::mouseMove(view, (handle + target) / 2);
    QTest::mouseMove(view, target);
    QTRY_VERIFY(preview());
    QCOMPARE(manager.saveLayout().value("toolbarProfiles"), profilesBefore);
    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!preview());
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, target);
    QCOMPARE(windowRecord(manager.saveLayout(), id).value("strips").toObject(), before);
    QCOMPARE(manager.saveLayout().value("toolbarProfiles"), profilesBefore);
    QCOMPARE(stripItem(view, "caption-controls"), controls.data());
}

void ToolbarProfileTest::exclusionsMergePerButton()
{
    WindowManager manager;
    QuickWorkspace managerWorkspace(manager);
    const auto root = manager.createWindow();
    const auto first = root;
    const auto second = manager.createWindow(WindowKind::Workbench, {}, root);
    QVERIFY(initializeQuickToolbars(manager, managerWorkspace));
    const auto menu = "menu";
    QVERIFY(manager.setToolbarItemVisible(first, menu, "file", false));
    QVERIFY(manager.setToolbarItemVisible(second, menu, "view", false));
    auto excluded = profile(manager.saveLayout(), false).value("strips").toObject().value(menu).toObject().value("excluded").toArray();
    QCOMPARE(excluded.size(), 2); QVERIFY(excluded.contains("file")); QVERIFY(excluded.contains("view"));
    QVERIFY(manager.setToolbarItemVisible(second, menu, "view", true));
    excluded = profile(manager.saveLayout(), false).value("strips").toObject().value(menu).toObject().value("excluded").toArray();
    QCOMPARE(excluded, QJsonArray{"file"});
    const auto next = manager.createWindow(WindowKind::Workbench, {}, root);
    QCoreApplication::sendPostedEvents(&managerWorkspace, QEvent::MetaCall);
    QVERIFY(manager.toolbarState(next, menu)->hiddenItems.contains("file"));
    QVERIFY(!manager.toolbarState(next, menu)->hiddenItems.contains("view"));
}

void ToolbarProfileTest::synchronousSavingObservesOnlyTheCompletedRestore()
{
    WindowManager original;
    QuickWorkspace originalWorkspace(original);
    const auto root = original.createWindow(); const auto second = original.createWindow();
    QVERIFY(initializeQuickToolbars(original, originalWorkspace));
    QVERIFY(original.moveToolbar(root, "menu", ToolbarArea::Bottom, 0, 0));
    const auto complete = quickLayout(original, originalWorkspace, root);
    QVERIFY(original.demoteWindow(root, second));
    QCoreApplication::sendPostedEvents(&originalWorkspace, QEvent::MetaCall);
    QVERIFY(original.moveToolbar(root, "title", ToolbarArea::Top, 0, 0));
    const auto floating = quickLayout(original, originalWorkspace, root);
    QVERIFY(original.moveToolbar(second, "caption-controls", ToolbarArea::Top, 0, 0));
    const auto snapshot = original.saveLayout();
    WindowManager restored;
    QuickWorkspace restoredWorkspace(restored);
    QVector<QJsonObject> saves;
    connect(&restored, &WindowManager::layoutChanged, this, [&] { saves.append(restored.saveLayout()); });
    QVERIFY(restored.restoreLayout(snapshot));
    QCOMPARE(saves.size(), 1);
    QCOMPARE(saves[0].value("toolbarProfiles"), snapshot.value("toolbarProfiles"));
    QCOMPARE(windowRecord(saves[0], root).value("strips").toObject(), floating);
    QCOMPARE(windowRecord(saves[0], root).value("stripLayouts").toObject().value("workbench").toObject(), complete);
    QCOMPARE(windowRecord(saves[0], second).value("strips"), windowRecord(snapshot, second).value("strips"));
}

WINDOW_SYSTEM_TEST_MAIN(ToolbarProfileTest, "toolbar-profile", Gui)
#include "toolbar_profile_test.moc"
