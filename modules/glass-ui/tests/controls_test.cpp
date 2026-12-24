// SPDX-License-Identifier: MIT
#include "items/glass_item.hpp"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QSignalSpy>
#include <QTest>
#include <QtQuickTest>
#include <glass_ui/glass_ui.hpp>

using glass_ui::Glass;

// What the controls do with the mouse and the keys where that is their own
// doing and not that of Qt's templates.
class ControlsTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();
    void sliderFollowsThePointer();
    void sliderStaysOnItsSteps();
    void controlsKeepTheirBindings();
    void switchGoesWhereItIsDragged_data();
    void switchGoesWhereItIsDragged();
    void segmentIsChosenOnRelease();
    void popUpButtonTakesOneStroke();
    void popUpButtonStaysOpenAfterAClick();
    void menuItemIsTriggeredOnce();
    void menuInItsOwnWindowIsSeenWithoutThePictureBehindIt();
    void spinBoxReadsItsSuffix();
    void searchFieldIsEmptiedByEscape();
    void tabLeavesTheTextArea();
    void alertKeys_data();
    void alertKeys();
    void returnInAnAlertFieldConfirms();
    void glassStaysPulledOutsideOfTheButton();
    void glassOfAToolGroupIsPulledByItsButtons();
    void popoverGoesWhereThereIsRoom_data();
    void popoverGoesWhereThereIsRoom();
    void toolTipComesUpUnderThePointer();
    void buttonWithAToolTipIsPressedByTheLeftButtonOnly();

private:
    void load(const QByteArray& content);
    QObject* object(const char* name) const { return view_->rootObject()->findChild<QObject*>(QLatin1String(name)); }
    QQuickItem* item(const char* name) const { return qobject_cast<QQuickItem*>(object(name)); }
    // At a share of its width and half its height, in the window.
    static QPoint at(QQuickItem* item, double share)
    {
        return item->mapToScene({item->width() * share, item->height() / 2}).toPoint();
    }
    void press(const QPoint& point) { QTest::mousePress(view_.get(), Qt::LeftButton, {}, point); }
    void move(const QPoint& point) { QTest::mouseMove(view_.get(), point); }
    void release(const QPoint& point) { QTest::mouseRelease(view_.get(), Qt::LeftButton, {}, point); }
    void click(const QPoint& point) { QTest::mouseClick(view_.get(), Qt::LeftButton, {}, point); }
    void key(Qt::Key key) { QTest::keyClick(view_.get(), key); }
    // The first visible item below `root` that shows this text.
    static QQuickItem* showing(QQuickItem* root, const QString& text);

    std::unique_ptr<QQmlEngine> engine_;
    std::unique_ptr<QQuickView> view_;
};

void ControlsTest::initTestCase()
{
    glass_ui::registerModule();
}

void ControlsTest::init()
{
    engine_ = std::make_unique<QQmlEngine>();
    view_ = std::make_unique<QQuickView>(engine_.get(), nullptr);
    view_->resize(500, 400);
    view_->show();
    view_->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(view_.get()));
}

void ControlsTest::cleanup()
{
    view_.reset();
    engine_.reset();
}

