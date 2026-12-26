// SPDX-License-Identifier: MIT
#include "items/tab_flow.hpp"

#include <glass_ui/glass_ui.hpp>

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickView>
#include <QTest>
#include <QtQuickTest>

#include <algorithm>
#include <memory>

using namespace glass_ui;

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
    void tabDraggedAwayLeavesTheBar();
    void escapeEndsADragWithoutAnyChange();
    void closeButtonOnlyCloses();
    void closedTabIsNotThereForThePointer();
    void foldedSheetStaysOutWhileItsWidthIsChanged();

private:
    void add(int count);
    TabItem* tab(int id) const;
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
            property string asked
            function add(pinned) {
                tabs.append({ tabId: next, pinned: pinned, title: "Tab " + next, symbol: "terminal" })
                return next++
            }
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
                onChosen: tab => { page.asked += "choose "; current = tab }
                onCloseWanted: tab => { page.asked += "close "; tabs.remove(page.indexOf(tab)) }
                onDropped: (tab, index, pinned) => {
                    const from = page.indexOf(tab)
                    tabs.setProperty(from, "pinned", pinned)
                    if (from !== index) tabs.move(from, index, 1)
                }
                onDetached: tab => { page.asked += "detach " + tab; tabs.remove(page.indexOf(tab)) }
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

TabItem* TabBarTest::tab(int id) const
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
    look(look, flow_);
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
    QCOMPARE(current(), 5);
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

void TabBarTest::tabDraggedAwayLeavesTheBar()
{
    take(4);
    const QPoint away(300, 300);
    move(away);
    release(away);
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

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    TabBarTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "tab_bar_test.moc"
