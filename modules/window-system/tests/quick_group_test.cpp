// SPDX-License-Identifier: MIT
// Phase 10.3, Quick tab group: the strip beside its card in every placement,
// one shown page, pages created on first show and handed back on removal,
// and a vertical column resized, folded and peeked. Placement rules
// themselves are covered with the shared controller.
#include "quick/group_item.hpp"
#include "quick/path_item.hpp"
#include "quick/tab_bar_item.hpp"

#include <QCoreApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QQuickWindow>
#include <QTest>
#include <optional>
#include <utility>

using namespace window_system;
using namespace window_system::quick;

class QuickGroupTest final : public QObject {
    Q_OBJECT
private slots:
    // A pinned group takes the pinned placement, independent of the central
    // one, which is set opposite to it here.
    void stripJoinsTheCardInEveryPlacement_data()
    {
        QTest::addColumn<int>("placement"); QTest::addColumn<bool>("pinned");
        for (const bool pinned : {false, true})
            for (const auto placement : {TabBarPlacement::Top, TabBarPlacement::Bottom, TabBarPlacement::Left, TabBarPlacement::Right})
                QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(pinned ? "pinned" : "central").arg(int(placement)))) << int(placement) << pinned;
    }

    void stripJoinsTheCardInEveryPlacement()
    {
        QFETCH(int, placement); QFETCH(bool, pinned);
        QQuickWindow window; window.resize(640, 320);
        auto* group = new GroupItem(defaultTheme(), window.contentItem());
        group->setSize(window.size());
        for (const auto title : {"First", "Second", "Third"}) group->addTab(new QQuickItem, {}, title, QUuid::createUuid());
        const auto opposite = [](TabBarPlacement side) {
            switch (side) {
            case TabBarPlacement::Top: return TabBarPlacement::Bottom;
            case TabBarPlacement::Bottom: return TabBarPlacement::Top;
            case TabBarPlacement::Left: return TabBarPlacement::Right;
            case TabBarPlacement::Right: return TabBarPlacement::Left;
            }
            return side;
        };
        TabAppearance appearance;
        appearance.centralPlacement = pinned ? opposite(TabBarPlacement(placement)) : TabBarPlacement(placement);
        appearance.pinnedPlacement = pinned ? TabBarPlacement(placement) : opposite(TabBarPlacement(placement));
        group->setAppearance(appearance, pinned);
        QCOMPARE(group->tabBar()->controller().placement(), TabBarPlacement(placement));
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto strip = group->stripRect(), content = group->contentRect();
        QVERIFY(!strip.isEmpty()); QVERIFY(!content.isEmpty());
        QVERIFY(!strip.intersects(content));
        // The strip lies on its side of the card and spans along it.
        switch (TabBarPlacement(placement)) {
        case TabBarPlacement::Top: QVERIFY(strip.bottom() < content.top()); break;
        case TabBarPlacement::Bottom: QVERIFY(strip.top() > content.bottom()); break;
        case TabBarPlacement::Left: QVERIFY(strip.right() < content.left()); break;
        case TabBarPlacement::Right: QVERIFY(strip.left() > content.right()); break;
        }
    }

    void opaquePagesKeepTheCardsRoundedCorners_data()
    {
        QTest::addColumn<int>("placement"); QTest::addColumn<int>("current");
        for (const auto placement : {TabBarPlacement::Top, TabBarPlacement::Bottom, TabBarPlacement::Left, TabBarPlacement::Right})
            for (const int current : {0, 1})
                QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(int(placement)).arg(current))) << int(placement) << current;
    }

    void opaquePagesKeepTheCardsRoundedCorners()
    {
        QFETCH(int, placement); QFETCH(int, current);
        QQuickWindow window; window.resize(420, 260);
        window.setColor(defaultTheme().headerBackground);
        auto* group = new GroupItem(defaultTheme(), window.contentItem());
        group->setSize(window.size());
        QVector<PathItem*> covers;
        for (const auto title : {"First", "Second"}) {
            auto* page = new QQuickItem;
            auto* cover = new PathItem(page);
            QPainterPath whole; whole.addRect(0, 0, 1000, 1000);
            cover->setPath(whole); covers.append(cover);
            group->addTab(page, {}, title, QUuid::createUuid());
        }
        TabAppearance appearance; appearance.centralPlacement = TabBarPlacement(placement);
        group->setAppearance(appearance); group->setCurrentIndex(current);
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto paint = [&](const QColor& color) {
            for (auto* cover : covers) cover->setFill(color);
            return window.grabWindow().convertToFormat(QImage::Format_RGB32);
        };
        // Until the group's own transitions have settled.
        QImage plain;
        QTRY_VERIFY([&] { const auto last = std::exchange(plain, paint(Qt::transparent)); return last == plain; }());
        QCOMPARE(paint(defaultTheme().surface), plain);
        const auto opaque = paint(Qt::red);
        const qreal ratio = window.effectiveDevicePixelRatio();
        const QRectF content(group->contentRect());
        int rounded = 0;
        for (const auto& corner : {content.topLeft(), content.topRight(), content.bottomLeft(), content.bottomRight()}) {
            const QPointF inside = corner + QPointF(corner.x() == content.left() ? 0.5 : -0.5, corner.y() == content.top() ? 0.5 : -0.5);
            const auto pixel = [&](const QImage& image) { return image.pixel(int(inside.x() * ratio), int(inside.y() * ratio)); };
            if (pixel(opaque) == pixel(plain)) ++rounded;
        }
        // The first tab may be flush with the card and then fills one corner.
        QVERIFY2(rounded >= 3, qPrintable(QString::number(rounded)));
    }

    // Every shown tab's tip is its own title, and over a tab's action the tip
    // names the action. A compact sticky tile has no action and keeps its
    // title tip. Quick's hover shows exactly this text (quick-popup-menu's
    // hoverTipsFollowThePointer covers the real hover).
    void tabTipsNameTheTabOrItsAction_data()
    {
        QTest::addColumn<int>("rows"); QTest::addColumn<int>("sizing");
        for (int rows = 0; rows < 4; ++rows)
            for (const auto sizing : {StickyTabSizing::Normal, StickyTabSizing::Compact, StickyTabSizing::Shrink})
                QTest::newRow(qPrintable(QString("rows-%1-size-%2").arg(rows).arg(int(sizing)))) << rows << int(sizing);
    }

    void tabTipsNameTheTabOrItsAction()
    {
        QFETCH(int, rows); QFETCH(int, sizing);
        QQuickWindow window; window.resize(rows >= 2 ? 320 : 600, 250);
        auto* group = new GroupItem(defaultTheme(), window.contentItem());
        group->setSize(window.size());
        TabAppearance appearance; appearance.showIcons = false; appearance.showNewTabButton = false;
        appearance.stickySizing = StickyTabSizing(sizing);
        appearance.stickyTabsOnSeparateRow = rows == 1 || rows == 3;
        appearance.multiline = appearance.stickyMultiline = rows >= 2; appearance.wheelExpandRows = rows == 3;
        group->setAppearance(appearance);
        for (int index = 0; index < 8; ++index)
            group->addTab(new QQuickItem, {}, QStringLiteral("Tab title %1").arg(index), QUuid::createUuid());
        group->setStickyCount(2); group->setCurrentIndex(2);
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto& strip = group->tabBar()->controller();
        QTRY_VERIFY(!strip.tabRect(2).isEmpty());
        int shown = 0;
        for (int index = 0; index < strip.count(); ++index) {
            const auto rect = strip.tabRect(index);
            if (rect.isEmpty()) continue;
            ++shown;
            QCOMPARE(strip.toolTipAt({rect.left() + 4, rect.center().y()}).text, strip.tabToolTip(index));
        }
        QVERIFY(shown >= 4);
        for (const int index : {0, 2}) {
            const auto action = strip.actionRect(index);
            const bool compact = index == 0 && StickyTabSizing(sizing) == StickyTabSizing::Compact;
            QCOMPARE(action.isEmpty(), compact);
            const auto point = compact ? QPoint(strip.tabRect(0).right() - 4, strip.tabRect(0).center().y()) : action.center();
            QCOMPARE(strip.toolTipAt(point).text, compact ? strip.tabToolTip(0)
                : QCoreApplication::translate("WindowSystem", index == 0 ? "Unstick tab" : "Close tab"));
        }
        QCOMPARE(group->currentIndex(), 2);
    }

    void onlyTheCurrentPageIsShownAndPagesAreCreatedWhenShown()
    {
        QQuickWindow window; window.resize(480, 300);
        auto* group = new GroupItem(defaultTheme(), window.contentItem());
        group->setSize(window.size());
        const auto first = QUuid::createUuid(), second = QUuid::createUuid();
        QPointer<QQuickItem> firstPage = new QQuickItem;
        int created = 0; QPointer<QQuickItem> secondPage;
        group->pageRequested = [&](TabId tab) {
            ++created; if (tab == second) secondPage = new QQuickItem; return secondPage.data();
        };
        group->addTab(firstPage, {}, QStringLiteral("First"), first);
        group->addTab(nullptr, {}, QStringLiteral("Second"), second);
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCOMPARE(group->currentIndex(), 0);
        QVERIFY(firstPage->isVisible()); QCOMPARE(created, 0);
        QCOMPARE(firstPage->size(), QSizeF(group->contentRect().size()));
        group->setCurrentIndex(1);
        QCOMPARE(created, 1); QVERIFY(secondPage); QVERIFY(secondPage->isVisible()); QVERIFY(!firstPage->isVisible());
        group->setCurrentIndex(0); group->setCurrentIndex(1);
        QCOMPARE(created, 1);
    }

    void aLazyPageIsCreatedWhenItsTabIsAlreadyCurrent()
    {
        // The workspace re-adds a group's tabs with lazy pages; the current
        // one must show without a switch.
        QQuickWindow window;
        auto* group = new GroupItem(defaultTheme(), window.contentItem());
        group->setSize({400, 240});
        QPointer<QQuickItem> page = new QQuickItem;
        group->pageRequested = [&](TabId) { return page.data(); };
        group->addTab(nullptr, {}, QStringLiteral("Only"), QUuid::createUuid());
        QCOMPARE(group->currentIndex(), 0);
        QVERIFY(page->parentItem()); QVERIFY(page->isVisible());
        delete group;
        delete page.data();
    }

    void removedPagesAreHandedBackAlive()
    {
        QQuickWindow window;
        auto* group = new GroupItem(defaultTheme(), window.contentItem());
        group->setSize({400, 240});
        const auto tab = QUuid::createUuid();
        QPointer<QQuickItem> page = new QQuickItem;
        group->addTab(page, {}, QStringLiteral("Only"), tab);
        QCOMPARE(group->takePage(tab), page.data());
        QCOMPARE(group->count(), 0); QVERIFY(page); QVERIFY(!page->parentItem());
        group->addTab(page, {}, QStringLiteral("Again"), tab);
        delete group;
        QVERIFY(page); QVERIFY(!page->parentItem());
        delete page.data();
    }

    void verticalStripResizesFoldsAndPeeksOverItsPanel()
    {
        // Tab strip design 11: the column's inner edge resizes it and a
        // double click restores the default. Folded to icons, the column
        // peeks at full width over the pages while the pointer is over its
        // panel, the footer included, and not while it is over the pages.
        QQuickWindow window; window.resize(900, 400);
        auto* group = new GroupItem(defaultTheme(), window.contentItem());
        group->setSize(window.size());
        for (int index = 0; index < 6; ++index) group->addTab(new QQuickItem, {}, QStringLiteral("Tab %1").arg(index), QUuid::createUuid());
        TabAppearance appearance; appearance.centralPlacement = TabBarPlacement::Left;
        group->setAppearance(appearance);
        int width = -1; std::optional<bool> icons;
        group->verticalStateChanged = [&](int value, bool iconMode) { width = value; icons = iconMode; };
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* bar = group->tabBar();
        const auto& strip = bar->controller();
        const int expanded = int(bar->width());
        // Tabs are rows across the column.
        for (int index = 0; index < 6; ++index) QCOMPARE(strip.tabRect(index).width(), expanded - 2 * strip.metrics().verticalInset);

        auto* handle = group->findChild<QQuickItem*>(QStringLiteral("TabStripResizeHandle"));
        QVERIFY(handle && handle->isVisible());
        const auto edge = handle->mapToScene(QPointF(handle->width() / 2, handle->height() / 2)).toPoint();
        QTest::mousePress(&window, Qt::LeftButton, {}, edge);
        QTest::mouseMove(&window, edge + QPoint(40, 0));
        QTest::mouseRelease(&window, Qt::LeftButton, {}, edge + QPoint(40, 0));
        QCOMPARE(width, defaultVerticalTabWidth + 40);
        QTRY_COMPARE(int(bar->width()), expanded + 40);
        const auto local = QPointF(handle->width() / 2, handle->height() / 2);
        QMouseEvent twice(QEvent::MouseButtonDblClick, local, handle->mapToScene(local), handle->mapToGlobal(local),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(handle, &twice);
        QCOMPARE(width, 0);
        QTRY_COMPARE(int(bar->width()), expanded);

        // A named group's name titles the column (tab strip design 13).
        group->setGroupName(QStringLiteral("Servers"));
        auto* title = group->findChild<QQuickItem*>(QStringLiteral("TabGroupTitle"));
        QVERIFY(title && title->isVisible());
        QVERIFY(title->y() + title->height() <= bar->y());

        auto* fold = group->findChild<QQuickItem*>(QStringLiteral("TabStripIconModeButton"));
        QVERIFY(fold && fold->isVisible());
        QTest::mouseClick(&window, Qt::LeftButton, {}, fold->mapToScene(QPointF(fold->width() / 2, fold->height() / 2)).toPoint());
        QCOMPARE(icons, std::optional<bool>(true));
        QVERIFY(strip.iconMode());
        // The title fades with the column's width.
        QTRY_COMPARE(int(bar->width()), strip.metrics().verticalIconWidth);
        QTRY_VERIFY(!title->isVisible());
        const auto content = group->contentRect();
        const auto pages = content.center();
        const auto panel = [&] { return window.mapFromGlobal(group->stripPanelRectGlobal().center()); };

        QTest::mouseMove(&window, pages);
        QTest::qWait(300);
        QVERIFY(!strip.peeking());
        QTest::mouseMove(&window, panel());
        QTRY_VERIFY(strip.peeking());
        QTRY_VERIFY(bar->width() > strip.metrics().verticalIconWidth);
        QCOMPARE(group->contentRect(), content);
        auto* create = group->findChild<QQuickItem*>(QStringLiteral("NewTabButton"));
        QVERIFY(create && create->isVisible());
        QTest::mouseMove(&window, create->mapToScene(QPointF(create->width() / 2, create->height() / 2)).toPoint());
        QTest::qWait(300);
        QVERIFY(strip.peeking());
        QTest::mouseMove(&window, pages);
        QTRY_VERIFY(!strip.peeking());
        QTRY_COMPARE(int(bar->width()), strip.metrics().verticalIconWidth);

        // Leaving the window from the strip ends the peek too.
        QTest::mouseMove(&window, panel());
        QTRY_VERIFY(strip.peeking());
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(&window, &leave);
        QTRY_VERIFY(!strip.peeking());
    }
};

QTEST_MAIN(QuickGroupTest)
#include "quick_group_test.moc"
