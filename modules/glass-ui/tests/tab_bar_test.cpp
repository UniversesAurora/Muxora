// SPDX-License-Identifier: MIT
#include "items/tab_flow.hpp"
#include "motion/animation_pace.hpp"

#include <glass_ui/glass_ui.hpp>

#include <QAnimationDriver>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickView>
#include <QTest>
#include <QtQuickTest>

#include <algorithm>
#include <memory>

using namespace glass_ui;

// The time of the animations goes on only as a test says.
class Clock : public QAnimationDriver {
public:
    Clock()
    {
        paceAnimationsByTimer(true);
        install();
    }
    ~Clock() override
    {
        uninstall();
        paceAnimationsByTimer(false);
    }
    qint64 elapsed() const override { return now_; }
    void pass(int milliseconds) { now_ += milliseconds; }
    void frame()
    {
        pass(16);
        advance();
    }

private:
    qint64 now_ = 0;
};

// A TabBar over a model that follows what it asks for.
class TabBarTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { registerModule(); }
    void init();
    void cleanup();

    void clickChoosesATabAndNothingSlides();
    void keysSlideToTheTabTheyChoose();
    void newTabLeavesNoRoomFree();
    void linesComeAlongWithTheEdgeOfTheBar_data();
    void linesComeAlongWithTheEdgeOfTheBar();
    void everythingFollowsTheWidthOfTheBarAtOnce();
    void draggedTabGoesWhereItIsDropped_data();
    void draggedTabGoesWhereItIsDropped();
    void closingAnotherTabWhileDraggingKeepsValidState();
    void tabPressedToASliverTakesNoClick();
    void draggedTabJoinsAFolderBetweenItsTabs_data();
    void draggedTabJoinsAFolderBetweenItsTabs();
    void draggedFolderTakesItsTabsAlong_data();
    void draggedFolderTakesItsTabsAlong();
    void narrowFolderDoesNotJumpToAndFroOverAWideTab_data();
    void narrowFolderDoesNotJumpToAndFroOverAWideTab();
    void headAtTheTopOfAColumnTakesTheClick();
    void narrowestColumnHoldsItsTabs();
    void tabFromElsewhereIsUnderThePointer();
    void tabsStayWhereTheyAreAsOneIsCarriedOverThem();
    void tabPulledOutIsAskedForOnce();
    void arrowKeysGoThroughTheTabs();
    void tabDraggedAwayLeavesTheBar();
    void escapeEndsADragWithoutAnyChange();
    void windowDeactivationCancelsLocalTabDrag();
    void rightClickAsksOnceForTheMenuOfWhatIsThere();
    void wheelGoesAlongTheTabsEitherWay_data();
    void wheelGoesAlongTheTabsEitherWay();
    void wheelPassesToOuterAtTabBarEdgeAndHandlesAxisSwitch();
    void narrowFolderTitleWidthNeverGoesNegativeAndShowsToolTip();
    void stationaryHeldTabStopsFrameTicksAndResumesAtEdge();
    void closeButtonOnlyCloses();
    void closedTabIsNotThereForThePointer();
    void closedTabMayFadeOutWhileTheOthersAreArranged();
    void foldedSheetStaysOutWhileItsWidthIsChanged();
    void sheetFoldsWhenItsEdgeIsMovedFarIn();
    void sheetSafetyZoneHoldsMinimumWidthAndFoldsPastThreshold_data();
    void sheetSafetyZoneHoldsMinimumWidthAndFoldsPastThreshold();
    void foldedSheetUnfoldsWhenDraggedOutward_data();
    void foldedSheetUnfoldsWhenDraggedOutward();
    void whatIsUnderASheetGetsNothingOfThePointer();
    void clickOnASymbolChoosesTheTabAsTheSheetUnfolds_data();
    void clickOnASymbolChoosesTheTabAsTheSheetUnfolds();
    void foldedTabIsKnownByItsSymbolAlsoInAPlainBar();
    void nameIsChangedInItsPlace_data();
    void nameIsChangedInItsPlace();

private:
    void add(int count);
    TabItem* tab(int id) const { return tab(id, flow_); }
    static TabItem* tab(int id, const TabFlow* flow);
    QRectF rectOf(const QQuickItem* item) const { return item->mapRectToItem(bar_, QRectF(0, 0, item->width(), item->height())); }
    QPoint middleOf(int id) const { return tab(id)->mapToScene({tab(id)->width() / 2, tab(id)->height() / 2}).toPoint(); }
    QRectF trough() const { return flow_->openTrough(); }
    QRectF pill() const { return rectOf(flow_->pill()); }
    int current() const { return bar_->property("current").toInt(); }
    // The tabs of the model, a point after the pinned ones.
    QString order() const;
    void waitUntilStill();
    void press(QPoint at) { QTest::mousePress(view_.get(), Qt::LeftButton, {}, at); }
    void move(QPoint at) { QTest::mouseMove(view_.get(), at); }
    void release(QPoint at) { QTest::mouseRelease(view_.get(), Qt::LeftButton, {}, at); }
    void click(QPoint at) { QTest::mouseClick(view_.get(), Qt::LeftButton, {}, at); }
    void take(int id)
    {
        const QPoint at = middleOf(id);
        press(at);
        move(at + QPoint(6, 0));
        move(at + QPoint(12, 0));
    }

    std::unique_ptr<QQmlEngine> engine_;
    std::unique_ptr<QQuickView> view_;
    QQuickItem* bar_ = nullptr;
    TabFlow* flow_ = nullptr;
};