void ControlsTest::load(const QByteArray& content)
{
    QQmlComponent component(engine_.get());
    component.setData("import QtQuick\nimport QtQuick.Templates as T\nimport GlassUi\nItem { id: page\n" + content + "\n}", QUrl());
    auto* root = qobject_cast<QQuickItem*>(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    root->setSize(view_->size());
    view_->setContent(QUrl(), nullptr, root);
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
}

QQuickItem* ControlsTest::showing(QQuickItem* root, const QString& text)
{
    if (!root->isVisible()) return nullptr;
    if (root->property("text").toString() == text) return root;
    for (QQuickItem* child : root->childItems())
        if (QQuickItem* found = showing(child, text)) return found;
    return nullptr;
}

void ControlsTest::sliderFollowsThePointer()
{
    load(R"(Slider { objectName: "slider"; x: 20; y: 20; width: 300; value: 0.5 })");
    auto* slider = item("slider");
    const auto value = [&] { return slider->property("value").toDouble(); };
    QSignalSpy moved(slider, SIGNAL(moved()));

    // Taking hold of the knob next to its middle changes nothing.
    const QPoint beside = at(slider, 0.5) + QPoint(5, 0);
    press(beside);
    release(beside);
    QCOMPARE(value(), 0.5);
    QCOMPARE(moved.size(), 0);

    // A press on the track counts at once, and the pointer keeps the knob.
    press(at(slider, 0.8));
    QVERIFY(value() > 0.7 && value() < 0.9);
    move(at(slider, 0.3));
    QVERIFY(value() > 0.2 && value() < 0.4);
    move(at(slider, 0.3) - QPoint(400, 0));
    QCOMPARE(value(), 0.0);
    release(at(slider, 0));
    QCOMPARE(moved.size(), 3);
}

void ControlsTest::sliderStaysOnItsSteps()
{
    load(R"(Slider { objectName: "slider"; x: 20; y: 20; width: 300; from: 10; to: 20; stepSize: 5 })");
    click(at(item("slider"), 0.6));
    QCOMPARE(item("slider")->property("value").toDouble(), 15.0);
}

// A program binds a control to its setting; the user changing it must not
// keep the control from showing later changes of the setting.
void ControlsTest::controlsKeepTheirBindings()
{
    load(R"(
        property int chosen: 0
        Slider { objectName: "slider"; x: 20; y: 20; width: 300; to: 2; value: page.chosen }
        SegmentedControl { objectName: "segments"; x: 20; y: 60; width: 300; segments: ["A", "B", "C"]; currentIndex: page.chosen }
    )");
    click(at(item("slider"), 0.5));
    click(at(item("segments"), 0.5));
    QCOMPARE(item("segments")->property("currentIndex").toInt(), 1);
    view_->rootObject()->setProperty("chosen", 2);
    QCOMPARE(item("slider")->property("value").toDouble(), 2.0);
    QCOMPARE(item("segments")->property("currentIndex").toInt(), 2);
}

void ControlsTest::switchGoesWhereItIsDragged_data()
{
    QTest::addColumn<QList<double>>("way");
    QTest::addColumn<bool>("on");
    QTest::newRow("a click turns it") << QList{0.2, 0.2} << true;
    QTest::newRow("across") << QList{0.2, 0.5, 0.9} << true;
    QTest::newRow("across and back") << QList{0.2, 0.9, 0.5, 0.1} << false;
}

void ControlsTest::switchGoesWhereItIsDragged()
{
    QFETCH(const QList<double>, way);
    load(R"(Switch { objectName: "switch"; x: 100; y: 20 })");
    auto* control = item("switch");
    press(at(control, way.first()));
    for (const double share : way.sliced(1)) move(at(control, share));
    release(at(control, way.last()));
    QTEST(control->property("checked").toBool(), "on");
}

void ControlsTest::segmentIsChosenOnRelease()
{
    load(R"(SegmentedControl { objectName: "segments"; x: 20; y: 20; width: 300; segments: ["A", "B", "C"] })");
    auto* control = item("segments");
    const auto current = [&] { return control->property("currentIndex").toInt(); };
    QSignalSpy activated(control, SIGNAL(activated(int)));
    press(at(control, 0.5));
    move(at(control, 0.9));
    QCOMPARE(current(), 0);
    release(at(control, 0.9));
    QCOMPARE(current(), 2);
    QCOMPARE(activated.size(), 1);

    press(at(control, 0.5));
    move(at(control, 0.5) + QPoint(0, 200));
    release(at(control, 0.5) + QPoint(0, 200));
    QCOMPARE(current(), 2);

    key(Qt::Key_Left);
    QCOMPARE(current(), 2); // it has no focus
    control->forceActiveFocus();
    key(Qt::Key_Left);
    QCOMPARE(current(), 1);
}

static const char* popUpButton = R"(
    ComboBox { objectName: "combo"; x: 100; y: 150; model: ["First", "Second", "Third"] }
)";

