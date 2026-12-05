// SPDX-License-Identifier: MIT
// A Quick tab group's strip (tab strip design 2–6, 10, 12, 13): how settings,
// input and drag state reach the shared controller through the group, with
// a few representative states each. The geometry itself is covered at the
// logic layer by tab-layout; exact pixel placement is appearance and is not
// checked here.
//
// State dimensions:
//   placement      top, bottom, left, right; central and pinned independent
//   rows           single, multiple; collapse off, push, overlay
//   sticky sizing  normal, shrink, compact (quick-sticky-tabs covers the details)
//   folders        none, expanded, collapsed with or without the current tab
//   input          click, middle click, hover, press, wheel, context menu, drag
//   owner          a bare group; a manager's window for the last cases
#include "quick/button_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "quick/tab_foreground_item.hpp"
#include "quick/tab_label_text_item.hpp"
#include "style/tab_label_geometry.hpp"
#include "style/tab_painter.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/tab_strip_limits.hpp>
#include <window_system/window_manager.hpp>

#include <QAccessible>
#include <QGuiApplication>
#include <QPixmap>
#include <QPointer>
#include <QQuickWindow>
#include <QStyleHints>
#include <QTest>
#include <QWheelEvent>
#include <algorithm>

using namespace window_system;
using namespace window_system::quick;

namespace {
using Action = TabPointerDecision::Action;
constexpr auto oneTab = TabLayoutInput::Carried::Tab;

// One group of `count` tabs alone in a window, as the Widgets GroupTabs
// fixture: the group reports what the strip decides and changes nothing.
struct Strip {
    Strip(const TabAppearance& appearance, QSize size, int count, bool icons = false, bool pinned = false)
    {
        window.resize(size);
        group = new GroupItem(defaultTheme(), window.contentItem());
        group->setSize(size);
        group->tabBar()->setAnimationPolicy(false);
        group->setAppearance(appearance, pinned);
        QPixmap icon(16, 16); icon.fill(Qt::white);
        for (int index = 0; index < count; ++index) {
            const auto id = QUuid::createUuid(); ids.append(id);
            const auto title = QStringLiteral("MMMM tab %1").arg(index + 1);
            group->addTab(new QQuickItem, icons ? QIcon(icon) : QIcon(), title, id);
            TabRecord record; record.id = id; record.title = title;
            group->setTabMetadata(index, record);
        }
        group->stripAction = [this](const TabPointerDecision& decision) { actions.append(decision); };
    }
    bool show()
    {
        window.show();
        if (!QTest::qWaitForWindowExposed(&window)) return false;
        bar()->setSmoothScrolling(false);
        return true;
    }
    [[nodiscard]] TabBarItem* bar() const { return group->tabBar(); }
    [[nodiscard]] const TabStripController& strip() const { return group->tabBar()->controller(); }
    [[nodiscard]] QPoint scene(QPoint local) const { return bar()->mapToScene(QPointF(local)).toPoint(); }
    [[nodiscard]] QPoint global(QPoint local) const { return bar()->mapToGlobal(QPointF(local)).toPoint(); }
    [[nodiscard]] QRect sceneRect(const QQuickItem* item) const { return item->mapRectToScene(QRectF(QPointF(), item->size())).toRect(); }
    [[nodiscard]] QRect barRect() const { return QRect(QPoint(), bar()->size().toSize()); }
    void click(QPoint local, Qt::MouseButton button = Qt::LeftButton) { QTest::mouseClick(&window, button, {}, scene(local)); }
    void wheel(QPoint local, int delta)
    {
        const auto point = QPointF(scene(local));
        QWheelEvent event(point, window.mapToGlobal(point), {}, QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&window, &event);
    }
    void folders(QVector<TabStripFolder> folders) { bar()->edit([&] { bar()->controller().setFolders(std::move(folders)); }); }
    // The distinct rows that show tabs, top to bottom.
    [[nodiscard]] QVector<int> rows() const
    {
        QVector<int> result;
        for (int index = 0; index < strip().count(); ++index) {
            const auto rect = strip().tabRect(index);
            if (!rect.isEmpty() && !result.contains(rect.top())) result.append(rect.top());
        }
        std::sort(result.begin(), result.end());
        return result;
    }
    [[nodiscard]] int count(Action action) const
    {
        return int(std::count_if(actions.cbegin(), actions.cend(), [action](const auto& decision) { return decision.action == action; }));
    }

    QQuickWindow window;
    GroupItem* group;
    QVector<TabId> ids;
    QVector<TabPointerDecision> actions;
};

DragAnchor grabOf(QRect label, QPoint point) { return DragAnchor{point - label.topLeft(), label.size()}; }

// One Quick window of a manager: the last cases check what the strip does
// when the manager drives it.
struct Managed {
    explicit Managed(QSize size, const TabAppearance* appearance = nullptr)
    {
        if (appearance) ok = manager.setTabAppearance(*appearance);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Strip"), size});
    }
    TabId add(int index, GroupId group = {})
    {
        return manager.addTab(window, {QStringLiteral("MMMM tab %1").arg(index + 1), QStringLiteral("test"), {}}, group);
    }
    bool show()
    {
        if (!ok || !QTest::qWaitFor([this] { return view(); }) || !QTest::qWaitForWindowExposed(view())) return false;
        dock = view()->contentItem()->findChild<DockSurfaceItem*>();
        return dock;
    }
    [[nodiscard]] QQuickWindow* view() const { return workspace.window(window); }
    [[nodiscard]] QPoint scene(GroupItem* group, QPoint local) const
    {
        return group->tabBar()->mapToScene(QPointF(local)).toPoint();
    }

    WindowManager manager;
    QuickWorkspace workspace{manager};
    WindowId window;
    DockSurfaceItem* dock = nullptr;
    bool ok = true;
};
} // namespace

class QuickTabStripTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QGuiApplication::setQuitOnLastWindowClosed(false); }

    // Every shown tab lies inside the strip, apart from the others, and a
    // click selects what is drawn there; a folder header is not a tab.
    void paintingAndHitTestingAgree_data()
    {
        QTest::addColumn<int>("placement"); QTest::addColumn<bool>("multiline"); QTest::addColumn<int>("sizing");
        for (const auto placement : {TabBarPlacement::Top, TabBarPlacement::Bottom, TabBarPlacement::Left, TabBarPlacement::Right})
            for (const bool multiline : {false, true})
                for (const auto sizing : {StickyTabSizing::Normal, StickyTabSizing::Compact}) {
                    if (multiline && (placement == TabBarPlacement::Left || placement == TabBarPlacement::Right)) continue;
                    QTest::newRow(qPrintable(QStringLiteral("p%1-rows%2-sizing%3").arg(int(placement)).arg(multiline).arg(int(sizing))))
                        << int(placement) << multiline << int(sizing);
                }
    }
    void paintingAndHitTestingAgree()
    {
        QFETCH(int, placement); QFETCH(bool, multiline); QFETCH(int, sizing);
        TabAppearance appearance; appearance.centralPlacement = TabBarPlacement(placement); appearance.multiline = multiline;
        appearance.stickySizing = StickyTabSizing(sizing);
        Strip s(appearance, {560, 420}, 14, true);
        s.group->setStickyCount(2);
        s.folders({{QUuid::createUuid(), QStringLiteral("Folder"), {}, false, 4, 3}});
        QVERIFY(s.show());
        const auto& strip = s.strip();
        QVector<QRect> shown;
        for (int index = 0; index < strip.count(); ++index) {
            const auto rect = strip.tabRect(index);
            if (rect.isEmpty()) continue;
            QVERIFY(s.barRect().contains(rect));
            QCOMPARE(strip.tabAt(rect.center()), index);
            for (const auto& other : shown) QVERIFY(!other.intersects(rect));
            shown.append(rect);
            s.click(rect.center());
            QCOMPARE(s.group->currentIndex(), index);
        }
        QVERIFY(shown.size() >= 4);
        const auto header = strip.folderHeaderRect(0);
        if (!header.isEmpty()) {
            QCOMPARE(strip.folderAt(header.center()), 0); QCOMPARE(strip.tabAt(header.center()), -1);
            for (const auto& rect : shown) QVERIFY(!rect.intersects(header));
        }
    }

    // Wrapped rows keep every tab, apart and in order, with no scrolling;
    // rows touch, and a click on the last row shows that tab's page.
    void multilineWrapsAndKeepsEveryTab()
    {
        TabAppearance appearance; appearance.multiline = true; appearance.stickyMultiline = true; appearance.showNewTabButton = false;
        Strip s(appearance, {410, 300}, 9);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        QTRY_VERIFY(s.rows().size() > 1);
        QVERIFY(!strip.isOverflowing());
        for (int index = 0; index < strip.count(); ++index) {
            const auto rect = strip.tabRect(index); QVERIFY(!rect.isEmpty());
            QVERIFY(s.barRect().contains(rect));
            QCOMPARE(strip.tabData(index).toUuid(), s.ids[index]);
            for (int other = index + 1; other < strip.count(); ++other) QVERIFY(!rect.intersects(strip.tabRect(other)));
        }
        const auto rows = s.rows();
        for (int row = 1; row < rows.size(); ++row) QCOMPARE(rows[row], rows[row - 1] + strip.metrics().rowHeight);
        const int last = strip.count() - 1;
        s.click(strip.tabRect(last).center());
        QCOMPARE(s.group->currentIndex(), last);
        QVERIFY(s.group->page(s.ids[last]) && s.group->page(s.ids[last])->isVisible());
    }

    // The list and sidebar actions end the first row; only the new-tab
    // controls follow the last tab (tab strip design 3.5).
    void endControlsEndTheFirstRow_data()
    {
        QTest::addColumn<bool>("pinned"); QTest::addColumn<bool>("newTab"); QTest::addColumn<bool>("multiline");
        for (const bool pinned : {false, true}) for (const bool newTab : {false, true}) for (const bool multiline : {false, true})
            QTest::newRow(qPrintable(QStringLiteral("pinned%1-new%2-rows%3").arg(pinned).arg(newTab).arg(multiline))) << pinned << newTab << multiline;
    }
    void endControlsEndTheFirstRow()
    {
        QFETCH(bool, pinned); QFETCH(bool, newTab); QFETCH(bool, multiline);
        TabAppearance appearance; appearance.multiline = multiline; appearance.showNewTabButton = newTab;
        Strip s(appearance, {520, 400}, 12, false, pinned);
        if (pinned) s.group->setPinnedActions([] {}, [] {});
        QVERIFY(s.show());
        const auto& strip = s.strip();
        auto* list = s.group->findChild<ButtonItem*>(QStringLiteral("TabListButton"));
        QVERIFY(list && list->isVisible());
        // The end controls, in the strip's coordinates.
        QRect end = s.bar()->mapRectFromScene(QRectF(s.sceneRect(list))).toRect();
        for (auto* button : s.group->findChildren<ButtonItem*>())
            if (button->isVisible() && button->toolTip().startsWith(QStringLiteral("Unpin")))
                end |= s.bar()->mapRectFromScene(QRectF(s.sceneRect(button))).toRect();
        QVERIFY(end.right() >= s.barRect().right() - strip.metrics().rowHeight);
        QVERIFY(end.top() <= s.rows().first() + strip.metrics().rowHeight / 2);
        for (int index = 0; index < strip.count(); ++index) QVERIFY(!strip.tabRect(index).intersects(end));
        auto* create = s.group->findChild<ButtonItem*>(QStringLiteral("NewTabButton"));
        QVERIFY(create);
        QCOMPARE(create->isVisible(), newTab);
        if (!newTab) return;
        const auto createRect = [&] { return s.bar()->mapRectFromScene(QRectF(s.sceneRect(create))).toRect(); };
        QVERIFY(!createRect().intersects(end));
        // Scrolled to the end, the new-tab controls follow the last tab on
        // its row; the exact spacing is appearance.
        s.bar()->edit([&] { s.bar()->controller().setScrollOffset(strip.maximumScrollOffset()); });
        const auto last = strip.tabRect(strip.count() - 1);
        QVERIFY(createRect().left() > last.right());
        QVERIFY(createRect().left() - last.right() < strip.metrics().rowHeight / 2);
        QVERIFY(qAbs(createRect().center().y() - last.center().y()) <= 1);
    }

    // Collapsed rows show the current tab's row and a count of the rest;
    // the count expands them, pushing the pages or over them, and the
    // strip collapses again as each policy says (tab strip design 3.4).
    void collapsedRowsShowACountAndExpand_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("push") << int(TabRowExpansion::Push);
        QTest::newRow("overlay") << int(TabRowExpansion::Overlay);
    }
    void collapsedRowsShowACountAndExpand()
    {
        QFETCH(int, mode);
        TabAppearance appearance; appearance.multiline = true; appearance.stickyMultiline = true;
        appearance.showAllRows = false; appearance.stickyShowAllRows = false; appearance.rowExpansion = TabRowExpansion(mode);
        Strip s(appearance, {500, 400}, 20);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        s.group->setCurrentIndex(15);
        QTRY_COMPARE(s.rows().size(), 1);
        QVERIFY(!strip.tabRect(15).isEmpty());
        auto* count = s.group->findChild<ButtonItem*>(QStringLiteral("TabRowCountButton"));
        QVERIFY(count && count->isVisible());
        QVERIFY(strip.hiddenTabs() > 0);
        QCOMPARE(strip.controlState().countText, QStringLiteral("+%1").arg(strip.hiddenTabs()));
        // The count has no icon; its text sits whole inside the button.
        quick::TabLabelTextItem* countText = nullptr;
        for (auto* child : count->childItems()) if (auto* text = dynamic_cast<quick::TabLabelTextItem*>(child)) countText = text;
        QVERIFY(countText);
        const int textWidth = QFontMetrics(QGuiApplication::font()).horizontalAdvance(strip.controlState().countText);
        QVERIFY(countText->x() >= 0 && countText->x() + textWidth <= count->width());
        QVERIFY(count->toolTip().contains(QString::number(strip.hiddenTabs())));
        const auto content = s.group->contentRect();
        QTest::mouseClick(&s.window, Qt::LeftButton, {}, s.sceneRect(count).center());
        QTRY_VERIFY(strip.expanded());
        QCOMPARE(strip.hiddenTabs(), 0);
        for (int index = 0; index < strip.count(); ++index) QVERIFY(!strip.tabRect(index).isEmpty() || strip.isOverflowing());
        if (TabRowExpansion(mode) == TabRowExpansion::Push) {
            // Push: the pages give way. Selecting a tab keeps the rows open;
            // the count collapses them.
            QTRY_VERIFY(s.group->contentRect().top() > content.top());
            s.click(strip.tabRect(1).center());
            QVERIFY(strip.expanded());
            QTest::mouseClick(&s.window, Qt::LeftButton, {}, s.sceneRect(count).center());
        } else {
            // Overlay: the pages keep their place; the rows cover them, and a
            // press on the pages closes them.
            QCOMPARE(s.group->contentRect(), content);
            QVERIFY(s.bar()->y() + s.bar()->height() > content.top());
            QTest::mouseClick(&s.window, Qt::LeftButton, {}, QPoint(content.left() + 5, content.bottom() - 5));
        }
        QTRY_VERIFY(!strip.expanded());
        QTRY_COMPARE(s.group->contentRect(), content);
        QCOMPARE(s.rows().size(), 1);
    }

    // With the setting, the wheel expands collapsed rows and collapses them
    // to the current tab's row; without it, it leaves them.
    void wheelExpandsAndCollapsesRows()
    {
        TabAppearance appearance; appearance.multiline = true; appearance.stickyMultiline = true;
        appearance.showAllRows = false; appearance.stickyShowAllRows = false; appearance.rowExpansion = TabRowExpansion::Push;
        appearance.wheelExpandRows = true; appearance.showNewTabButton = false;
        Strip s(appearance, {410, 300}, 12);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        QTRY_COMPARE(s.rows().size(), 1);
        const auto over = strip.tabRect(0).center();
        s.wheel(over, -120);
        QTRY_VERIFY(strip.expanded());
        QVERIFY(s.rows().size() > 1);
        for (int index = 0; index < strip.count(); ++index) QVERIFY(!strip.tabRect(index).isEmpty());
        const int later = strip.count() - 1;
        s.group->setCurrentIndex(later);
        s.wheel(over, 120);
        QTRY_VERIFY(!strip.expanded());
        QTRY_COMPARE(s.rows().size(), 1);
        QVERIFY(!strip.tabRect(later).isEmpty());
        QCOMPARE(s.group->currentIndex(), later);
        appearance.wheelExpandRows = false; s.group->setAppearance(appearance);
        s.wheel(strip.tabRect(later).center(), -120);
        QTest::qWait(50);
        QVERIFY(!strip.expanded());
    }

    void wheelScrollsAOneRowStrip()
    {
        TabAppearance appearance; appearance.showNewTabButton = false; appearance.wheelExpandRows = true;
        Strip s(appearance, {400, 200}, 12);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        QCOMPARE(s.rows().size(), 1);
        const int current = s.group->currentIndex();
        const auto over = strip.tabRect(0).center();
        s.wheel(over, -120);
        QTRY_VERIFY(strip.scrollOffset() > 0);
        s.wheel(over, 120);
        QTRY_COMPARE(strip.scrollOffset(), 0);
        QCOMPARE(s.group->currentIndex(), current);
    }

    // Scrolled, the halves of a tab still give the slots before and after
    // it, at the pointer's place on screen.
    void insertionFollowsTheScrolledStrip()
    {
        TabAppearance appearance; appearance.showNewTabButton = false;
        Strip s(appearance, {400, 200}, 18);
        QVERIFY(s.show());
        s.bar()->edit([&] { s.bar()->controller().setScrollOffset(s.strip().contentTabRect(9).left()); });
        QVERIFY(s.strip().scrollOffset() > 0);
        const auto ninth = s.strip().tabRect(9);
        QVERIFY(s.barRect().contains(ninth.center()));
        QCOMPARE(s.group->insertionIndex(s.global(ninth.center() - QPoint(8, 0)), oneTab), 9);
        QCOMPARE(s.group->insertionIndex(s.global(ninth.center() + QPoint(8, 0)), oneTab), 10);
    }

    // Icons and numbers change the labels' width; the new-tab setting shows
    // and hides its controls.
    void displayFlagsChangeLabelWidthsAndCreationControls()
    {
        Strip s({}, {640, 250}, 2, true);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const int original = strip.tabRect(0).width();
        TabAppearance appearance; appearance.showIcons = false; s.group->setAppearance(appearance);
        QTRY_COMPARE(strip.tabRect(0).width(), original - strip.iconSize().width() - tabPartGap);
        const int noIcon = strip.tabRect(0).width();
        appearance.showNumbers = true; s.group->setAppearance(appearance);
        QTRY_COMPARE(strip.tabRect(0).width(), noIcon + QFontMetrics(QGuiApplication::font()).horizontalAdvance(QStringLiteral("1")) + tabPartGap);
        auto* create = s.group->findChild<ButtonItem*>(QStringLiteral("NewTabButton"));
        QVERIFY(create && create->isVisible());
        appearance.showNewTabButton = false; s.group->setAppearance(appearance);
        QVERIFY(!create->isVisible());
        appearance.showNewTabButton = true; s.group->setAppearance(appearance);
        QVERIFY(create->isVisible());
    }

    // A clipped title keeps its full text for the tip, the list and screen
    // readers; unclipped, the tab takes its natural width again.
    void clippedTitlesKeepTheirFullText()
    {
        Strip s({}, {800, 200}, 0);
        const QString title = QStringLiteral("A rather long title that will not fit");
        s.group->addTab(new QQuickItem, {}, title, QUuid::createUuid());
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const int natural = strip.naturalTabWidth(0);
        TabAppearance appearance; appearance.clipTitles = true; appearance.maximumTitleWidth = 60; appearance.showIcons = false;
        s.group->setAppearance(appearance);
        QCOMPARE(strip.tabRect(0).width(), tabBarTabWidth({0, 0, 60}));
        QVERIFY(strip.tabRect(0).width() < natural);
        QCOMPARE(strip.tabText(0), title);
        auto* accessible = QAccessible::queryAccessibleInterface(s.bar()); QVERIFY(accessible);
        QCOMPARE(accessible->child(0)->text(QAccessible::Name), title);
        appearance.clipTitles = false; s.group->setAppearance(appearance);
        QCOMPARE(strip.tabRect(0).width(), strip.naturalTabWidth(0));
    }

    // Selecting a tab may delete the strip at once, by pointer or by key.
    void activationCanDestroyTheStrip_data()
    {
        QTest::addColumn<bool>("keyboard");
        QTest::newRow("pointer") << false;
        QTest::newRow("keyboard") << true;
    }
    void activationCanDestroyTheStrip()
    {
        QFETCH(bool, keyboard);
        QQuickWindow window; window.resize(700, 100);
        QPointer<TabBarItem> bar = new TabBarItem(defaultTheme(), window.contentItem());
        bar->setAnimationPolicy(false);
        bar->edit([&] {
            auto& controller = bar->controller();
            controller.setAvailableSize({700, 32});
            for (const auto* title : {"First", "Second"}) controller.setTabData(controller.addTab({}, QString::fromLatin1(title)), QUuid::createUuid());
        });
        bar->setSize(bar->controller().displaySize({700, 32}));
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto point = bar->mapToScene(QPointF(bar->controller().tabRect(1).center())).toPoint();
        connect(bar, &TabBarItem::currentChanged, &window, [view = bar.data()](int) { delete view; });
        if (keyboard) { bar->forceActiveFocus(); QTest::keyClick(&window, Qt::Key_End); }
        else QTest::mousePress(&window, Qt::LeftButton, {}, point);
        QVERIFY(!bar);
        if (!keyboard) QTest::mouseRelease(&window, Qt::LeftButton, {}, point);
    }

    // Releasing away from a pressed close target cancels; releasing on it
    // closes.
    void closeTargetClosesOnlyWhenReleasedOnIt()
    {
        TabAppearance appearance; appearance.showNewTabButton = false; appearance.showIcons = false;
        Strip s(appearance, {600, 200}, 1);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const auto tab = strip.tabRect(0);
        const QPoint body(tab.left() + 4, tab.center().y());
        QTest::mouseMove(&s.window, s.scene(body));
        const auto target = strip.actionRect(0);
        QVERIFY(!target.isEmpty()); QVERIFY(tab.contains(target));
        QTest::mouseMove(&s.window, s.scene(target.center()));
        QTest::mousePress(&s.window, Qt::LeftButton, {}, s.scene(target.center()));
        QTest::mouseMove(&s.window, s.scene(body));
        QTest::mouseRelease(&s.window, Qt::LeftButton, {}, s.scene(body));
        QCOMPARE(s.count(Action::CloseTab), 0);
        QTest::mouseMove(&s.window, s.scene(target.center()));
        s.click(target.center());
        QCOMPARE(s.count(Action::CloseTab), 1);
        QCOMPARE(s.actions.last().index, 0);
    }

    // A sticky tab's action unsticks it; a regular tab's closes it.
    void stickyTabsAlwaysShowTheirAction()
    {
        TabAppearance appearance; appearance.showNewTabButton = false; appearance.showIcons = false;
        Strip s(appearance, {600, 200}, 2);
        s.group->setStickyCount(1);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        QTest::mouseMove(&s.window, s.scene(s.barRect().bottomRight() - QPoint(2, 2)));
        QVERIFY(!strip.actionRect(0).isEmpty());
        s.click(strip.actionRect(0).center());
        QCOMPARE(s.count(Action::UnstickTab), 1); QCOMPARE(s.count(Action::CloseTab), 0);
        QCOMPARE(s.actions.last().index, 0);
        QTest::mouseMove(&s.window, s.scene(strip.tabRect(1).center()));
        QTRY_VERIFY(!strip.actionRect(1).isEmpty());
        s.click(strip.actionRect(1).center());
        QCOMPARE(s.count(Action::CloseTab), 1); QCOMPARE(s.count(Action::UnstickTab), 1);
        QCOMPARE(s.actions.last().index, 1);
    }

    // The active tab stays in place while clipped titles change width; it
    // moves back only as far as needed past the end, and back and forth
    // does not drift. Without a shown active tab the leading tab stays.
    void titleWidthChangesKeepTheActiveTabInPlace()
    {
        TabAppearance appearance; appearance.showNewTabButton = false; appearance.showIcons = false;
        appearance.clipTitles = true; appearance.maximumTitleWidth = 120;
        Strip s(appearance, {600, 200}, 0);
        for (int index = 0; index < 30; ++index)
            s.group->addTab(new QQuickItem, {}, QStringLiteral("Tab %1 ").arg(index) + QString(30, QLatin1Char('W')), QUuid::createUuid());
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const auto viewport = strip.scrollViewport();
        const auto screenLeft = [&](int index) { return strip.contentTabRect(index).left() - strip.scrollOffset() - viewport.left(); };
        s.group->setCurrentIndex(15);
        s.group->restoreScrollOffset(strip.contentTabRect(15).left() - viewport.left() - 200);
        QTRY_COMPARE(screenLeft(15), 200);
        QCoreApplication::processEvents();
        const auto apply = [&](int width) {
            appearance.maximumTitleWidth = width; s.group->setAppearance(appearance); QCoreApplication::processEvents();
        };
        for (const int width : {40, 0, 80, 120}) { apply(width); QCOMPARE(screenLeft(15), 200); }
        apply(400);
        QCOMPARE(screenLeft(15) + strip.contentTabRect(15).width(), viewport.width());
        apply(120);
        const int pushed = screenLeft(15);
        QVERIFY(pushed < 200);
        apply(40); apply(120);
        QCOMPARE(screenLeft(15), pushed);
        s.group->restoreScrollOffset(strip.contentTabRect(3).left() - viewport.left());
        QTRY_COMPARE(screenLeft(3), 0);
        QCoreApplication::processEvents();
        QVERIFY(screenLeft(15) >= viewport.width());
        apply(60); QCOMPARE(screenLeft(3), 0);
        apply(200); QCOMPARE(screenLeft(3), 0);
    }

    // A middle click closes the tab under it without selecting it; release
    // on another tab cancels. A rail button closes the same way, without
    // opening its panel.
    void middleClickClosesTheTabUnderThePointer()
    {
        TabAppearance appearance; appearance.showNewTabButton = false;
        Strip s(appearance, {600, 200}, 3);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        s.group->setCurrentIndex(0);
        const auto middle = [&](int from, int to) {
            QTest::mousePress(&s.window, Qt::MiddleButton, {}, s.scene(strip.tabRect(from).center()));
            QTest::mouseRelease(&s.window, Qt::MiddleButton, {}, s.scene(strip.tabRect(to).center()));
        };
        middle(2, 2);
        QCOMPARE(s.count(Action::CloseTab), 1); QCOMPARE(s.actions.last().index, 2);
        QCOMPARE(s.group->currentIndex(), 0);
        middle(1, 2);
        QCOMPARE(s.count(Action::CloseTab), 1);
        s.click(strip.tabRect(1).center());
        QCOMPARE(s.count(Action::CloseTab), 1); QCOMPARE(s.group->currentIndex(), 1);

        QQuickWindow window; window.resize(200, 200);
        auto* button = new RailButtonItem(defaultTheme(), QUuid::createUuid(), QStringLiteral("Rail"), true,
                                          defaultTheme().metrics.edgeThickness, window.contentItem());
        button->setSize(button->preferredSize());
        int closed = 0, clicked = 0;
        button->close = [&closed] { ++closed; };
        button->clicked = [&clicked] { ++clicked; };
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto center = button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
        QTest::mouseClick(&window, Qt::MiddleButton, {}, center);
        QCOMPARE(closed, 1); QCOMPARE(clicked, 0);
        QTest::mousePress(&window, Qt::MiddleButton, {}, center);
        QTest::mouseRelease(&window, Qt::MiddleButton, {}, button->mapToScene(QPointF(button->width() + 5, button->height() + 5)).toPoint());
        QCOMPARE(closed, 1);
    }

    // A right click on either half of the new-tab button opens the type menu.
    void newTabButtonsOpenTheTypeMenu()
    {
        Strip s({}, {700, 250}, 2);
        int requested = 0;
        s.group->newTabMenuRequested = [&requested](QRect) { ++requested; };
        QVERIFY(s.show());
        for (const auto* name : {"NewTabButton", "NewTabTypeButton"}) {
            auto* button = s.group->findChild<ButtonItem*>(QString::fromLatin1(name));
            QVERIFY(button && button->isVisible());
            QTest::mouseClick(&s.window, Qt::RightButton, {}, s.sceneRect(button).center());
        }
        QCOMPARE(requested, 2);
    }

    // A carried tab lands on the row under it; its gap is one row high and
    // lies on that row, and opening it does not move the decision (tab
    // strip design 6.1).
    void insertionFollowsThePointerRow()
    {
        TabAppearance appearance; appearance.multiline = true; appearance.stickyMultiline = true; appearance.showNewTabButton = false;
        Strip s(appearance, {420, 400}, 12);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const auto rows = s.rows();
        QVERIFY(rows.size() >= 3);
        int first = -1;
        for (int index = 0; index < strip.count(); ++index) if (strip.tabRect(index).top() == rows[1]) { first = index; break; }
        QVERIFY(first > 0);
        const auto target = strip.tabRect(first);
        const auto global = s.global(QPoint(target.left() + 3, target.center().y()));
        QCOMPARE(s.group->insertionIndex(global, oneTab), first);
        s.group->setInsertionPreview(first, {{QStringLiteral("Carried"), false}}, false, oneTab);
        const auto gap = strip.dropPreviewRect();
        QCOMPARE(gap.height(), strip.metrics().rowHeight);
        const auto before = strip.tabRect(first - 1), after = strip.tabRect(first);
        QVERIFY((gap.top() == before.top() && gap.left() == before.right() + 1) || (gap.top() > before.top() && gap.left() == strip.tabRect(0).left()));
        QVERIFY((after.top() == gap.top() && after.left() == gap.right() + 1) || after.top() > gap.top());
        QCOMPARE(s.group->insertionIndex(global, oneTab), first);
        s.group->setInsertionPreview(-1, {}, false, oneTab);
    }

    // Lifting the last tab of a row and carrying it across the sticky and
    // regular rows keeps the pages in place; the label follows the pointer
    // and the gap stays in the strip.
    void liftedRowsKeepTheirContentAndFollowThePointer_data()
    {
        QTest::addColumn<bool>("bottom"); QTest::addColumn<bool>("multiline");
        for (bool bottom : {false, true}) for (bool multiline : {false, true})
            QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(bottom).arg(multiline))) << bottom << multiline;
    }
    void liftedRowsKeepTheirContentAndFollowThePointer()
    {
        QFETCH(bool, bottom); QFETCH(bool, multiline);
        TabAppearance appearance; appearance.showNewTabButton = false;
        appearance.multiline = multiline; appearance.stickyTabsOnSeparateRow = true;
        appearance.centralPlacement = bottom ? TabBarPlacement::Bottom : TabBarPlacement::Top;
        Strip s(appearance, {340, 600}, 9);
        s.group->setStickyCount(4);
        s.group->setCurrentIndex(8);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const auto original = strip.tabRect(8); QVERIFY(!original.isEmpty());
        const auto content = s.group->contentRect();
        const auto start = s.global(original.center());
        const auto grab = grabOf(original, original.center());
        QVector<QPoint> points;
        for (int index : {0, 3, 5, 8}) if (!strip.tabRect(index).isEmpty()) points.append(s.global(strip.tabRect(index).center()));
        const QVector<CarriedLabel> carried{{strip.tabText(8), false}};
        s.group->setDraggedTab(s.ids[8]);
        s.group->setLiftedTab(start, grab);
        s.group->setInsertionPreview(8, carried, false, oneTab);
        QCOMPARE(s.group->contentRect(), content);
        QCOMPARE(strip.liftedRect().center().y(), original.center().y());
        QVERIFY(!s.group->insertionSticky());
        for (int repeat = 0; repeat < 2; ++repeat) for (const auto point : points) {
            s.group->setLiftedTab(point, grab);
            s.group->setInsertionPreview(s.group->insertionIndex(point, oneTab), carried, false, oneTab);
            s.group->setDragHover(point);
            QCoreApplication::processEvents();
            QCOMPARE(s.group->contentRect(), content);
            const auto lifted = strip.liftedRect();
            QVERIFY(lifted.contains(QPoint(lifted.center().x(), s.bar()->mapFromGlobal(QPointF(point)).toPoint().y())));
            const auto gap = s.group->insertionPreviewRectGlobal(); QVERIFY(!gap.isEmpty());
            QVERIFY(s.group->stripRectGlobal().contains(gap));
        }
        s.group->clearLiftedTab(); s.group->setDraggedTab({}); s.group->setInsertionPreview(-1, {}, false, oneTab);
        s.group->clearDragHover(QPoint(-100000, -100000));
        QCOMPARE(s.group->contentRect(), content);
    }

    // A long carried title at the end of wrapped rows keeps its gap in the
    // strip, one row high, without moving the pages or the decision.
    void incomingGapRemainsVisibleWithoutResizingContent_data()
    {
        QTest::addColumn<bool>("bottom");
        QTest::newRow("top") << false; QTest::newRow("bottom") << true;
    }
    // A carried tab's gap moves the tabs after it as they are painted, by
    // the width the tab will have here; the tabs themselves, the selection
    // and where the gap goes stay as they were.
    void aGapMovesOnlyThePaintedTabs()
    {
        Strip s(TabAppearance{}, {600, 200}, 3);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const auto first = strip.tabRect(0), second = strip.tabRect(1);
        const int current = strip.currentIndex();
        const CarriedLabel carried{QStringLiteral("Carried tab"), false};
        const int width = strip.carriedExtent(carried, false);
        const auto probe = s.global(QPoint(second.left() + 2, second.center().y()));
        QCOMPARE(s.group->insertionIndex(probe, oneTab), 1);
        s.group->setInsertionPreview(1, {carried}, false, oneTab);
        QCOMPARE(strip.tabRect(0), first);
        QCOMPARE(strip.tabRect(1), second.translated(width, 0));
        QCOMPARE(strip.count(), 3); QCOMPARE(strip.currentIndex(), current);
        for (int index = 0; index < s.ids.size(); ++index) QCOMPARE(strip.indexOf(s.ids[index]), index);
        QCOMPARE(s.group->insertionPreviewRectGlobal().width(), width);
        QCOMPARE(s.group->insertionIndex(probe, oneTab), 1);
        s.group->setInsertionPreview(-1, {}, false, oneTab);
        QVERIFY(s.group->insertionPreviewRectGlobal().isEmpty());
        QCOMPARE(strip.tabRect(1), second);
    }

    void incomingGapRemainsVisibleWithoutResizingContent()
    {
        QFETCH(bool, bottom);
        TabAppearance appearance; appearance.multiline = true; appearance.stickyMultiline = true; appearance.showNewTabButton = false;
        appearance.centralPlacement = bottom ? TabBarPlacement::Bottom : TabBarPlacement::Top;
        Strip s(appearance, {340, 600}, 6);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const auto content = s.group->contentRect();
        const auto last = strip.tabRect(5); QVERIFY(!last.isEmpty());
        const auto point = s.global(QPoint(int(s.bar()->width()) - 2, last.center().y()));
        const int insertion = s.group->insertionIndex(point, oneTab);
        QCOMPARE(insertion, 6);
        s.group->setInsertionPreview(insertion, {{QString(100, QLatin1Char('W')), false}}, false, oneTab);
        const auto gap = s.group->insertionPreviewRectGlobal();
        QVERIFY(!gap.isEmpty());
        QVERIFY(s.group->stripRectGlobal().contains(gap));
        QCOMPARE(gap.height(), strip.metrics().rowHeight);
        QCOMPARE(s.group->contentRect(), content);
        QCOMPARE(s.group->insertionIndex(point, oneTab), insertion);
        s.group->setInsertionPreview(-1, {}, false, oneTab);
        QCOMPARE(s.group->contentRect(), content);
    }

    // Over every combination of placement, rows, collapse policy, wheel
    // setting, sticky sizing and sticky row, a lifted tab under the wheel
    // keeps the pages in place, the selection and every lane's offset in
    // range. One group goes through the settings, as when they change;
    // building a group per combination would take most of the time.
    void dragSettingsCombinationsPreserveContentAndWheelRouting()
    {
        QQuickWindow window; window.resize(520, 600);
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        GroupItem group(defaultTheme(), window.contentItem());
        group.setSize(window.size());
        group.tabBar()->setAnimationPolicy(false);
        group.tabBar()->setSmoothScrolling(false);
        QVector<TabId> ids;
        for (int index = 0; index < 12; ++index) {
            ids.append(QUuid::createUuid());
            group.addTab(new QQuickItem, {}, QStringLiteral("MMMM tab %1").arg(index + 1), ids.last());
        }
        group.setStickyCount(4);
        const auto& strip = group.tabBar()->controller();
        const auto globalOf = [&](QPoint local) { return group.tabBar()->mapToGlobal(QPointF(local)).toPoint(); };
        int scenarios = 0;
        for (auto placement : {TabBarPlacement::Top, TabBarPlacement::Bottom, TabBarPlacement::Left, TabBarPlacement::Right})
        for (bool multiline : {false, true})
        for (int collapse : {0, 1, 2})
        for (bool wheel : {false, true})
        for (auto sizing : {StickyTabSizing::Normal, StickyTabSizing::Compact, StickyTabSizing::Shrink})
        for (bool separate : {false, true}) {
            const auto context = QStringLiteral("placement=%1 multiline=%2 collapse=%3 wheel=%4 sizing=%5 separate=%6")
                .arg(int(placement)).arg(multiline).arg(collapse).arg(wheel).arg(int(sizing)).arg(separate).toUtf8();
            TabAppearance appearance; appearance.centralPlacement = placement; appearance.multiline = multiline;
            appearance.showAllRows = collapse == 0; appearance.stickyShowAllRows = collapse == 0;
            appearance.rowExpansion = collapse == 1 ? TabRowExpansion::Push : TabRowExpansion::Overlay; appearance.wheelExpandRows = wheel;
            appearance.stickySizing = sizing; appearance.stickyTabsOnSeparateRow = separate;
            group.setAppearance(appearance);
            group.tabBar()->edit([&] { group.tabBar()->controller().setExpanded(false, false, false); });
            group.setCurrentIndex(11);
            auto label = strip.tabRect(11); QVERIFY2(!label.isEmpty(), context.constData());
            const auto content = group.contentRect();
            // Opening collapsed rows for a drag is an overlay, for both
            // collapse policies.
            group.setDragHover(globalOf(label.center()));
            label = strip.tabRect(11);
            QVERIFY2(!label.isEmpty(), context.constData());
            const auto start = globalOf(label.center());
            const auto grab = grabOf(label, label.center());
            const QVector<CarriedLabel> carried{{strip.tabText(11), false}};
            group.setDraggedTab(ids[11]); group.setLiftedTab(start, grab);
            group.setInsertionPreview(11, carried, false, oneTab);
            QVERIFY2(group.contentRect() == content, context.constData());
            for (int amount : {-120, 120}) {
                group.scrollStripAt(start, {0, amount / 3}, false);
                group.setLiftedTab(start, grab);
                group.setInsertionPreview(group.insertionIndex(start, oneTab), carried, false, oneTab);
                QVERIFY2(group.contentRect() == content, context.constData());
                QVERIFY2(strip.currentIndex() == 11 && group.count() == 12, context.constData());
                for (const auto& lane : strip.tabLayout().laneList)
                    QVERIFY2(lane.offset >= 0 && lane.offset <= lane.maximumOffset(), context.constData());
            }
            group.clearLiftedTab(); group.setDraggedTab({}); group.setInsertionPreview(-1, {}, false, oneTab);
            group.clearDragHover(QPoint(-100000, -100000));
            QVERIFY2(group.contentRect() == content, context.constData());
            ++scenarios;
        }
        QCOMPARE(scenarios, 288);
    }

    // A lifted compact sticky tile keeps its size beside a vertical strip.
    void liftedCompactVerticalTabKeepsItsTileSize_data()
    {
        QTest::addColumn<int>("placement");
        QTest::newRow("left") << int(TabBarPlacement::Left); QTest::newRow("right") << int(TabBarPlacement::Right);
    }
    void liftedCompactVerticalTabKeepsItsTileSize()
    {
        QFETCH(int, placement);
        TabAppearance appearance; appearance.centralPlacement = TabBarPlacement(placement); appearance.stickySizing = StickyTabSizing::Compact;
        Strip s(appearance, {800, 500}, 8, true);
        s.group->setStickyCount(4);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const auto original = strip.tabRect(1);
        s.group->setDraggedTab(s.ids[1]);
        s.group->setLiftedTab(s.global(original.center()), grabOf(original, original.center()));
        s.group->setInsertionPreview(1, {{strip.tabText(1), true}}, true, oneTab);
        QCOMPARE(strip.liftedRect().size(), original.size());
    }

    // The last sticky tile in a vertical strip stays sticky until the
    // pointer reaches the visible divider below the tiles.
    void lastStickyTileStaysStickyUntilTheVisibleDivider_data() { liftedCompactVerticalTabKeepsItsTileSize_data(); }
    void lastStickyTileStaysStickyUntilTheVisibleDivider()
    {
        QFETCH(int, placement);
        TabAppearance appearance; appearance.centralPlacement = TabBarPlacement(placement); appearance.stickySizing = StickyTabSizing::Compact;
        Strip s(appearance, {800, 500}, 12, true);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const auto& metrics = strip.metrics();
        const int perRow = std::max(1, (int(s.bar()->width()) - 2 * metrics.verticalInset + metrics.rowGap) / (metrics.tile.width() + metrics.rowGap));
        s.group->setStickyCount(perRow + 1);
        const auto original = strip.tabRect(perRow);
        const auto grab = grabOf(original, original.center());
        const QVector<CarriedLabel> carried{{strip.tabText(perRow), true}};
        s.group->setDraggedTab(s.ids[perRow]);
        s.group->setLiftedTab(s.global(original.center()), grab);
        s.group->setInsertionPreview(perRow, carried, true, oneTab);
        const int divider = strip.tabLayout().separator.top() + strip.tabOrigin().y();
        const auto at = [&](int y) {
            const auto global = s.global(QPoint(original.center().x(), y));
            s.group->setLiftedTab(global, grab);
            s.group->setInsertionPreview(s.group->insertionIndex(global, oneTab), carried, true, oneTab);
            return s.group->insertionSticky();
        };
        for (int y = original.center().y(); y < divider; ++y) QVERIFY2(at(y), qPrintable(QString::number(y)));
        QVERIFY(!at(divider));
    }

    // A carried window's strip takes the target's look for the section it
    // is over, and restores its own when the drag leaves.
    void floatingCarrierUsesTheTargetStyleAndRestoresItsOwn()
    {
        TabAppearance normal; normal.centralPlacement = TabBarPlacement::Top;
        Strip carrier(normal, {880, 500}, 1, true);
        TabAppearance destination; destination.centralPlacement = TabBarPlacement::Left; destination.stickySizing = StickyTabSizing::Compact;
        Strip target(destination, {800, 500}, 6, true);
        target.group->setVerticalState(160, false);
        target.group->setStickyCount(4);
        QVERIFY(carrier.show()); QVERIFY(target.show());
        carrier.group->setDragPresentation(true);
        QVERIFY(carrier.group->setDragTabStyle(*target.group, true));
        QCOMPARE(carrier.strip().placement(), TabBarPlacement::Left);
        QCOMPARE(carrier.strip().tabRect(0).size(), target.strip().tabRect(0).size());
        QVERIFY(!carrier.group->setDragTabStyle(*target.group, true));
        QVERIFY(carrier.group->setDragTabStyle(*target.group, false));
        QCOMPARE(carrier.strip().tabRect(0).size(), target.strip().tabRect(4).size());
        carrier.group->setDragPresentation(false);
        QCOMPARE(carrier.strip().placement(), normal.centralPlacement);
        QCOMPARE(carrier.strip().appearance(), normal);
        QCOMPARE(carrier.strip().stickyCount(), 0);
    }

    // A tab carried in from another window shows where the strip's own
    // lifted tab would, and moves only along the strip's axis.
    void incomingVisualMatchesTheInStripLiftAndAxis_data()
    {
        QTest::addColumn<int>("placement");
        for (const auto placement : {TabBarPlacement::Top, TabBarPlacement::Bottom, TabBarPlacement::Left, TabBarPlacement::Right})
            QTest::newRow(qPrintable(QString::number(int(placement)))) << int(placement);
    }
    void incomingVisualMatchesTheInStripLiftAndAxis()
    {
        QFETCH(int, placement);
        TabAppearance appearance; appearance.centralPlacement = TabBarPlacement(placement); appearance.showNewTabButton = false;
        Strip target(appearance, {800, 500}, 1), source(appearance, {800, 500}, 1);
        QVERIFY(target.show()); QVERIFY(source.show());
        const auto& strip = target.strip();
        const auto original = strip.tabRect(0);
        const auto point = strip.vertical() ? QPoint(original.center().x(), 130) : QPoint(220, original.center().y());
        target.group->setDraggedTab(target.ids[0]);
        target.group->setLiftedTab(target.global(point), grabOf(original, original.center()));
        target.group->setInsertionPreview(0, {{strip.tabText(0), false}}, false, oneTab);
        const auto internal = strip.liftedRect();
        target.group->clearLiftedTab();
        source.group->setDragPresentation(true);
        source.group->setDragTabStyle(*target.group, false);
        const auto bounds = source.group->carrierBounds();
        TabDragVisual visual;
        visual.size = bounds.size(); visual.anchor = source.group->carrierAnchor() - bounds.topLeft();
        visual.pieces.append(source.group->carrierPiece(-bounds.topLeft()));
        target.group->setIncomingVisual(visual, target.global(point));
        QCOMPARE(strip.incomingRect(), internal);
        if (strip.vertical()) {
            target.group->setIncomingVisual(visual, target.global(point + QPoint(35, 40)));
            QCOMPARE(strip.incomingRect().left(), internal.left());
            QCOMPARE(strip.incomingRect().top(), internal.top() + 40);
        } else {
            target.group->setIncomingVisual(visual, target.global(point + QPoint(35, 0)));
            QCOMPARE(strip.incomingRect().top(), internal.top());
            QCOMPARE(strip.incomingRect().left(), internal.left() + 35);
        }
        target.group->setIncomingVisual({}, {});
        QVERIFY(strip.incomingRect().isEmpty());
    }

    // A folder header leads its tabs (tab strip design 12): a click toggles
    // it, a vertical header's add button opens a tab in it, its context
    // menu and drag reach the group; collapsed, only the current tab of the
    // folder stays shown, and a tab dropped on it joins at its end.
    void folderHeadersToggleOpenMenusAndCarry_data()
    {
        QTest::addColumn<bool>("vertical");
        QTest::newRow("horizontal") << false; QTest::newRow("vertical") << true;
    }
    void folderHeadersToggleOpenMenusAndCarry()
    {
        QFETCH(bool, vertical);
        TabAppearance appearance; if (vertical) appearance.centralPlacement = TabBarPlacement::Left;
        Strip s(appearance, {900, 400}, 6);
        QVector<QPair<int, int>> menus;
        s.group->stripMenuRequested = [&menus](int tab, int folder, QPoint) { menus.append({tab, folder}); };
        TabStripFolder folder{QUuid::createUuid(), QStringLiteral("Work"), {}, false, 1, 3};
        s.folders({folder});
        s.group->setCurrentIndex(0);
        QVERIFY(s.show());
        const auto& strip = s.strip();
        const auto header = strip.folderHeaderRect(0); QVERIFY(!header.isEmpty());
        if (vertical) {
            QVERIFY(header.top() > strip.tabRect(0).bottom());
            QVERIFY(strip.tabRect(1).top() > header.bottom());
            QVERIFY(strip.tabRect(1).left() > header.left());
            QCOMPARE(strip.tabRect(4).left(), header.left());
        } else {
            QVERIFY(header.left() > strip.tabRect(0).right());
            QVERIFY(strip.tabRect(1).left() > header.right());
        }
        QCOMPARE(strip.folderAt(header.center()), 0); QCOMPARE(strip.tabAt(header.center()), -1);
        const QPoint grip(header.left() + 4, header.center().y());
        s.click(grip);
        QCOMPARE(s.count(Action::ToggleFolder), 1); QCOMPARE(s.actions.last().index, 0);
        QCOMPARE(s.group->currentIndex(), 0);
        if (vertical) {
            QTest::mouseMove(&s.window, s.scene(header.center()));
            const auto add = TabPainter(strip.metrics(), TabPalette::forTheme(defaultTheme())).folderAddRect(header);
            s.click(add.center());
            QCOMPARE(s.count(Action::AddTabToFolder), 1); QCOMPARE(s.count(Action::ToggleFolder), 1);
        }
        s.click(grip, Qt::RightButton);
        QCOMPARE(menus, (QVector<QPair<int, int>>{{-1, 0}}));
        const int distance = QGuiApplication::styleHints()->startDragDistance() + 2;
        QTest::mousePress(&s.window, Qt::LeftButton, {}, s.scene(grip));
        QTest::mouseMove(&s.window, s.scene(grip + QPoint(distance, distance)));
        QTest::mouseRelease(&s.window, Qt::LeftButton, {}, s.scene(grip + QPoint(distance, distance)));
        QCOMPARE(s.count(Action::DragFolder), 1); QCOMPARE(s.count(Action::ToggleFolder), 1);
        folder.collapsed = true; s.folders({folder});
        for (const int index : {1, 2, 3}) QVERIFY(strip.tabRect(index).isEmpty());
        QVERIFY(!strip.tabRect(4).isEmpty());
        s.group->setCurrentIndex(2);
        QVERIFY(!strip.tabRect(2).isEmpty());
        QVERIFY(strip.tabRect(1).isEmpty() && strip.tabRect(3).isEmpty());
        const auto decision = strip.insertionAt(strip.folderHeaderRect(0).center());
        QCOMPARE(decision.folder, 0); QCOMPARE(decision.index, 4);
    }

    // A named group shows its name before the end controls (tab strip
    // design 13); the setting hides it.
    void groupNamesEndTheStripUnlessTurnedOff()
    {
        Strip s({}, {700, 200}, 3);
        QVERIFY(s.show());
        auto* name = s.group->findChild<QQuickItem*>(QStringLiteral("TabGroupName")); QVERIFY(name);
        QVERIFY(!name->isVisible());
        s.group->setGroupName(QStringLiteral("Servers"));
        QVERIFY(name->isVisible());
        auto* list = s.group->findChild<ButtonItem*>(QStringLiteral("TabListButton")); QVERIFY(list);
        const auto nameRect = s.bar()->mapRectFromScene(QRectF(s.sceneRect(name))).toRect();
        const auto listRect = s.bar()->mapRectFromScene(QRectF(s.sceneRect(list))).toRect();
        QVERIFY(nameRect.right() < listRect.left());
        for (int index = 0; index < s.strip().count(); ++index) QVERIFY(!s.strip().tabRect(index).intersects(nameRect));
        TabAppearance appearance; appearance.showGroupNames = false; s.group->setAppearance(appearance);
        s.group->setGroupName(QStringLiteral("Servers"));
        QVERIFY(!name->isVisible());
        appearance.showGroupNames = true; s.group->setAppearance(appearance); s.group->setGroupName({});
        QVERIFY(!name->isVisible());
    }

    // Rows the wheel expanded stay expanded while tabs are added or change,
    // until the wheel collapses them (tab strip design 3.4); pages keep
    // their identity throughout.
    void expandedRowsSurviveChangesUntilCollapsed()
    {
        TabAppearance appearance;
        appearance.multiline = appearance.stickyMultiline = true; appearance.showAllRows = appearance.stickyShowAllRows = false;
        appearance.rowExpansion = TabRowExpansion::Push; appearance.wheelExpandRows = true; appearance.showNewTabButton = false;
        Managed m({480, 340}, &appearance);
        QVector<TabId> ids;
        for (int index = 0; index < 9; ++index) ids << m.add(index);
        const auto group = m.manager.model().groupForTab(ids.first());
        QVERIFY(m.show());
        const auto item = [&] { return m.dock->group(group); };
        QTRY_VERIFY(item() && item()->count() == 9);
        const auto strip = [&]() -> const TabStripController& { return item()->tabBar()->controller(); };
        const auto wheel = [&](int delta) {
            int shown = 0;
            while (strip().tabRect(shown).isEmpty()) ++shown;
            const QPointF point(m.scene(item(), strip().tabRect(shown).center()));
            QWheelEvent event(point, m.view()->mapToGlobal(point), {}, QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(m.view(), &event);
        };
        QVector<PaneId> panes; QVector<QPointer<QQuickItem>> pages;
        for (const auto tab : ids) { panes << m.manager.model().tab(tab)->activePane; pages << m.workspace.content(panes.last()); }
        const auto pagesKept = [&] {
            for (int index = 0; index < ids.size(); ++index) {
                if (m.manager.model().tab(ids[index])->activePane != panes[index]) return false;
                if (pages[index].isNull() != !m.workspace.content(panes[index])) return false;
                if (pages[index] && m.workspace.content(panes[index]) != pages[index]) return false;
            }
            return true;
        };
        QTRY_VERIFY(strip().hiddenTabs() > 0);
        wheel(-120);
        QTRY_VERIFY(strip().expanded());
        QVERIFY(!m.add(9, group).isNull());
        QTRY_COMPARE(item()->count(), 10);
        QVERIFY(strip().expanded()); QCOMPARE(strip().hiddenTabs(), 0);
        QVERIFY(m.manager.setTabIconVisible(ids.first(), false));
        QCoreApplication::processEvents();
        QVERIFY(strip().expanded());
        QVERIFY(pagesKept());
        // Scrolled expanded rows first return to their end; after a pause
        // the next wheel step collapses them.
        wheel(120);
        QTRY_COMPARE(strip().rowScrollOffset(), 0);
        if (strip().expanded()) { QTest::qWait(300); wheel(120); }
        QTRY_VERIFY(!strip().expanded());
        QVERIFY(!m.add(10, group).isNull());
        QTRY_COMPARE(item()->count(), 11);
        QVERIFY(!strip().expanded()); QVERIFY(strip().hiddenTabs() > 0);
        QVERIFY(pagesKept());
        QVERIFY(m.manager.model().validate());
    }

    // A middle click closes the strip tab or the rail button under it, and
    // nothing else.
    void middleClickClosesManagedStripAndRailTabs()
    {
        Managed m({900, 360});
        QVector<TabId> ids;
        for (int index = 0; index < 3; ++index) ids << m.add(index);
        QVERIFY(m.manager.moveTabToEdge(ids[2], Edge::Left));
        const auto group = m.manager.model().groupForTab(ids[0]);
        QVERIFY(m.show());
        QTRY_VERIFY(m.dock->group(group) && m.dock->group(group)->count() == 2);
        QTRY_VERIFY(m.dock->rail(Edge::Left) && m.dock->rail(Edge::Left)->buttons().size() == 1);
        const auto& strip = m.dock->group(group)->tabBar()->controller();
        QTest::mouseClick(m.view(), Qt::MiddleButton, {}, m.scene(m.dock->group(group), strip.tabRect(strip.indexOf(ids[1])).center()));
        QTRY_VERIFY(!m.manager.model().tab(ids[1]));
        QVERIFY(m.manager.model().tab(ids[0])); QVERIFY(m.manager.model().tab(ids[2]));
        auto* button = m.dock->rail(Edge::Left)->buttons().first();
        QCOMPARE(button->tab(), ids[2]);
        QTest::mouseClick(m.view(), Qt::MiddleButton, {},
                          button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
        QTRY_VERIFY(!m.manager.model().tab(ids[2]));
        QVERIFY(m.manager.model().tab(ids[0]));
    }

    // The lifted label is drawn in the window's foreground layer, above the
    // strip's own controls, and the pointer reaches the controls through it.
    void liftedLabelPaintsAboveCreationControls()
    {
        Managed m({800, 400});
        QVector<TabId> ids;
        for (int index = 0; index < 3; ++index) ids << m.add(index);
        const auto group = m.manager.model().groupForTab(ids[0]);
        QVERIFY(m.show());
        QTRY_VERIFY(m.dock->group(group) && m.dock->group(group)->count() == 3);
        auto* item = m.dock->group(group);
        auto* create = item->findChild<ButtonItem*>(QStringLiteral("NewTabButton"));
        QVERIFY(create && create->isVisible());
        const auto& strip = item->tabBar()->controller();
        const auto label = strip.tabRect(0);
        // The carried tab leaves the strip and the button moves up after
        // the rest; the label is lifted over it there.
        item->setDraggedTab(ids[0]);
        const auto point = create->mapToScene(QPointF(create->width() / 2, create->height() / 2)).toPoint();
        item->setLiftedTab(m.view()->mapToGlobal(point), grabOf(label, label.center()));
        const auto lifted = item->tabBar()->mapRectToScene(QRectF(strip.liftedRect())).toRect();
        QVERIFY(lifted.contains(point));
        // The bar's foreground lives in the window's layer, not under the bar.
        auto* layer = m.dock->foregroundLayer();
        TabForegroundItem* foreground = nullptr;
        for (auto* child : layer->childItems())
            if (auto* candidate = dynamic_cast<TabForegroundItem*>(child); candidate && candidate->parent() == item->tabBar()) foreground = candidate;
        QVERIFY(foreground && foreground->isVisible());
        auto* branch = static_cast<QQuickItem*>(item);
        while (branch->parentItem() != m.dock) branch = branch->parentItem();
        const auto children = m.dock->childItems();
        QVERIFY(layer->z() > branch->z() || (layer->z() == branch->z() && children.indexOf(layer) > children.indexOf(branch)));
        int clicked = 0;
        connect(create, &ButtonItem::clicked, this, [&clicked] { ++clicked; });
        QTest::mouseClick(m.view(), Qt::LeftButton, {}, point);
        QCOMPARE(clicked, 1);
        item->clearLiftedTab(); item->setDraggedTab({});
        QVERIFY(strip.liftedRect().isEmpty());
    }
};

QTEST_MAIN(QuickTabStripTest)
#include "quick_tab_strip_test.moc"