void TabBarTest::init()
{
    engine_ = std::make_unique<QQmlEngine>();
    // The test environment asks for less motion, which is part of what is tested here.
    engine_->singletonInstance<QObject*>("GlassUi", "GlassTheme")->setProperty("reduceMotion", false);
    view_ = std::make_unique<QQuickView>(engine_.get(), nullptr);
    view_->resize(800, 400);
    QQmlComponent component(engine_.get());
    component.setData(R"(
        import QtQuick
        import GlassUi
        Item {
            id: page
            property int next: 1
            property bool putsBack: false
            property string asked
            function row(tab, pinned, folder, head) {
                return { tabId: tab, pinned: pinned, folder: folder, head: head, tint: "#208020", title: "Tab " + tab, symbol: "terminal",
                         count: 1, folded: false }
            }
            function add(pinned) {
                tabs.append(row(next, pinned, 0, false))
                return next++
            }
            function addFolder(count) {
                const head = next
                for (let i = 0; i <= count; ++i) tabs.append(row(next++, false, head, i === 0))
            }
            function addAt(index) { tabs.insert(index, row(next, false, 0, false)); return next++ }
            function remove(tab) { tabs.remove(indexOf(tab)) }
            function indexOf(tab) {
                for (let i = 0; i < tabs.count; ++i) if (tabs.get(i).tabId === tab) return i
            }
            function order() {
                let text = ""
                for (let i = 0; i < tabs.count; ++i) {
                    if (i > 0 && !tabs.get(i).pinned && tabs.get(i - 1).pinned) text += "."
                    text += tabs.get(i).tabId
                }
                return text
            }
            function foldersOf() {
                let text = ""
                for (let i = 0; i < tabs.count; ++i) text += tabs.get(i).folder
                return text
            }
            ListModel { id: tabs; dynamicRoles: false }
            Component.onCompleted: {
                for (const pinned of [true, true, false, false, false]) add(pinned)
                bar.model = tabs
            }
            TabBar {
                id: bar
                objectName: "bar"
                width: 700
                current: 3
                // As in a program that decides about it first.
                onChosen: tab => { page.asked += "choose "; Qt.callLater(() => current = tab) }
                onCloseWanted: tab => { page.asked += "close "; tabs.remove(page.indexOf(tab)) }
                onMiddleClicked: tab => closeWanted(tab)
                onDeletePressed: tab => closeWanted(tab)
                onMenuWanted: tab => page.asked += "menu " + tab + " "
                onFolderClicked: tab => page.asked += "fold " + tab
                onDropped: (tab, before, pinned, folder) => {
                    const from = page.indexOf(tab)
                    tabs.setProperty(from, "pinned", pinned)
                    tabs.setProperty(from, "folder", folder)
                    let count = 1
                    if (tabs.get(from).head) while (from + count < tabs.count && tabs.get(from + count).folder === tab) ++count
                    const to = before === 0 ? tabs.count : page.indexOf(before)
                    tabs.move(from, to > from ? to - count : to, count)
                }
                onDetached: tab => { page.asked += "detach " + tab; if (!page.putsBack) tabs.remove(page.indexOf(tab)) }
            }
        })", QUrl());
    auto* page = qobject_cast<QQuickItem*>(component.create());
    QVERIFY2(page, qPrintable(component.errorString()));
    page->setSize(view_->size());
    view_->setContent(QUrl(), nullptr, page);
    view_->show();
    view_->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(view_.get()));
    bar_ = page->findChild<QQuickItem*>("bar");
    flow_ = bar_->findChild<TabFlow*>();
    QVERIFY(flow_);
    waitUntilStill();
}

void TabBarTest::cleanup()
{
    view_.reset();
    engine_.reset();
}

void TabBarTest::add(int count)
{
    for (int i = 0; i < count; ++i)
        QMetaObject::invokeMethod(view_->rootObject(), "add", QVariant(false));
}

TabItem* TabBarTest::tab(int id, const TabFlow* flow)
{
    TabItem* found = nullptr;
    const auto look = [&](const auto& self, const QQuickItem* parent) -> void {
        for (QQuickItem* child : parent->childItems()) {
            auto* item = qobject_cast<TabItem*>(child);
            if (item && item->tabId() == id)
                found = item;
            self(self, child);
        }
    };
    look(look, flow);
    return found;
}

QString TabBarTest::order() const
{
    QVariant order;
    QMetaObject::invokeMethod(view_->rootObject(), "order", Q_RETURN_ARG(QVariant, order));
    return order.toString();
}

// Everything has the size that it was laid out for, and the pill is there.
void TabBarTest::waitUntilStill()
{
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    QTRY_VERIFY(std::abs(flow_->implicitHeight() - flow_->openTrough().bottom()) < 0.01
                && std::abs(tab(3)->width() - tab(3)->restWidth()) < 0.01);
}

void TabBarTest::clickChoosesATabAndNothingSlides()
{
    bool slid = false;
    connect(flow_, &TabFlow::moved, this, [&] { slid = slid || (current() == 5 && pill() != rectOf(tab(5))); });
    click(middleOf(5));
    QTRY_COMPARE(current(), 5);
    QTRY_COMPARE(pill(), rectOf(tab(5)));
    QVERIFY(!slid);
}

void TabBarTest::keysSlideToTheTabTheyChoose()
{
    bool between = false;
    connect(flow_, &TabFlow::moved, this, [&] { between = between || (pill().left() > rectOf(tab(3)).right() && pill().right() < rectOf(tab(5)).left()) || (pill().left() > rectOf(tab(3)).left() + 1 && pill().left() < rectOf(tab(5)).left() - 1); });
    bar_->setProperty("current", 5);
    QTRY_VERIFY(between);
    QTRY_COMPARE(pill(), rectOf(tab(5)));
}

void TabBarTest::newTabLeavesNoRoomFree()
{
    double widest = 0;
    connect(flow_, &TabFlow::moved, this, [&] {
        if (const TabItem* last = tab(6); last && last->isVisible())
            widest = std::max(widest, trough().right() - rectOf(last).right());
    });
    add(1);
    QTRY_VERIFY(tab(6) && tab(6)->opacity() == 1);
    QVERIFY(widest < 4);
}

void TabBarTest::linesComeAlongWithTheEdgeOfTheBar_data()
{
    QTest::addColumn<bool>("more");
    QTest::newRow("a line is added") << true;
    QTest::newRow("another arrangement") << false;
}