void ControlsTest::popUpButtonTakesOneStroke()
{
    load(popUpButton);
    auto* combo = item("combo");
    QSignalSpy activated(combo, SIGNAL(activated(int)));
    press(at(combo, 0.5));
    QQuickItem* third = nullptr;
    QTRY_VERIFY((third = showing(view_->contentItem(), "Third")));
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    move(at(third, 0.3));
    move(at(third, 0.5));
    release(at(third, 0.5));
    QCOMPARE(combo->property("currentIndex").toInt(), 2);
    QCOMPARE(activated.size(), 1);
    QTRY_VERIFY(!combo->property("popup").value<QObject*>()->property("visible").toBool());
}

void ControlsTest::popUpButtonStaysOpenAfterAClick()
{
    load(popUpButton);
    auto* combo = item("combo");
    QSignalSpy activated(combo, SIGNAL(activated(int)));
    click(at(combo, 0.5));
    QQuickItem* second = nullptr;
    QTRY_VERIFY((second = showing(view_->contentItem(), "Second")));
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    click(at(second, 0.5));
    QCOMPARE(combo->property("currentIndex").toInt(), 1);
    QCOMPARE(activated.size(), 1);
    QTRY_VERIFY(!combo->property("popup").value<QObject*>()->property("visible").toBool());

    // Escape closes it without choosing.
    click(at(combo, 0.5));
    QTRY_VERIFY(combo->property("popup").value<QObject*>()->property("opened").toBool());
    key(Qt::Key_Escape);
    QTRY_VERIFY(!combo->property("popup").value<QObject*>()->property("visible").toBool());
    QCOMPARE(combo->property("currentIndex").toInt(), 1);
}

void ControlsTest::menuItemIsTriggeredOnce()
{
    load(R"(
        property int count: 0
        Menu {
            objectName: "menu"
            MenuItem { text: "Count"; onTriggered: ++page.count }
            MenuItem { text: "Never"; enabled: false; onTriggered: page.count += 100 }
        }
    )");
    auto* menu = object("menu");
    QMetaObject::invokeMethod(menu, "open");
    QTRY_VERIFY(menu->property("opened").toBool());
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    auto* entry = showing(view_->contentItem(), "Count");
    QVERIFY(entry);
    click(at(showing(view_->contentItem(), "Never"), 0.5));
    QVERIFY(menu->property("opened").toBool());
    // It is still there while it fades, but takes no second click.
    click(at(entry, 0.5));
    click(at(entry, 0.5));
    QTRY_VERIFY(!menu->property("visible").toBool());
    QCOMPARE(view_->rootObject()->property("count").toInt(), 1);
}

// The menu waits for that picture, which never comes with the renderer used
// here.
void ControlsTest::menuInItsOwnWindowIsSeenWithoutThePictureBehindIt()
{
    load(R"(Menu { objectName: "menu"; popupType: T.Popup.Window
        MenuItem { objectName: "first"; text: "First" } })");
    QVERIFY(QMetaObject::invokeMethod(object("menu"), "popup", Q_ARG(QQuickItem*, view_->rootObject()), Q_ARG(qreal, 20), Q_ARG(qreal, 20)));
    const auto seen = [&] {
        auto* shown = qobject_cast<QQuickItem*>(object("menu")->findChild<QObject*>("first"));
        if (!shown || !shown->window() || shown->window() == view_.get() || !shown->window()->isVisible())
            return false;
        for (; shown; shown = shown->parentItem())
            if (shown->opacity() == 0) return false;
        return true;
    };
    QTRY_VERIFY(seen());
}

void ControlsTest::spinBoxReadsItsSuffix()
{
    load(R"(SpinBox { objectName: "spin"; x: 20; y: 20; from: 0; to: 5000; value: 1200; suffix: " ms" })");
    auto* spin = item("spin");
    const auto value = [&] { return spin->property("value").toInt(); };
    // What it shows itself must read back as the same number.
    spin->forceActiveFocus();
    key(Qt::Key_Return);
    QCOMPARE(value(), 1200);
    QTest::keySequence(view_.get(), QKeySequence::SelectAll);
    for (const Qt::Key digit : {Qt::Key_3, Qt::Key_5, Qt::Key_0}) key(digit);
    key(Qt::Key_Return);
    QCOMPARE(value(), 350);
    QVERIFY(spin->property("displayText").toString().endsWith(" ms"));
    key(Qt::Key_Up);
    QCOMPARE(value(), 351);
}

