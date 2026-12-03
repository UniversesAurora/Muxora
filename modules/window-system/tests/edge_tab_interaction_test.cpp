#include "translation_checks.hpp"
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include "docking/dock_surface.hpp"
#include "docking/tab_strip.hpp"
#include "style/tab_label_geometry.hpp"
#include "docking/edge_tab_button.hpp"
#include "docking/drag_presentation.hpp"
#include "chrome/workspace_window.hpp"
#include "authored_mouse_input.hpp"

#include <QAbstractButton>
#include <QApplication>
#include <QEnterEvent>
#include <QImage>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScrollBar>
#include <QScreen>
#include <QStyle>
#include <QTest>
#include <QScrollArea>
#include <QSignalSpy>
#include <QJsonObject>
#include <QToolButton>
#include <QWheelEvent>

using namespace window_system;

namespace {
QAbstractButton* edgeButton(QWidget* window, TabId id) {
    for (auto* button : window->findChildren<QAbstractButton*>())
        if (button->isVisible() && button->objectName() == "EdgeButton" && button->property("tabId").toUuid() == id) return button;
    return nullptr;
}
QWidget* content(const QString& name) { auto* widget = new QLabel(name); widget->setObjectName(name); return widget; }
TabOptions options(const QString& title) { TabOptions result; result.title = title; result.contentType = "test"; return result; }
void showTestWindow(QWidget* window) { window->setWindowFlag(Qt::WindowStaysOnTopHint); window->show(); }
GroupTabs* groupView(QWidget* window, GroupId id)
{
    for (auto* widget : window->findChildren<QWidget*>())
        if (auto* group = dynamic_cast<GroupTabs*>(widget);
            group && group->isVisible() && group->property("groupId").toUuid() == id) return group;
    return nullptr;
}
void sendDragMouse(QWidget* receiver, QEvent::Type type, QPoint global,
                   Qt::MouseButton button = Qt::NoButton)
{
    test::authoredMouseInput().takePriority();
    QMouseEvent event(type, receiver->mapFromGlobal(global), global, button, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(receiver, &event);
    test::authoredMouseInput().takePriority();
    QApplication::processEvents();
}
// A strip tab's width with a title of `title` pixels (tab strip design 2.1).
int stripTabWidth(const TabBar* bar, int index, int title)
{
    const int icon = bar->appearance().showIcons && !bar->tabIcon(index).isNull() ? bar->iconSize().width() : 0;
    return tabBarTabWidth({0, icon, title});
}
QWidget* dragLabelPreview()
{
    for (auto* widget : QApplication::topLevelWidgets())
        if (widget->objectName() == "DragLabelPreview") return widget;
    return nullptr;
}
}

class EdgeTabInteractionTest final : public QObject {
    Q_OBJECT
    translation_test::ChineseUiCatalog chineseUi_;
private slots:
    void initTestCase() { QVERIFY(chineseUi_.install()); }
    void cleanup() { test::authoredMouseInput().finish(); }
    void peekShowsTheRealContentAndSharedBars_data();
    void peekShowsTheRealContentAndSharedBars();
    void independentTitleLimitsFollowActualDragPresentations_data();
    void independentTitleLimitsFollowActualDragPresentations();
};

void EdgeTabInteractionTest::peekShowsTheRealContentAndSharedBars_data()
{
    QTest::addColumn<int>("edge");
    QTest::newRow("left") << int(Edge::Left);
    QTest::newRow("right") << int(Edge::Right);
    QTest::newRow("top") << int(Edge::Top);
    QTest::newRow("bottom") << int(Edge::Bottom);
}
void EdgeTabInteractionTest::peekShowsTheRealContentAndSharedBars()
{
    QFETCH(int, edge);
    WindowManager manager;
    const auto windowId = manager.createWindow();
    auto* document = new QPlainTextEdit;
    document->setPlainText(QStringLiteral("Persistent editor content"));
    const auto tab = manager.addTab(windowId, document, options("Editor"));
    const auto pane = manager.model().tab(tab)->activePane;
    auto* top = content("top shared bar"); auto* bottom = content("bottom shared bar");
    QVERIFY(manager.setPaneTopBar(pane, top)); QVERIFY(manager.setPaneBottomBar(pane, bottom));
    QVERIFY(manager.moveTabToEdge(tab, Edge(edge)));
    auto* window = manager.windowWidget(windowId); showTestWindow(window);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QVERIFY(manager.activateTab(tab));
    auto* peek = window->findChild<QFrame*>("PeekPanel"); QVERIFY(peek);
    QTRY_VERIFY(document->isVisible()); QTRY_VERIFY(top->isVisible()); QTRY_VERIFY(bottom->isVisible());
    QVERIFY(document->width() > 120); QVERIFY(document->height() > 80);
    QVERIFY(peek->isAncestorOf(document)); QVERIFY(peek->isAncestorOf(top)); QVERIFY(peek->isAncestorOf(bottom));
    QCOMPARE(manager.paneWidget(pane), document);
    QTest::keyClicks(document, " kept");
    QVERIFY(document->toPlainText().contains(" kept"));
    auto* surface = dynamic_cast<DockSurface*>(window->findChild<QFrame*>("DockSurface")); QVERIFY(surface);
    surface->closePeek(); QVERIFY(!document->isVisible());
    QVERIFY(manager.activateTab(tab));
    QTRY_VERIFY(document->isVisible()); QVERIFY(top->isVisible()); QVERIFY(bottom->isVisible());
    QCOMPARE(manager.paneWidget(pane), document);
    QVERIFY(document->toPlainText().contains(" kept"));
    QVERIFY(manager.pinTab(tab, true));
    QTRY_VERIFY(document->isVisible()); QCOMPARE(manager.paneWidget(pane), document);
    QVERIFY(manager.model().validate().ok);
}
void EdgeTabInteractionTest::independentTitleLimitsFollowActualDragPresentations_data()
{
    QTest::addColumn<bool>("sidebarSource");
    QTest::newRow("tab-bar-source") << false;
    QTest::newRow("sidebar-source") << true;
}

void EdgeTabInteractionTest::independentTitleLimitsFollowActualDragPresentations()
{
    QFETCH(bool, sidebarSource);
    WindowManager manager; auto appearance = manager.tabAppearance();
    appearance.showIcons = false; appearance.showSidebarIcons = false;
    appearance.showNumbers = false; appearance.showSidebarNumbers = false;
    appearance.clipTitles = true; appearance.maximumTitleWidth = 73;
    appearance.clipSidebarTitles = true; appearance.maximumSidebarTitleWidth = 137;
    QVERIFY(manager.setTabAppearance(appearance));
    const auto available = qApp->primaryScreen()->availableGeometry();
    const QSize size(qMin(900, available.width() - 24), qMin(650, available.height() - 24));
    const auto window = manager.createWindow(WindowKind::Workbench, {"Drag title limits", size});
    const QString title(25, QLatin1Char('W'));
    const auto anchor = manager.addTab(window, content("Anchor"), options(title));
    const auto anchorGroup = manager.model().groupForTab(anchor);
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom}) {
        const auto side = manager.addTab(window, content(QString("Edge %1").arg(int(edge))), options(title), anchorGroup);
        QVERIFY(manager.moveTabToEdge(side, edge));
    }
    auto* editor = new QPlainTextEdit("Persistent drag content"); const QPointer<QPlainTextEdit> observed(editor);
    const auto moving = manager.addTab(window, editor, options(title), anchorGroup);
    if (sidebarSource) QVERIFY(manager.moveTabToEdge(moving, Edge::Left));
    const auto pane = manager.model().tab(moving)->activePane;
    auto* host = static_cast<WorkspaceWindow*>(manager.windowWidget(window));
    host->move(available.topLeft() + QPoint(12, 12)); showTestWindow(host);
    QVERIFY(QTest::qWaitForWindowExposed(host));
    for (int policy = 0; policy < 2; ++policy) {
        if (policy) {
            appearance.maximumTitleWidth = 137; appearance.maximumSidebarTitleWidth = 73;
            QVERIFY(manager.setTabAppearance(appearance));
        }
        QVERIFY(manager.activateTab(moving));
        QTRY_VERIFY(editor->isVisible());
        const auto before = manager.model().toJson();
        const auto sourceGroup = manager.model().groupForTab(moving);
        QWidget* receiver = nullptr; QRect sourceLabel;
        if (sidebarSource) {
            auto* button = edgeButton(host, moving); QVERIFY(button); receiver = button;
            sourceLabel = QRect(button->mapToGlobal(QPoint()), button->size());
        } else {
            auto* group = groupView(host, sourceGroup); QVERIFY(group); auto* bar = group->tabBar(); receiver = bar;
            const int index = manager.model().group(sourceGroup)->tabs.indexOf(moving);
            sourceLabel = bar->tabRect(index).translated(bar->mapToGlobal(QPoint()));
        }
        const QPoint threshold = sourceLabel.center() + (sidebarSource ? QPoint(0, 20) : QPoint(20, 0));
        const auto sourceStrip = sidebarSource ? host->surface()->edgeBarRects().value(Edge::Left)
            : host->surface()->tabBarRects().value(sourceGroup);
        QVERIFY(sourceStrip.contains(threshold));
        sendDragMouse(receiver, QEvent::MouseButtonPress, sourceLabel.center(), Qt::LeftButton);
        sendDragMouse(receiver, QEvent::MouseMove, threshold);
        QCOMPARE(QWidget::mouseGrabber(), host);
        // A rail shows a label window; a strip lifts its own tab.
        int sourceExtent = appearance.maximumSidebarTitleWidth + 16;
        if (sidebarSource) {
            auto* labelOnly = dragLabelPreview(); QVERIFY(labelOnly && labelOnly->isVisible());
            QCOMPARE(labelOnly->height(), sourceExtent + 12);
        } else {
            auto* bar = groupView(host, sourceGroup)->tabBar();
            sourceExtent = stripTabWidth(bar, manager.model().group(sourceGroup)->tabs.indexOf(moving), appearance.maximumTitleWidth);
            QCOMPARE(bar->liftedRect().width(), sourceExtent);
        }
        const auto sourceGap = sidebarSource ? host->surface()->edgeInsertionPreviewRect(Edge::Left)
            : host->surface()->insertionPreviewRect(sourceGroup);
        QCOMPARE(sidebarSource ? sourceGap.height() : sourceGap.width(), sourceExtent);
        QCOMPARE(manager.model().toJson(), before); QCOMPARE(manager.paneWidget(pane), editor);
        QVERIFY(editor->isVisible());

        // The first exit creates the carrier; subsequent targets only change its presentation.
        sendDragMouse(host, QEvent::MouseMove, host->surface()->centralRectGlobal().center());
        QPointer<WorkspaceWindow> carrier = dynamic_cast<WorkspaceWindow*>(QWidget::mouseGrabber());
        QVERIFY(carrier && carrier != host); QVERIFY(!dragLabelPreview());
        const auto duringDrag = manager.model().toJson();
        const auto carrierId = carrier->id();
        for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom}) {
            auto* targetGroup = groupView(host, manager.model().groupForTab(anchor)); QVERIFY(targetGroup);
            const auto tabPoint = targetGroup->viewportRectGlobal().center();
            sendDragMouse(carrier, QEvent::MouseMove, tabPoint);
            QCOMPARE(carrier->dragPresentation(), WorkspaceWindow::DragPresentation::Tab);
            auto* carriedGroup = groupView(carrier, manager.model().groupForTab(moving)); QVERIFY(carriedGroup);
            const int carried = stripTabWidth(carriedGroup->tabBar(), 0, appearance.maximumTitleWidth);
            QCOMPARE(carriedGroup->tabBar()->tabRect(0).width(), carried);
            QCOMPARE(targetGroup->insertionPreviewRectGlobal().width(), carried);
            QCOMPARE(carrier->surface()->dragLabelExtent(moving, false), carried);

            const bool vertical = edge == Edge::Left || edge == Edge::Right;
            const auto area = host->surface()->edgeBarRects().value(edge); QVERIFY(!area.isEmpty());
            const QPoint point = vertical ? QPoint(area.center().x(), area.top() + 8)
                : QPoint(area.left() + 8, area.center().y());
            sendDragMouse(carrier, QEvent::MouseMove, point);
            QCOMPARE(carrier->dragPresentation(), WorkspaceWindow::DragPresentation(int(WorkspaceWindow::DragPresentation::Left) + int(edge)));
            auto* label = carrier->findChild<QAbstractButton*>("DragEdgeLabel"); QVERIFY(label && label->isVisible());
            QCOMPARE(vertical ? label->height() : label->width(), appearance.maximumSidebarTitleWidth + 16);
            const auto gap = host->surface()->edgeInsertionPreviewRect(edge); QVERIFY(!gap.isEmpty());
            QCOMPARE(vertical ? gap.height() : gap.width(), appearance.maximumSidebarTitleWidth + 16);
            QCOMPARE(carrier->surface()->dragLabelExtent(moving, true), appearance.maximumSidebarTitleWidth + 16);
            QCOMPARE(label->text(), title); QCOMPARE(label->toolTip(), title); QCOMPARE(label->accessibleName(), title);
            QCOMPARE(manager.model().tab(moving)->title, title); QCOMPARE(manager.model().tab(moving)->activePane, pane);
            QCOMPARE(manager.paneWidget(pane), editor); QVERIFY(observed && observed->isVisible());
            QCOMPARE(manager.model().toJson(), duringDrag);
        }
        QTest::keyClick(carrier, Qt::Key_Escape); QApplication::processEvents();
        QVERIFY(!QWidget::mouseGrabber()); QVERIFY(!manager.model().window(carrierId));
        QCOMPARE(manager.model().toJson(), before); QCOMPARE(manager.paneWidget(pane), editor);
        QCOMPARE(editor->toPlainText(), QStringLiteral("Persistent drag content"));
        QVERIFY(manager.model().validate());
    }
}

QTEST_MAIN(EdgeTabInteractionTest)
#include "edge_tab_interaction_test.moc"