void TabBarTest::linesComeAlongWithTheEdgeOfTheBar()
{
    QFETCH(const bool, more);
    if (more) {
        flow_->setArrangement(TabFlow::Rows);
        waitUntilStill();
    }
    const double before = flow_->implicitHeight();
    double outside = 0;
    double apart = 0;
    connect(flow_, &TabFlow::moved, this, [&] {
        apart = std::max(apart, std::abs(flow_->implicitHeight() - trough().bottom()));
        for (int id = 1; id < 20; ++id)
            if (const TabItem* item = tab(id); item && item->isVisible() && item->opacity() > 0.05)
                outside = std::max(outside, rectOf(item).bottom() - trough().bottom());
    });
    add(6);
    flow_->setArrangement(TabFlow::Rows);
    QTRY_VERIFY(flow_->implicitHeight() > before + 20);
    waitUntilStill();
    QVERIFY2(outside <= 0, qPrintable(QString::number(outside)));
    QVERIFY2(apart < 1, qPrintable(QString::number(apart)));
}

void TabBarTest::everythingFollowsTheWidthOfTheBarAtOnce()
{
    flow_->setArrangement(TabFlow::Rows);
    waitUntilStill();
    // Past where one tab less fits into a line.
    for (const double width : {680.0, 600.0, 420.0, 640.0}) {
        bar_->setWidth(width);
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QCOMPARE(trough().width(), width);
        QCOMPARE(pill(), rectOf(tab(3)));
    }
}

void TabBarTest::draggedTabGoesWhereItIsDropped_data()
{
    QTest::addColumn<int>("dragged");
    QTest::addColumn<int>("over");
    QTest::addColumn<QString>("order");
    QTest::newRow("to the right") << 3 << 4 << "12.435";
    QTest::newRow("to the end") << 3 << 5 << "12.453";
    QTest::newRow("to the left") << 5 << 3 << "12.534";
    QTest::newRow("to the pinned ones") << 4 << 1 << "412.35";
    QTest::newRow("away from the pinned ones") << 1 << 3 << "2.1345";
}

void TabBarTest::draggedTabGoesWhereItIsDropped()
{
    QFETCH(const int, dragged);
    QFETCH(const int, over);
    QFETCH(const QString, order);
    const QPoint to = middleOf(over);
    take(dragged);
    move(to - QPoint(1, 0));
    move(to);
    release(to);
    QTRY_COMPARE(this->order(), order);
}

void TabBarTest::closingAnotherTabWhileDraggingKeepsValidState()
{
    flow_->setLeastWidth(40);
    QMetaObject::invokeMethod(view_->rootObject(), "addFolder", QVariant(2));
    waitUntilStill();

    // Drag the very last tab (8) while an earlier tab (3) closes asynchronously.
    take(8);
    QVERIFY(flow_->dragging());
    QVERIFY(tab(8)->inFolder());

    QMetaObject::invokeMethod(view_->rootObject(), "remove", QVariant(3));
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    QVERIFY(flow_->dragging());
    QVERIFY(tab(8)->inFolder());
    QVERIFY(tab(8)->folderEnds());

    release(middleOf(8));
    QTRY_VERIFY(!flow_->dragging());
    QCOMPARE(order(), "12.45678");
}

void TabBarTest::tabPressedToASliverTakesNoClick()
{
    add(12);
    waitUntilStill();
    int slivers = 0;
    for (int id = 4; id < 18; ++id) {
        const TabItem* item = tab(id);
        if (!item->isVisible() || item->width() > 24)
            continue;
        ++slivers;
        click(middleOf(id));
        QCOMPARE(current(), 3);
    }
    QVERIFY(slivers > 0);
}

void TabBarTest::draggedTabJoinsAFolderBetweenItsTabs_data()
{
    QTest::addColumn<int>("dragged");
    QTest::addColumn<int>("over");
    QTest::addColumn<QString>("order");
    QTest::addColumn<QString>("folders");
    // 6 is the head, 7 to 9 are its tabs.
    QTest::newRow("into it") << 5 << 7 << "12.3467589" << "000066666";
    QTest::newRow("behind it") << 5 << 9 << "12.3467895" << "000066660";
    QTest::newRow("within it") << 7 << 8 << "12.3456879" << "000006666";
    QTest::newRow("to its end") << 7 << 9 << "12.3456897" << "000006666";
    QTest::newRow("out of it") << 7 << 5 << "12.3475689" << "000000666";
}

void TabBarTest::draggedTabJoinsAFolderBetweenItsTabs()
{
    QFETCH(const int, dragged);
    QFETCH(const int, over);
    QFETCH(const QString, order);
    QFETCH(const QString, folders);
    flow_->setLeastWidth(40);
    QMetaObject::invokeMethod(view_->rootObject(), "addFolder", QVariant(3));
    waitUntilStill();
    const QPoint to = middleOf(over);
    take(dragged);
    move(to - QPoint(1, 0));
    move(to);
    release(to);
    QTRY_COMPARE(this->order(), order);
    QVariant now;
    QMetaObject::invokeMethod(view_->rootObject(), "foldersOf", Q_RETURN_ARG(QVariant, now));
    QCOMPARE(now.toString(), folders);
}

void TabBarTest::draggedFolderTakesItsTabsAlong_data()
{
    QTest::addColumn<int>("over");
    QTest::addColumn<QString>("order");
    QTest::newRow("before another tab") << 4 << "12.3678459";
    QTest::newRow("never among the pinned ones") << 1 << "12.6783459";
}

void TabBarTest::draggedFolderTakesItsTabsAlong()
{
    QFETCH(const int, over);
    QFETCH(const QString, order);
    flow_->setLeastWidth(40);
    QMetaObject::invokeMethod(view_->rootObject(), "addFolder", QVariant(2));
    add(1);
    waitUntilStill();
    const QPoint to = middleOf(over);
    take(6);
    move(to + QPoint(1, 0));
    move(to);
    QTRY_VERIFY(!tab(7)->isVisible());
    release(to);
    QTRY_COMPARE(this->order(), order);
    QTRY_VERIFY(tab(7)->isVisible() && tab(7)->opacity() == 1);
}

void TabBarTest::narrowFolderDoesNotJumpToAndFroOverAWideTab_data()
{
    QTest::addColumn<int>("moves");
    QTest::newRow("odd") << 3;
    QTest::newRow("even") << 4;
}

