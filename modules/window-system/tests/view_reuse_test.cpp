// SPDX-License-Identifier: MIT
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>

#include <QCoreApplication>
#include <QJsonArray>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <algorithm>

using namespace window_system;

namespace {
QJsonObject snapshotWithInactiveTabs(int count)
{
    LayoutModel model;
    const auto window = model.createWindow();
    GroupId group;
    QVector<TabId> tabs;
    for (int index = 0; index < count; ++index) {
        const auto title = QStringLiteral("Tab %1").arg(index);
        const TabId tab = group.isNull() ? model.addTab(window, title)
                                         : model.addTab(window, title, group);
        if (tab.isNull()) return {};
        group = model.groupForTab(tab);
        tabs.append(tab);
    }
    WindowManager seed(WindowManager::Presentation::External);
    QuickWorkspace workspace(seed);
    seed.createWindow(WindowKind::Workbench);
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    auto snapshot = seed.saveLayout();
    snapshot.insert(QStringLiteral("model"), model.toJson());
    QJsonArray panes;
    for (const auto tab : tabs) {
        const auto* record = model.tab(tab);
        panes.append(QJsonObject{{"id", record->activePane.toString(QUuid::WithoutBraces)},
            {"title", record->title}, {"type", "test.text"}, {"state", QJsonObject{}},
            {"showIcon", true}, {"topBarSharing", "shared"}, {"bottomBarSharing", "shared"}});
    }
    snapshot.insert(QStringLiteral("panes"), panes);
    auto windows = snapshot.value("windows").toArray();
    auto metadata = windows.first().toObject();
    metadata.insert("id", window.toString(QUuid::WithoutBraces));
    metadata.insert("title", "Lazy tabs");
    windows.replace(0, metadata);
    snapshot.insert(QStringLiteral("windows"), windows);
    return snapshot;
}
void settle()
{
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}
} // namespace

class ViewReuseTest final : public QObject {
    Q_OBJECT

private slots:
    void cleanup() { settle(); }
    void contentVisibilityNotificationsAreCoalesced();
};

void ViewReuseTest::contentVisibilityNotificationsAreCoalesced()
{
    const auto snapshot = snapshotWithInactiveTabs(3);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    QVERIFY(manager.restoreLayout(snapshot));
    const auto window = manager.model().windowOrder().first();
    QTRY_VERIFY(workspace.window(window));
    manager.showWindow(window);
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(window)));
    settle();
    QVector<QVector<ContentVisibilityChange>> batches;
    manager.setContentVisibilityHandler([&batches](const QVector<ContentVisibilityChange>& changes) {
        batches.append(changes);
    });
    QTRY_COMPARE(batches.size(), 1);
    QCOMPARE(batches.first().size(), 3);
    batches.clear();
    const auto tabs = manager.model().orderedTabs(window);
    const auto initiallyActive = manager.context(window).tab;
    QVector<TabId> candidates;
    for (const auto tab : tabs) if (tab != initiallyActive) candidates.append(tab);
    QVERIFY(candidates.size() >= 2);
    QVERIFY(manager.activateTab(candidates[0]));
    QVERIFY(manager.activateTab(candidates[1]));
    QTRY_COMPARE(batches.size(), 1);
    const auto& last = batches.first();
    const auto previous = manager.model().tab(initiallyActive)->activePane;
    const auto current = manager.model().tab(candidates[1])->activePane;
    QVERIFY(std::any_of(last.cbegin(), last.cend(), [previous](const auto& change) {
        return change.pane == previous && !change.visible;
    }));
    QVERIFY(std::any_of(last.cbegin(), last.cend(), [current](const auto& change) {
        return change.pane == current && change.visible;
    }));
}

QTEST_MAIN(ViewReuseTest)
#include "view_reuse_test.moc"
