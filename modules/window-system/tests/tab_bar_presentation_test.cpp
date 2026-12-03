// SPDX-License-Identifier: MIT
#include "chrome/workspace_window.hpp"
#include "docking/dock_surface.hpp"
#include "docking/tab_strip.hpp"
#include "style/tab_label_geometry.hpp"
#include "docking/edge_strip.hpp"
#include "commands/popup_menu.hpp"
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include <QApplication>
#include <QLabel>
#include <QEnterEvent>
#include <QJsonArray>
#include <QMenuBar>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QStackedWidget>
#include <QStyleOptionSlider>
#include <QTest>
#include <QToolButton>
#include <QWheelEvent>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>

using namespace window_system;

class TabBarPresentationTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void lastClosePublishesTheFinalGeometryBeforeRemoval();
    void departingFramesSurviveTheirSourceStrip_data();
    void departingFramesSurviveTheirSourceStrip();
};

void TabBarPresentationTest::lastClosePublishesTheFinalGeometryBeforeRemoval()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    manager.addTab(root, {"one", "label", {}});
    QTRY_VERIFY(workspace.window(root));
    manager.showWindow(root); auto* window = workspace.window(root);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QJsonObject saved;
    connect(&manager, &WindowManager::lastWindowAboutToClose, this, [&] { saved = manager.saveLayout(); });
    window->setGeometry(100, 120, 640, 480);
    QVERIFY(manager.requestCloseWindow(root));
    QVERIFY(!saved.isEmpty()); const auto record = saved.value("windows").toArray()[0].toObject();
    QCOMPARE(record.value("x").toInt(), 100); QCOMPARE(record.value("y").toInt(), 120);
    QCOMPARE(record.value("width").toInt(), 640); QCOMPARE(record.value("height").toInt(), 480);
    QVERIFY(manager.model().windows().isEmpty());
}

void TabBarPresentationTest::departingFramesSurviveTheirSourceStrip_data()
{
    QTest::addColumn<TabBarPlacement>("placement");
    for (const auto side : {TabBarPlacement::Top, TabBarPlacement::Bottom, TabBarPlacement::Left, TabBarPlacement::Right})
        QTest::newRow(qPrintable(QString::number(int(side)))) << side;
}

void TabBarPresentationTest::departingFramesSurviveTheirSourceStrip()
{
    QFETCH(TabBarPlacement, placement);
    const bool animations = TabBar::animationsAllowed(); TabBar::setAnimationsEnabled(true);
    const auto restore = qScopeGuard([=] { TabBar::setAnimationsEnabled(animations); });
    if (!TabBar::animationsAllowed()) QSKIP("System client-area animations are disabled");
    auto bar = std::make_unique<TabBar>(defaultTheme(), nullptr);
    bar->setAppearance(TabAppearance{}, placement);
    bar->resize(bar->vertical() ? QSize(220, 300) : QSize(700, 50)); bar->setAvailableSize(bar->size());
    const auto removed = QUuid::createUuid();
    for (int index = 0; index < 2; ++index) {
        bar->addTab({}, index == 0 ? QStringLiteral("Removed label") : QStringLiteral("Remaining label"));
        bar->setTabData(index, index == 0 ? removed : QUuid::createUuid());
    }
    bar->setCurrentIndex(0); bar->show(); QVERIFY(QTest::qWaitForWindowExposed(bar.get()));
    auto previous = bar->captureVisualState(); QVERIFY(previous.value(removed).retired);
    bar->removeTab(0); bar->transitionFrom(std::move(previous));
    const auto frame = bar->captureStripFrame(bar->font(), bar->layoutDirection());
    QCOMPARE(frame->departures.size(), 1); QCOMPARE(frame->departures.first().id, removed);
    const auto& label = frame->departures.first().label;
    QCOMPARE(label.state.title, QStringLiteral("Removed label"));
    QVERIFY(label.surface); QVERIFY(!label.surface->joined); QVERIFY(label.surface->body.isEmpty());
    QVERIFY(!label.state.elevationManaged); QCOMPARE(label.presence.opacity, qreal(1));
    QTRY_VERIFY_WITH_TIMEOUT(bar->captureStripFrame(bar->font(), bar->layoutDirection())->departures.isEmpty(), 1000);
    bar.reset();
    QCOMPARE(label.state.title, QStringLiteral("Removed label")); QVERIFY(!label.parts.title.isEmpty());
}

QTEST_MAIN(TabBarPresentationTest)
#include "tab_bar_presentation_test.moc"