// The hand trembles over the middle of the tab.
void TabBarTest::narrowFolderDoesNotJumpToAndFroOverAWideTab()
{
    QFETCH(int, moves);
    add(4);
    QMetaObject::invokeMethod(view_->rootObject(), "addFolder", QVariant(2)); // 10 with 11 and 12
    waitUntilStill();
    flow_->setScroll(flow_->range());
    QTRY_VERIFY(tab(9)->isVisible() && tab(9)->width() == tab(9)->restWidth() && tab(10)->width() == tab(10)->restWidth());
    QVERIFY(tab(10)->width() < tab(9)->width() - 10);
    const QString before = order();
    const QPoint over = rectOf(tab(9)).topRight().toPoint() + QPoint(-10, 14);
    take(10);
    for (int i = 0; i < moves; ++i)
        move(over + QPoint(i % 2, 0));
    release(over);
    QCOMPARE(order(), before);
}

// Its tabs have scrolled below it, where the pointer does not get to them.
void TabBarTest::headAtTheTopOfAColumnTakesTheClick()
{
    QMetaObject::invokeMethod(view_->rootObject(), "addFolder", QVariant(12));
    bar_->setSize({240, 400});
    flow_->setArrangement(TabFlow::Column);
    QTRY_COMPARE(tab(3)->width(), tab(3)->restWidth());
    QTRY_VERIFY(flow_->range() > 200);
    flow_->setScroll(200);
    QTRY_VERIFY(tab(6)->isVisible() && tab(6)->opacity() == 1 && rectOf(tab(6)).top() == flow_->view().top());
    click(middleOf(6));
    QTRY_COMPARE(view_->rootObject()->property("asked").toString(), "fold 6");
}

// With this size of the text its edges have no exact numbers.
void TabBarTest::narrowestColumnHoldsItsTabs()
{
    const double unit = 14.0 / 13;
    engine_->singletonInstance<QObject*>("GlassUi", "GlassTheme")->setProperty("unit", unit);
    bar_->setProperty("stacked", true);
    bar_->setSize({52 * unit, 400});
    flow_->setArrangement(TabFlow::Column);
    QTRY_COMPARE(tab(3)->width(), tab(3)->restWidth());
    for (const int id : {1, 2, 3}) {
        QVERIFY(tab(id)->isVisible() && tab(id)->width() > 0);
        QTRY_VERIFY(rectOf(tab(id)).left() > 0 && rectOf(tab(id)).right() < bar_->width());
    }
}

void TabBarTest::tabFromElsewhereIsUnderThePointer()
{
    const QPointF at = rectOf(tab(4)).center() - QPointF(8, 0);
    QMetaObject::invokeMethod(view_->rootObject(), "addAt", QVariant(5));
    flow_->welcome(6, at);
    QVERIFY(flow_->dragging());
    QTRY_VERIFY(std::abs(tab(6)->width() - tab(3)->width()) < 0.5);
    QVERIFY(std::abs(rectOf(tab(6)).center().x() - at.x()) < 1);
    flow_->drop();
    QTRY_COMPARE(order(), "12.3645");
}

void TabBarTest::tabsStayWhereTheyAreAsOneIsCarriedOverThem()
{
    add(12);
    waitUntilStill();
    flow_->setScroll(flow_->range() / 2);
    const double scroll = flow_->scroll();
    QMetaObject::invokeMethod(view_->rootObject(), "addAt", QVariant(17));
    const QPointF middle(bar_->width() / 2, 14);
    flow_->welcome(18, middle);
    bar_->setProperty("current", 18);
    flow_->cancel();
    bar_->setProperty("current", 3);
    waitUntilStill();
    QCOMPARE(flow_->scroll(), scroll);
    // Once it is one of them, another one that is chosen comes into sight.
    flow_->welcome(18, middle);
    bar_->setProperty("current", 18);
    flow_->drop();
    bar_->setProperty("current", 3);
    QTRY_VERIFY(flow_->scroll() < scroll);
}

void TabBarTest::tabPulledOutIsAskedForOnce()
{
    view_->rootObject()->setProperty("putsBack", true); // At once, as after Escape.
    const QPoint from = middleOf(4);
    take(4);
    for (int i = 0; i < 4; ++i)
        flow_->carry(QPointF(from.x(), 200 + i));
    move(QPoint(from.x(), 200));
    move(QPoint(from.x(), 210));
    const auto asked = [&] { return view_->rootObject()->property("asked").toString(); };
    QTRY_VERIFY(!asked().isEmpty());
    QCoreApplication::processEvents();
    move(QPoint(from.x(), 220));
    release(QPoint(from.x(), 220));
    QCOMPARE(asked(), "choose detach 4");
    QCOMPARE(order(), "12.345");
}

void TabBarTest::arrowKeysGoThroughTheTabs()
{
    bar_->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(view_.get(), Qt::Key_Right);
    QCOMPARE(current(), 4);
    QTest::keyClick(view_.get(), Qt::Key_Left);
    QTest::keyClick(view_.get(), Qt::Key_Left);
    QCOMPARE(current(), 2);
    QTest::keyClick(view_.get(), Qt::Key_Delete);
    QCOMPARE(order(), "1.345");
    bar_->setProperty("current", 0);
    QTest::keyClick(view_.get(), Qt::Key_Right);
    QCOMPARE(current(), 1);
}

void TabBarTest::tabDraggedAwayLeavesTheBar()
{
    take(4);
    const QPoint away(300, 300);
    move(away);
    QTRY_VERIFY(view_->rootObject()->property("asked").toString().endsWith("detach 4"));
    QCOMPARE(order(), "12.35");
}

void TabBarTest::escapeEndsADragWithoutAnyChange()
{
    const QPoint to = middleOf(5);
    take(3);
    move(to);
    QTest::keyClick(view_.get(), Qt::Key_Escape);
    QVERIFY(!flow_->dragging());
    release(to);
    waitUntilStill();
    QCOMPARE(order(), "12.345");
}

// Prevents window deactivation during a local tab drag from committing a reorder.
void TabBarTest::windowDeactivationCancelsLocalTabDrag()
{
    const QPoint to = middleOf(5);
    take(3);
    move(to);
    QVERIFY(flow_->dragging());
    QEvent deactivate(QEvent::WindowDeactivate);
    QCoreApplication::sendEvent(view_.get(), &deactivate);
    QVERIFY(!flow_->dragging());
    release(to);
    waitUntilStill();
    QCOMPARE(order(), "12.345");
}