void ControlsTest::searchFieldIsEmptiedByEscape()
{
    load(R"(SearchField { objectName: "field"; width: 200; text: "abc" })");
    auto* field = item("field");
    QSignalSpy edited(field, SIGNAL(textEdited()));
    field->forceActiveFocus();
    key(Qt::Key_Escape);
    QCOMPARE(field->property("text").toString(), "");
    QCOMPARE(edited.size(), 1);
    // Now Escape is for whoever comes next, such as a dialog.
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, {});
    QCoreApplication::sendEvent(view_.get(), &escape);
    QVERIFY(!escape.isAccepted());
}

void ControlsTest::tabLeavesTheTextArea()
{
    load(R"(
        TextArea { objectName: "area"; width: 200; height: 80; text: "abc" }
        TextField { objectName: "field"; y: 100 }
    )");
    object("area")->property("editor").value<QQuickItem*>()->forceActiveFocus();
    key(Qt::Key_Tab);
    QVERIFY(item("field")->hasActiveFocus());
    QCOMPARE(object("area")->property("text").toString(), "abc");
}

void ControlsTest::alertKeys_data()
{
    QTest::addColumn<QByteArray>("buttons");
    QTest::addColumn<int>("key");
    QTest::addColumn<int>("chosen");
    const QByteArray two = R"([{ text: "Close" }, { text: "Cancel", cancel: true }])";
    QTest::newRow("Return takes the first") << two << int(Qt::Key_Return) << 0;
    QTest::newRow("Escape cancels") << two << int(Qt::Key_Escape) << 1;
    QTest::newRow("nothing to cancel") << QByteArray(R"([{ text: "OK" }])") << int(Qt::Key_Escape) << -1;
}

void ControlsTest::alertKeys()
{
    QFETCH(const QByteArray, buttons);
    QFETCH(const int, key);
    QFETCH(const int, chosen);
    load("Alert { objectName: \"alert\"; title: \"?\"; buttons: " + buttons + " }");
    auto* alert = object("alert");
    QSignalSpy spy(alert, SIGNAL(chosen(int)));
    QMetaObject::invokeMethod(alert, "open");
    QTRY_VERIFY(alert->property("opened").toBool());
    this->key(Qt::Key(key));
    if (chosen < 0) {
        QVERIFY(alert->property("opened").toBool());
        QCOMPARE(spy.size(), 0);
        return;
    }
    QCOMPARE(spy.size(), 1);
    QCOMPARE(spy.first().first().toInt(), chosen);
    QTRY_VERIFY(!alert->property("visible").toBool());
}

void ControlsTest::returnInAnAlertFieldConfirms()
{
    load(R"(
        Alert {
            objectName: "alert"
            title: "Name"
            buttons: [{ text: "Rename" }, { text: "Cancel", cancel: true }]
            TextField { objectName: "field"; focus: true }
        }
    )");
    auto* alert = object("alert");
    QSignalSpy spy(alert, SIGNAL(chosen(int)));
    QMetaObject::invokeMethod(alert, "open");
    QTRY_VERIFY(alert->property("opened").toBool());
    key(Qt::Key_X);
    QCOMPARE(object("field")->property("text").toString(), "x");
    key(Qt::Key_Return);
    QCOMPARE(spy.size(), 1);
    QCOMPARE(spy.first().first().toInt(), 0);
}

void ControlsTest::glassStaysPulledOutsideOfTheButton()
{
    load(R"(
        property int clicks: 0
        GlassBackdrop { id: back; anchors.fill: parent; Rectangle { anchors.fill: parent } }
        Button { objectName: "button"; x: 100; y: 100; width: 90; backdrop: back; onClicked: ++page.clicks })");
    auto* button = item("button");
    Glass* glass = button->findChild<Glass*>();
    QVERIFY(glass);
    press(at(button, 0.25));
    QVERIFY(glass->pressed());
    QCOMPARE(glass->pressPoint(), glass->mapFromScene(at(button, 0.25)));
    move({350, 300});
    QVERIFY(!button->property("down").toBool());
    QVERIFY(glass->pressed());
    QCOMPARE(glass->pressPoint(), glass->mapFromScene(QPointF(350, 300)));
    release({350, 300});
    QVERIFY(!glass->pressed());
    QCOMPARE(view_->rootObject()->property("clicks").toInt(), 0);
}