void TabBarTest::rightClickAsksOnceForTheMenuOfWhatIsThere()
{
    QTest::mouseClick(view_.get(), Qt::RightButton, {}, middleOf(4));
    QCOMPARE(view_->rootObject()->property("asked").toString(), "menu 4 ");
    // Where a column has no tabs.
    bar_->setSize({240, 400});
    flow_->setArrangement(TabFlow::Column);
    QTRY_COMPARE(tab(3)->width(), tab(3)->restWidth());
    QTest::mouseClick(view_.get(), Qt::RightButton, {}, QPoint(120, 380));
    QCOMPARE(view_->rootObject()->property("asked").toString(), "menu 4 menu 0 ");
    QCOMPARE(current(), 3);
}

void TabBarTest::wheelGoesAlongTheTabsEitherWay_data()
{
    QTest::addColumn<QPoint>("turn");
    QTest::newRow("wheel") << QPoint(0, -120);
    QTest::newRow("tilted wheel") << QPoint(-120, 0);
}

void TabBarTest::wheelGoesAlongTheTabsEitherWay()
{
    QFETCH(QPoint, turn);
    add(12);
    waitUntilStill();
    flow_->setProperty("scroll", 0);
    QTRY_COMPARE(flow_->property("scroll").toDouble(), 0.0);
    const QPointF at = flow_->openTrough().center();
    QWheelEvent wheel(at, view_->mapToGlobal(at), {}, turn, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view_.get(), &wheel);
    QTRY_VERIFY(flow_->property("scroll").toDouble() > 40);
}

// Prevents TabBar from swallowing wheel events at its scroll edge or letting a
// horizontal touchpad gesture block an immediate vertical one.
void TabBarTest::wheelPassesToOuterAtTabBarEdgeAndHandlesAxisSwitch()
{
    QQmlComponent outerComponent(engine_.get());
    outerComponent.setData(R"(
        import QtQuick
        import GlassUi
        MouseArea {
            property int outerWheels: 0
            anchors.fill: parent
            acceptedButtons: Qt.NoButton
            scrollGestureEnabled: true
            onWheel: ++outerWheels
        })", QUrl());
    const std::unique_ptr<QObject> made(outerComponent.createWithInitialProperties({{"parent", QVariant::fromValue(view_->rootObject())}}));
    auto* outer = qobject_cast<QQuickItem*>(made.get());
    QVERIFY2(outer, qPrintable(outerComponent.errorString()));
    bar_->setParentItem(outer);
    add(12);
    waitUntilStill();
    flow_->setProperty("scroll", 0);
    QTRY_COMPARE(flow_->property("scroll").toDouble(), 0.0);

    const QPointF at = bar_->mapToScene(flow_->openTrough().center());
    QWheelEvent pastStart(at, view_->mapToGlobal(at), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view_.get(), &pastStart);
    QCOMPARE(outer->property("outerWheels").toInt(), 1);

    // Horizontal pixel scroll immediately followed by vertical pixel scroll: both scroll the bar.
    QWheelEvent horiz(at, view_->mapToGlobal(at), {-25, 0}, {}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view_.get(), &horiz);
    QTRY_VERIFY(flow_->property("scroll").toDouble() >= 24.0);
    const double afterHoriz = flow_->property("scroll").toDouble();
    QWheelEvent vert(at, view_->mapToGlobal(at), {0, -25}, {}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view_.get(), &vert);
    QTRY_VERIFY(flow_->property("scroll").toDouble() >= afterHoriz + 24.0);
    QCOMPARE(outer->property("outerWheels").toInt(), 1);
}

// Prevents narrow column folders from getting negative title widths and ensures
// elided or hidden folder titles expose a tooltip.
void TabBarTest::narrowFolderTitleWidthNeverGoesNegativeAndShowsToolTip()
{
    QMetaObject::invokeMethod(view_->rootObject(), "addFolder", Q_ARG(QVariant, 2));
    bar_->setSize({84, 400});
    flow_->setArrangement(TabFlow::Column);
    TabItem* head = nullptr;
    QTRY_VERIFY((head = tab(6)) && head->head());
    QTRY_VERIFY(head->width() >= 60.0 && std::abs(head->width() - head->restWidth()) < 0.01);
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));

    QQuickItem* titleItem = nullptr;
    for (auto* child : head->findChildren<QQuickItem*>())
        if (child->property("text").toString() == "Tab 6" && child->property("elide").isValid())
            titleItem = child;
    QVERIFY(titleItem);
    QVERIFY(titleItem->width() >= 0.0);

    QObject* tip = nullptr;
    for (auto* child : head->findChildren<QObject*>())
        if (child->inherits("QQuickToolTip") && child->property("text").toString() == titleItem->property("text").toString())
            tip = child;
    QVERIFY(tip);
    tip->setProperty("delay", 0);
    // Hover away from the trailing "+" button so the folder itself shows its tooltip
    // while "+" becomes visible and squeezes titleRoom to zero.
    const QPoint at = head->mapToScene({12, head->height() / 2}).toPoint();
    move(at - QPoint(4, 0));
    move(at);
    QTRY_VERIFY(tip->property("opened").toBool());
    QVERIFY(titleItem->width() >= 0.0);
    QVERIFY(titleItem->property("truncated").toBool() || !titleItem->isVisible());
    QCOMPARE(tip->property("text").toString(), titleItem->property("text").toString());
}

// Prevents a stationary held tab from ticking frames indefinitely while still
// resuming edge auto-scroll once carried into the scroll zone.
void TabBarTest::stationaryHeldTabStopsFrameTicksAndResumesAtEdge()
{
    add(12);
    waitUntilStill();
    flow_->setProperty("scroll", 0);
    QTRY_COMPARE(flow_->property("scroll").toDouble(), 0.0);

    TabItem* held = tab(3);
    QVERIFY(held);
    const QPointF start = flow_->mapFromItem(held, held->boundingRect().center());
    flow_->take(held, start);
    const QPointF middle = flow_->openTrough().center();
    flow_->carry(middle);
    QTRY_VERIFY(flow_->lift() > 0.99);

    QSignalSpy ticks(flow_, &TabFlow::moved);
    QTRY_VERIFY([&] {
        ticks.clear();
        QTest::qWait(40);
        return ticks.isEmpty();
    }());
    QVERIFY(flow_->dragging());
    QVERIFY(flow_->lift() > 0.99);

    // Moving into the right scroll zone wakes the ticker and scrolls.
    flow_->carry({flow_->openTrough().right() - 2, middle.y()});
    QTRY_VERIFY(flow_->property("scroll").toDouble() > 20.0);
    flow_->cancel();
    waitUntilStill();
}

void TabBarTest::closeButtonOnlyCloses()
{
    move(middleOf(4));
    QQuickItem* button = nullptr;
    QTRY_VERIFY((button = [&] {
        const auto items = tab(4)->findChildren<QQuickItem*>();
        const auto found = std::ranges::find_if(items, [](const QQuickItem* item) { return item->inherits("QQuickAbstractButton"); });
        return found == items.end() ? nullptr : *found;
    }()));
    click(button->mapToScene({button->width() / 2, button->height() / 2}).toPoint());
    QCOMPARE(view_->rootObject()->property("asked").toString(), "close ");
    QCOMPARE(order(), "12.35");
    QCOMPARE(current(), 3);
}

void TabBarTest::closedTabIsNotThereForThePointer()
{
    const QPoint at = middleOf(4);
    QTest::mouseClick(view_.get(), Qt::MiddleButton, {}, at);
    QCOMPARE(order(), "12.35");
    QTest::mouseClick(view_.get(), Qt::MiddleButton, {}, at);
    // The one below, or none: not the closed one again.
    QVERIFY(!view_->rootObject()->property("asked").toString().contains("undefined"));
    QTRY_VERIFY(!tab(4));
}

// What a tab shows may start an animation as the tabs are arranged, and that
// brings the one of the bar up to date in the middle of it, see Ticker.
void TabBarTest::closedTabMayFadeOutWhileTheOthersAreArranged()
{
    QQmlComponent component(engine_.get());
    component.setData(R"(
        import QtQuick
        Item {
            id: root
            property Item tab
            opacity: tab.current ? 1 : 0.5
            Behavior on opacity { NumberAnimation {} }
            Timer { running: true; interval: 600000 }
        })", QUrl());
    const std::unique_ptr<QObject> watcher(component.createWithInitialProperties({{"tab", QVariant::fromValue(tab(3))}}));
    QVERIFY2(watcher, qPrintable(component.errorString()));
    Clock clock;
    QMetaObject::invokeMethod(view_->rootObject(), "remove", QVariant(4));
    flow_->ensurePolished();
    // Until it is the only thing that still moves.
    for (int i = 0; i < 15; ++i) {
        QCoreApplication::processEvents(); // Qt starts animations from there.
        clock.frame();
    }
    QVERIFY(tab(4) && tab(4)->opacity() < 1);
    clock.pass(5000); // The next frame is late: it has faded out long since.
    bar_->setProperty("current", 5);
    flow_->ensurePolished();
    QTRY_VERIFY(!tab(4));
    QVERIFY(tab(5)->current());
}

void TabBarTest::foldedSheetStaysOutWhileItsWidthIsChanged()
{
    QQmlComponent component(engine_.get());
    component.setData(R"(
        import QtQuick
        import GlassUi
        TabSheet {
            y: 100; height: 250; folded: true
            backdrop: scenery
            onWidthChosen: width => fullWidth = width
            GlassBackdrop { id: scenery }
        })", QUrl());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties({{"parent", QVariant::fromValue(view_->rootObject())}}));
    auto* sheet = qobject_cast<QQuickItem*>(made.get());
    QVERIFY2(sheet, qPrintable(component.errorString()));
    const double narrow = sheet->width();
    const double wide = sheet->property("fullWidth").toDouble();
    move({int(narrow / 2), 200});
    QTRY_COMPARE(sheet->width(), wide);

    const QPoint edge(int(wide), 200);
    move(edge);
    QTest::mousePress(view_.get(), Qt::LeftButton, {}, edge);
    move(edge + QPoint(20, 0));
    move(edge + QPoint(60, 0));
    release(edge + QPoint(60, 0));
    QCOMPARE(sheet->property("fullWidth").toDouble(), wide + 60);
    QTRY_COMPARE(sheet->width(), wide + 60);
    move({700, 200});
    QTRY_COMPARE(sheet->width(), narrow);
}

// Over a text the pointer stays an arrow, and the tabs still have their menu.
void TabBarTest::whatIsUnderASheetGetsNothingOfThePointer()
{
    QQmlComponent component(engine_.get());
    component.setData(R"(
        import QtQuick
        import GlassUi
        MouseArea {
            property string asked
            anchors.fill: parent
            anchors.topMargin: 100
            cursorShape: Qt.IBeamCursor
            acceptedButtons: Qt.AllButtons
            onPressed: asked += "page "
            onWheel: asked += "page "
            TabSheet {
                height: 250
                backdrop: scenery
                GlassBackdrop { id: scenery }
                bar.model: ListModel {
                    ListElement { tabId: 1; pinned: false; folder: 0; head: false; tint: "transparent"; title: "One"; symbol: "terminal"; count: 1; folded: false }
                }
                bar.onMenuWanted: tab => parent.asked += "menu " + tab + " "
            }
        })", QUrl());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties({{"parent", QVariant::fromValue(view_->rootObject())}}));
    QVERIFY2(made, qPrintable(component.errorString()));
    move({500, 200});
    QTRY_COMPARE(view_->cursor().shape(), Qt::IBeamCursor);
    const QPoint onTab(100, 130);
    const QPoint belowTabs(120, 330);
    move(onTab);
    QTRY_COMPARE(view_->cursor().shape(), Qt::ArrowCursor);
    QTest::mouseClick(view_.get(), Qt::RightButton, {}, onTab);
    QTest::mouseClick(view_.get(), Qt::RightButton, {}, belowTabs);
    click(belowTabs);
    QTest::wheelEvent(view_.get(), belowTabs, {0, 120});
    QCOMPARE(made->property("asked").toString(), "menu 1 menu 0 ");
}