void ControlsTest::glassOfAToolGroupIsPulledByItsButtons()
{
    load(R"(
        GlassBackdrop { id: back; anchors.fill: parent; Rectangle { anchors.fill: parent } }
        ToolGroup {
            objectName: "group"; x: 100; y: 100; backdrop: back
            ToolButton { objectName: "button"; text: "One" }
            ToolButton { objectName: "disabled"; text: "Two"; enabled: false }
        })");
    auto* glass = qobject_cast<Glass*>(item("group"));
    QVERIFY(glass);
    QSignalSpy clicked(object("button"), SIGNAL(clicked()));
    const QPoint button = at(item("button"), 0.5);
    press(button);
    QVERIFY(glass->pressed());
    release(button);
    QVERIFY(!glass->pressed());
    QCOMPARE(clicked.count(), 1);
    press(at(item("disabled"), 0.5));
    QVERIFY(!glass->pressed());
    release(at(item("disabled"), 0.5));
}

void ControlsTest::popoverGoesWhereThereIsRoom_data()
{
    QTest::addColumn<int>("y");
    QTest::addColumn<bool>("below");
    QTest::newRow("below") << 20 << true;
    QTest::newRow("above, at the bottom of the window") << 360 << false;
}

void ControlsTest::popoverGoesWhereThereIsRoom()
{
    QFETCH(const int, y);
    QFETCH(const bool, below);
    load("Button { objectName: \"button\"; x: 460; y: " + QByteArray::number(y) + R"(
        width: 30
        Popover { objectName: "popover"; contentItem: Item { implicitWidth: 200; implicitHeight: 100 } }
    })");
    auto* popover = object("popover");
    QMetaObject::invokeMethod(popover, "open");
    QTRY_VERIFY(popover->property("opened").toBool());
    auto* content = popover->property("contentItem").value<QQuickItem*>();
    QRectF shown;
    // It grows first.
    QTRY_COMPARE((shown = content->mapRectToScene(QRectF(QPointF(), content->size()))).width(), content->width());
    const QRectF button = item("button")->mapRectToScene(QRectF(QPointF(), item("button")->size()));
    QVERIFY(QRectF(QPointF(), view_->size()).contains(shown));
    QVERIFY(below ? shown.top() > button.bottom() : shown.bottom() < button.top());
}

// Above the pointer or beside it, it would cover what it is about, or be left
// for it and vanish.
void ControlsTest::toolTipComesUpUnderThePointer()
{
    load(R"(Button {
        objectName: "button"; x: 100; y: 100; width: 200; height: 60; hoverEnabled: true
        ToolTip { objectName: "tip"; delay: 0; visible: parent.hovered; text: "Tip" }
    })");
    const QPoint pointer = at(item("button"), 0.25);
    move(pointer);
    QObject* tip = object("tip");
    QTRY_VERIFY(tip->property("opened").toBool());
    auto* panel = tip->property("background").value<QQuickItem*>();
    const QRectF place = panel->mapRectToScene(panel->boundingRect());
    QCOMPARE_GT(place.top(), pointer.y());
    QCOMPARE_LE(place.left(), pointer.x());
    QCOMPARE_GT(place.right(), pointer.x());
}

void ControlsTest::buttonWithAToolTipIsPressedByTheLeftButtonOnly()
{
    load(R"(Button {
        objectName: "button"; width: 200; height: 60; hoverEnabled: true
        ToolTip { visible: parent.hovered; text: "Tip" }
    })");
    QSignalSpy clicked(object("button"), SIGNAL(clicked()));
    const QPoint middle = at(item("button"), 0.5);
    QTest::mouseClick(view_.get(), Qt::RightButton, {}, middle);
    QCOMPARE(clicked.count(), 0);
    click(middle);
    QCOMPARE(clicked.count(), 1);
}

QTEST_MAIN(ControlsTest)
#include "controls_test.moc"