// The pointer that was on the symbol is then on the tab, not on what closes it.
void TabBarTest::clickOnASymbolChoosesTheTabAsTheSheetUnfolds_data()
{
    QTest::addColumn<bool>("onRight");
    QTest::newRow("left") << false;
    QTest::newRow("right") << true;
}

void TabBarTest::clickOnASymbolChoosesTheTabAsTheSheetUnfolds()
{
    QFETCH(bool, onRight);
    QQmlComponent component(engine_.get());
    component.setData(R"(
        import QtQuick
        import GlassUi
        TabSheet {
            property string asked
            x: onRight ? parent.width - width : 0
            y: 100; height: 250; folded: true
            backdrop: scenery
            GlassBackdrop { id: scenery }
            bar.current: 1
            bar.model: ListModel {
                ListElement { tabId: 1; pinned: false; folder: 0; head: false; tint: "transparent"; title: "First tab"; symbol: "terminal"; count: 1; folded: false }
                ListElement { tabId: 2; pinned: false; folder: 0; head: false; tint: "transparent"; title: "Second tab"; symbol: "terminal"; count: 1; folded: false }
            }
            bar.onChosen: tab => asked += "choose " + tab + " "
            bar.onCloseWanted: tab => asked += "close " + tab + " "
        })", QUrl());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{"parent", QVariant::fromValue(view_->rootObject())}, {"onRight", onRight}}));
    auto* sheet = qobject_cast<QQuickItem*>(made.get());
    QVERIFY2(sheet, qPrintable(component.errorString()));
    auto* flow = sheet->findChild<TabFlow*>();
    QVERIFY(flow);
    TabItem* second = nullptr;
    QTRY_VERIFY((second = tab(2, flow)));
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    // The pointer rests near the edge of the window, over the symbol.
    const QPoint symbol = second->mapToScene(second->boundingRect().center()).toPoint();
    move(symbol);
    QTRY_COMPARE(sheet->width(), sheet->property("fullWidth").toDouble());
    // What closes the tab has come by then.
    QTRY_VERIFY(second->property("closes").toBool());
    click(symbol);
    QCOMPARE(made->property("asked").toString(), "choose 2 ");
}

void TabBarTest::foldedTabIsKnownByItsSymbolAlsoInAPlainBar()
{
    QQmlComponent component(engine_.get());
    component.setData(R"(
        import QtQuick
        import GlassUi
        TabSheet {
            y: 100; height: 250; folded: true
            backdrop: scenery
            GlassBackdrop { id: scenery }
            bar.plain: true
            bar.model: ListModel {
                ListElement { tabId: 1; pinned: false; folder: 0; head: false; tint: "transparent"; title: "First tab"; symbol: "terminal"; count: 1; folded: false }
            }
        })", QUrl());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties({{"parent", QVariant::fromValue(view_->rootObject())}}));
    auto* sheet = qobject_cast<QQuickItem*>(made.get());
    QVERIFY2(sheet, qPrintable(component.errorString()));
    TabItem* first = nullptr;
    QTRY_VERIFY((first = tab(1, sheet->findChild<TabFlow*>())));
    const auto shows = [first](const char* property, const QString& value) {
        return std::ranges::any_of(first->findChildren<QQuickItem*>(), [&](const QQuickItem* item) {
            return item->property(property).toString() == value && item->isVisible();
        });
    };
    QTRY_VERIFY(shows("name", "terminal") && !shows("text", "First tab"));
    move(first->mapToScene(first->boundingRect().center()).toPoint());
    QTRY_VERIFY(!shows("name", "terminal") && shows("text", "First tab"));
}

void TabBarTest::nameIsChangedInItsPlace_data()
{
    QTest::addColumn<int>("key");
    QTest::addColumn<QString>("name");
    QTest::newRow("return") << int(Qt::Key_Return) << "New";
    QTest::newRow("escape") << int(Qt::Key_Escape) << "";
    QTest::newRow("another item gets the focus") << 0 << "New";
}

void TabBarTest::nameIsChangedInItsPlace()
{
    QFETCH(int, key);
    QFETCH(QString, name);
    QSignalSpy named(bar_, SIGNAL(named(int,QString)));
    QQuickItem before(view_->rootObject());
    before.forceActiveFocus();
    bar_->setProperty("naming", 3);
    QTRY_VERIFY(!before.hasActiveFocus());
    for (const char letter : QByteArrayLiteral("New")) QTest::keyClick(view_.get(), letter);
    // The bar has no use for the keys of the field.
    QTest::keyClick(view_.get(), Qt::Key_Right);
    QCOMPARE(view_->rootObject()->property("asked").toString(), "");
    if (key != 0) QTest::keyClick(view_.get(), Qt::Key(key));
    else before.forceActiveFocus();
    QCOMPARE(named.value(0).value(1).toString(), name);
    QCOMPARE(bar_->property("naming").toInt(), 0);
    QVERIFY(before.hasActiveFocus());
}

void TabBarTest::sheetFoldsWhenItsEdgeIsMovedFarIn()
{
    QQmlComponent component(engine_.get());
    component.setData(R"(
        import QtQuick
        import GlassUi
        TabSheet {
            y: 100; height: 250
            backdrop: scenery
            onWidthChosen: (width, folds) => { fullWidth = width; folded = folds }
            GlassBackdrop { id: scenery }
        })", QUrl());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties({{"parent", QVariant::fromValue(view_->rootObject())}}));
    auto* sheet = qobject_cast<QQuickItem*>(made.get());
    QVERIFY2(sheet, qPrintable(component.errorString()));
    const double wide = sheet->width();
    const QPoint edge(int(wide), 200);
    move(edge);
    press(edge);
    move({int(wide) - 10, 200});
    move({40, 200});
    QVERIFY(sheet->property("folded").toBool());
    QTRY_COMPARE(sheet->width(), sheet->property("foldedWidth").toDouble());

    move(edge + QPoint(30, 0));
    QVERIFY(!sheet->property("folded").toBool());
    move({40, 200});
    release({40, 200});
    QVERIFY(sheet->property("folded").toBool());
    QCOMPARE(sheet->property("fullWidth").toDouble(), wide);
    move({700, 200});
    QTRY_COMPARE(sheet->width(), sheet->property("foldedWidth").toDouble());
}

void TabBarTest::sheetSafetyZoneHoldsMinimumWidthAndFoldsPastThreshold_data()
{
    QTest::addColumn<bool>("onRight");
    QTest::newRow("left") << false;
    QTest::newRow("right") << true;
}

void TabBarTest::sheetSafetyZoneHoldsMinimumWidthAndFoldsPastThreshold()
{
    QFETCH(bool, onRight);
    QQmlComponent component(engine_.get());
    component.setData(R"(
        import QtQuick
        import GlassUi
        TabSheet {
            x: onRight ? parent.width - width : 0
            y: 100; height: 250
            backdrop: scenery
            onWidthChosen: (width, folds) => { fullWidth = width; folded = folds }
            GlassBackdrop { id: scenery }
        })", QUrl());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{"parent", QVariant::fromValue(view_->rootObject())}, {"onRight", onRight}}));
    auto* sheet = qobject_cast<QQuickItem*>(made.get());
    QVERIFY2(sheet, qPrintable(component.errorString()));
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));

    const double wide = sheet->property("fullWidth").toDouble();
    const double least = sheet->property("leastWidth").toDouble();
    const double foldedW = sheet->property("foldedWidth").toDouble();
    const double threshold = sheet->property("foldThreshold").toDouble();
    QVERIFY(threshold > foldedW && threshold < least);
    const int sign = onRight ? -1 : 1;
    const auto edgeAt = [&] {
        return sheet->mapToScene(QPointF(onRight ? 0 : sheet->width(), sheet->height() / 2)).toPoint();
    };
    const auto pointForWidth = [&](const QPoint& start, double startWidth, double targetWidth) {
        return QPoint(start.x() + int(std::lround((targetWidth - startWidth) * sign)), start.y());
    };

    // Dragging into the safety zone stops at leastWidth and releasing there stays unfolded at leastWidth.
    const QPoint start = edgeAt();
    move(start);
    press(start);
    const QPoint inSafety = pointForWidth(start, wide, (least + threshold) / 2);
    move(inSafety);
    QVERIFY(!sheet->property("folded").toBool());
    QCOMPARE(sheet->property("fullWidth").toDouble(), least);
    QTRY_COMPARE(sheet->width(), least);
    release(inSafety);
    QVERIFY(!sheet->property("folded").toBool());
    QCOMPARE(sheet->property("fullWidth").toDouble(), least);

    // Dragging past foldThreshold folds while keeping the pre-drag width, and
    // dragging back over the same threshold unfolds to leastWidth repeatedly.
    sheet->setProperty("fullWidth", wide);
    QTRY_COMPARE(sheet->width(), wide);
    const QPoint secondStart = edgeAt();
    move(secondStart);
    press(secondStart);
    const QPoint pastFold = pointForWidth(secondStart, wide, threshold - 10);
    const QPoint pastUnfold = pointForWidth(secondStart, wide, threshold + 10);
    move(pastFold);
    QVERIFY(sheet->property("folded").toBool());
    QCOMPARE(sheet->property("fullWidth").toDouble(), wide);
    QTRY_COMPARE(sheet->width(), foldedW);

    move(pastUnfold);
    QVERIFY(!sheet->property("folded").toBool());
    QCOMPARE(sheet->property("fullWidth").toDouble(), least);
    QTRY_COMPARE(sheet->width(), least);

    move(pastFold);
    QVERIFY(sheet->property("folded").toBool());
    QCOMPARE(sheet->property("fullWidth").toDouble(), wide);
    release(pastFold);
    QVERIFY(sheet->property("folded").toBool());
    QCOMPARE(sheet->property("fullWidth").toDouble(), wide);
}

void TabBarTest::foldedSheetUnfoldsWhenDraggedOutward_data()
{
    QTest::addColumn<bool>("onRight");
    QTest::newRow("left") << false;
    QTest::newRow("right") << true;
}

void TabBarTest::foldedSheetUnfoldsWhenDraggedOutward()
{
    QFETCH(bool, onRight);
    QQmlComponent component(engine_.get());
    component.setData(R"(
        import QtQuick
        import GlassUi
        TabSheet {
            x: onRight ? parent.width - width : 0
            y: 100; height: 250; folded: true; fullWidth: 280 * GlassTheme.unit
            backdrop: scenery
            onWidthChosen: (width, folds) => { fullWidth = width; folded = folds }
            GlassBackdrop { id: scenery }
        })", QUrl());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{"parent", QVariant::fromValue(view_->rootObject())}, {"onRight", onRight}}));
    auto* sheet = qobject_cast<QQuickItem*>(made.get());
    QVERIFY2(sheet, qPrintable(component.errorString()));
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));

    const double remembered = sheet->property("fullWidth").toDouble();
    const double least = sheet->property("leastWidth").toDouble();
    const double foldedW = sheet->property("foldedWidth").toDouble();
    const double threshold = sheet->property("foldThreshold").toDouble();
    QTRY_COMPARE(sheet->width(), foldedW);
    const int sign = onRight ? -1 : 1;
    const QPoint start = sheet->mapToScene(QPointF(onRight ? 0 : sheet->width(), sheet->height() / 2)).toPoint();
    const auto pointForWidth = [&](double targetWidth) {
        return QPoint(start.x() + int(std::lround((targetWidth - foldedW) * sign)), start.y());
    };

    // Moving outward but staying below the threshold keeps it folded with the remembered width.
    press(start);
    move(pointForWidth(threshold - 10));
    QVERIFY(sheet->property("folded").toBool());
    QCOMPARE(sheet->property("fullWidth").toDouble(), remembered);

    // Crossing the threshold unfolds to leastWidth, and continuing past leastWidth follows the pointer.
    move(pointForWidth(threshold + 10));
    QVERIFY(!sheet->property("folded").toBool());
    QCOMPARE(sheet->property("fullWidth").toDouble(), least);
    QTRY_COMPARE(sheet->width(), least);

    const double wider = least + 50;
    const QPoint out = pointForWidth(wider);
    move(out);
    release(out);
    QVERIFY(!sheet->property("folded").toBool());
    QCOMPARE(sheet->property("fullWidth").toDouble(), wider);
}

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    TabBarTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "tab_bar_test.moc"
