// SPDX-License-Identifier: MIT
#include "items/glass_item.hpp"
#include "items/round_rect.hpp"

#include <glass_ui/context_menu.hpp>
#include <QContextMenuEvent>
#include <QImage>
#include <QLineF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QtQuickTest>
#include <glass_ui/glass_ui.hpp>
#include <algorithm>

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
    void switchReleaseOutsideWithoutDraggingAcrossDoesNotToggle();
    void switchKnobStaysWithThePointer();
    void switchDoesNotSlideWithReducedMotion();
    void reducedMotionSkipsMenuAlertAndSheetTransitions();
    void accentForegroundKeepsContrast();
    void barOfTheSliderReachesTheEnds();
    void trackOfTheSliderGoesAlongPastAnEnd();
    void segmentIsChosenOnRelease();
    void popUpButtonTakesOneStroke();
    void popUpButtonStaysOpenAfterAClick();
    void popUpListStaysWhereItIsWhenAnotherIsChosen();
    void popUpListLightsWhatIsUnderThePointer();
    void popUpListScrollsOnlyWhereTheWindowIsTooLow_data();
    void popUpListScrollsOnlyWhereTheWindowIsTooLow();
    void comboBoxPopupWidthStaysConstantWhileScrolling();
    void scrolledMenuReleaseActivatesHighlightedRow();
    void itemDelegateShowsToolTipOnlyWhenTruncated();
    void menuLightsNothingWhereNothingCanBeChosen();
    void menuThatMovesUnderThePointerKeepsItsChoice();
    void heldButtonAndAClickedOneOpenTheMenuInTheSamePlace();
    void pressTakenAwayChoosesNothing();
    void tilesOfAMenuRunTheirActions();
    void clickReachesWhatIsBesideAMenuOnItsWayBack();
    void menuComesOutOfAButtonThatGetsItsWidthLater();
    void submenuLyingOverItsMenuLetsOnlyItselfBeChosen();
    void keysGoIntoASubmenuAndBack_data();
    void keysGoIntoASubmenuAndBack();
    void submenuStaysWhileThePointerHeadsForIt();
    void pressOutsideOfAMenu_data();
    void pressOutsideOfAMenu();
    void menuInItsOwnWindowLeavesTheFocusWhereItWas();
    void choosingInASubmenuClosesBothWindows();
    void keysPassOverHiddenMenuItems();
    void menuItemIsTriggeredOnce();
    void menuOfAButtonGivesTheButtonBack();
    void menuOfAButtonOpensAgainOnItsWayBack();
    void submenuOfADropMenuLiesWhereThereIsRoom_data();
    void submenuOfADropMenuLiesWhereThereIsRoom();
    void titleOfASubmenuLeadsBack();
    void pressOnAButtonGoesOnIntoItsMenu();
    void menuInItsOwnWindowIsSeenWithoutThePictureBehindIt();
    void spinBoxReadsItsSuffix();
    void numberFieldEndsWithTheNumberItShows_data();
    void numberFieldEndsWithTheNumberItShows();
    void numberInputsRejectInvalidText_data();
    void numberInputsRejectInvalidText();
    void searchFieldIsEmptiedByEscape();
    void hintStaysInsideItsField();
    void textMenuTellsOfItsEdits_data();
    void textMenuTellsOfItsEdits();
    void textIsSelectedFromWhereTheDragBegan_data();
    void textIsSelectedFromWhereTheDragBegan();
    void tabLeavesTheTextArea();
    void alertKeys_data();
    void alertKeys();
    void returnInAnAlertFieldConfirms();
    void glassStaysPulledOutsideOfTheButton();
    void glassOfAToolGroupIsPulledByItsButtons();
    void popoverGoesWhereThereIsRoom_data();
    void popoverGoesWhereThereIsRoom();
    void toolTipComesUpUnderThePointer();
    void toolTipIsOpaqueWhenItComesBackWhileItFades();
    void clicksInARowSelectAWordAndAll();
    void dragAfterClicksInARowGoesByWordsAndParagraphs_data();
    void dragAfterClicksInARowGoesByWordsAndParagraphs();
    void onlyTheLatestToolTipIsSeen();
    void scrollBarTakesThePointerOnlyFromItsKnobOn();
    void whatHasABarFollowsAWheelHoweverFastItTurns();
    void aWheelGoesOnOutsideWhatCannotScrollFurther();
    void progressBarEndsAtTheLatestValue();
    void buttonWithAToolTipIsPressedByTheLeftButtonOnly();
    void pointerOverAWindowButtonShowsTheSignsOfAll();
    void windowButtonActsWhereItIsReleased();
    void tableSelectsActivatesAndSorts();
    void tableLeavesTheSelectionToItsModel();
    void linesOfTheTableChangeTheWidthsBesideThem();
    void rowsUnderTheBarAreNotForThePointer();
    void whatAToolbarHasNoRoomForIsInItsMenu();
    void symbolHandlesLogosAndImageUrls();
    void contextMenu_placesAtPointerEdgeAndKeyboardFocus();
    void popover_reopeningWhileClosingContinuesWithoutJumpingToZero();
    void dropSubmenu_closesAndKeepsParentSelectionWhenWindowShrinks();

private:
    void load(const QByteArray& content);
    // A button at `x` whose menu has a submenu.
    void loadDropMenu(int x);
    QObject* object(const char* name) const { return view_->rootObject()->findChild<QObject*>(QLatin1String(name)); }
    QQuickItem* item(const char* name) const { return qobject_cast<QQuickItem*>(object(name)); }
    // Also what a Repeater made, which is no child object of anything here.
    static QQuickItem* named(QQuickItem* root, const QString& name);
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
    // The same in a menu that comes out of a button, once it nearly has its size.
    static QQuickItem* grown(QQuickItem* root, const QString& text)
    {
        auto* item = showing(root, text);
        return item && item->mapToScene({100, 0}).x() - item->mapToScene({0, 0}).x() > 95 ? item : nullptr;
    }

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
    // The test environment asks for less motion, which is part of what is tested here.
    engine_->singletonInstance<QObject*>("GlassUi", "GlassTheme")->setProperty("reduceMotion", false);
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

QQuickItem* ControlsTest::named(QQuickItem* root, const QString& name)
{
    if (root->objectName() == name) return root;
    for (QQuickItem* child : root->childItems())
        if (QQuickItem* found = named(child, name)) return found;
    return nullptr;
}

void ControlsTest::loadDropMenu(int x)
{
    load(QByteArray(R"(
        property string chosen
        property int clicksBeside: 0
        GlassBackdrop { id: back; anchors.fill: parent }
        MouseArea { anchors.fill: parent; onClicked: ++page.clicksBeside }
        ToolGroup {
            id: button
            objectName: "button"
            x: )") + QByteArray::number(x) + R"(
            backdrop: back
            ToolButton { icon.name: "add"; onClicked: menu.show(); onPressAndHold: menu.show() }
            DropMenu {
                id: menu
                objectName: "menu"
                button: button
                backdrop: back
                DropMenuItem { text: "First"; onTriggered: page.chosen += text }
                DropSubmenu {
                    objectName: "submenu"
                    title: "More"
                    DropMenuItem { text: "Inner"; onTriggered: page.chosen += text }
                }
                DropMenuItem { text: "Last"; onTriggered: page.chosen += text }
            }
        }
    )");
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

// Prevents releasing a pressed switch outside the control without dragging across from toggling it.
void ControlsTest::switchReleaseOutsideWithoutDraggingAcrossDoesNotToggle()
{
    load(R"(Switch { objectName: "switch"; x: 100; y: 40 })");
    auto* control = item("switch");
    const QPoint start = at(control, 0.25);
    const QPoint below = start + QPoint(0, 120);
    press(start);
    move(below);
    release(below);
    QVERIFY(!control->property("checked").toBool());

    const QPoint beforeLeft = start - QPoint(60, 0);
    press(start);
    move(beforeLeft);
    release(beforeLeft);
    QVERIFY(!control->property("checked").toBool());
}

void ControlsTest::switchKnobStaysWithThePointer()
{
    load(R"(Switch { objectName: "switch"; x: 100; y: 20 })");
    auto* control = item("switch");
    auto* knob = control->findChild<Glass*>()->parentItem();
    const auto middle = [&] { return knob->mapToScene({knob->width() / 2, 0}).x(); };
    const double off = middle();
    const QPoint from = at(control, 0.3);
    press(from);
    move(from + QPoint(9, 0));
    QTRY_VERIFY(std::abs(middle() - off - 9) < 0.5);
    QVERIFY(!control->property("checked").toBool());
    // Past the end it goes on, but less and less.
    move(from + QPoint(60, 0));
    QTRY_VERIFY(middle() > off + 22);
    move(from + QPoint(400, 0));
    // At rest: farther than before, and the same twice.
    double last = 0;
    QTRY_VERIFY(std::abs(std::exchange(last, middle()) - middle()) < 0.001 && last > off + 24);
    QVERIFY(middle() < off + 30);
    QVERIFY(!control->property("checked").toBool());
    release(from + QPoint(400, 0));
    QVERIFY(control->property("checked").toBool());
    QTRY_VERIFY(std::abs(middle() - off - 18) < 0.5);
}

void ControlsTest::switchDoesNotSlideWithReducedMotion()
{
    engine_->singletonInstance<QObject*>("GlassUi", "GlassTheme")->setProperty("reduceMotion", true);
    load(R"(Switch { objectName: "switch"; x: 100; y: 20 })");
    auto* control = item("switch");
    auto* knob = control->findChild<Glass*>()->parentItem();
    const auto children = control->findChildren<glass_ui::RoundRect*>();
    const auto trackIt = std::ranges::find_if(children, [](const glass_ui::RoundRect* child) { return child->property("onColor").isValid(); });
    QVERIFY(trackIt != children.end());
    glass_ui::RoundRect* track = *trackIt;
    const QColor offColor = track->property("offColor").value<QColor>();
    const QColor onColor = track->property("onColor").value<QColor>();
    const double off = knob->x();
    bool between = false;
    bool colorBetween = false;
    connect(knob, &QQuickItem::xChanged, this, [&] { between = between || (knob->x() > off + 1 && knob->x() < off + 17); });
    connect(track, &glass_ui::RoundRect::colorChanged, this, [&] {
        const QColor now = track->color();
        colorBetween = colorBetween || (now != offColor && now != onColor);
    });
    click(at(control, 0.2));
    QTRY_VERIFY(knob->x() >= off + 17);
    QCOMPARE(track->color(), onColor);
    QVERIFY(!between);
    QVERIFY(!colorBetween);
}

void ControlsTest::reducedMotionSkipsMenuAlertAndSheetTransitions()
{
    engine_->singletonInstance<QObject*>("GlassUi", "GlassTheme")->setProperty("reduceMotion", true);
    load(R"(
        property bool menuAnimated: false
        property bool alertAnimated: false
        property bool sheetAnimated: false
        GlassBackdrop { id: back; anchors.fill: parent }
        Menu {
            id: menu; objectName: "menu"; backdrop: back
            onOpacityChanged: if (opacity > 0 && opacity < 1) page.menuAnimated = true
            MenuItem {
                objectName: "first"; text: "First"
                onBlinkingChanged: if (blinking) page.menuAnimated = true
            }
        }
        Alert {
            id: alert; objectName: "alert"; title: "?"; buttons: [{ text: "OK" }]
            onOpacityChanged: if (opacity > 0 && opacity < 1) page.alertAnimated = true
            onShownChanged: if (shown > 0 && shown < 1) page.alertAnimated = true
        }
        Sheet {
            id: sheet; objectName: "sheet"
            onOpacityChanged: if (opacity > 0 && opacity < 1) page.sheetAnimated = true
            onShownChanged: if (shown > 0 && shown < 1) page.sheetAnimated = true
            Label { text: "Body" }
        }
    )");

    auto* menu = object("menu");
    QVERIFY(QMetaObject::invokeMethod(menu, "popup", Q_ARG(QQuickItem*, view_->rootObject()), Q_ARG(qreal, 20), Q_ARG(qreal, 20)));
    QTRY_VERIFY(menu->property("opened").toBool());
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    auto* first = item("first");
    QVERIFY(first);
    click(at(first, 0.5));
    QVERIFY(!menu->property("visible").toBool());
    QVERIFY(!view_->rootObject()->property("menuAnimated").toBool());

    auto* alert = object("alert");
    for (const bool attached : {false, true}) {
        alert->setProperty("attached", attached);
        QVERIFY(QMetaObject::invokeMethod(alert, "open"));
        QVERIFY(alert->property("opened").toBool());
        QCOMPARE(alert->property("opacity").toDouble(), 1.0);
        QCOMPARE(alert->property("shown").toDouble(), 1.0);
        QVERIFY(QMetaObject::invokeMethod(alert, "close"));
        QVERIFY(!alert->property("visible").toBool());
    }
    QVERIFY(!view_->rootObject()->property("alertAnimated").toBool());

    auto* sheet = object("sheet");
    QVERIFY(QMetaObject::invokeMethod(sheet, "open"));
    QVERIFY(sheet->property("opened").toBool());
    QCOMPARE(sheet->property("opacity").toDouble(), 1.0);
    QCOMPARE(sheet->property("shown").toDouble(), 1.0);
    QVERIFY(QMetaObject::invokeMethod(sheet, "close"));
    QVERIFY(!sheet->property("visible").toBool());
    QVERIFY(!view_->rootObject()->property("sheetAnimated").toBool());
}

void ControlsTest::accentForegroundKeepsContrast()
{
    auto* theme = engine_->singletonInstance<QObject*>("GlassUi", "GlassTheme");
    load(R"(
        GlassBackdrop { id: back; anchors.fill: parent }
        ItemDelegate { objectName: "row"; width: 120; text: "Item"; highlighted: true; emphasized: true }
        CheckBox { objectName: "check"; y: 30; checked: true }
        Button { objectName: "primary"; y: 60; text: "Save"; highlighted: true }
        Button { objectName: "danger"; y: 95; text: "Delete"; highlighted: true; destructive: true }
        Menu {
            id: menu; objectName: "menu"; backdrop: back
            MenuItem { objectName: "entry"; text: "Action" }
        }
    )");
    QVERIFY(QMetaObject::invokeMethod(object("menu"), "popup", Q_ARG(QQuickItem*, view_->rootObject()), Q_ARG(qreal, 180), Q_ARG(qreal, 20)));
    QTRY_VERIFY(object("menu")->property("opened").toBool());
    key(Qt::Key_Down);
    QTRY_VERIFY(object("entry")->property("lit").toBool());

    const auto textColor = [&](const char* control, const char* text) {
        return showing(object(control)->property("contentItem").value<QQuickItem*>(), QLatin1String(text))->property("color").value<QColor>().rgb();
    };

    theme->setProperty("accent", QColor(QStringLiteral("#007aff")));
    QCOMPARE(theme->property("accentLabel").value<QColor>().rgb(), QColor(Qt::white).rgb());
    QCOMPARE(theme->property("accentSecondaryLabel").value<QColor>().rgb(), QColor(Qt::white).rgb());
    QVERIFY(std::abs(theme->property("accentSecondaryLabel").value<QColor>().alphaF() - 0.75) < 0.01);

    for (const char* lightAccent : {"#ffc726", "#ffffff"}) {
        theme->setProperty("accent", QColor(QLatin1String(lightAccent)));
        QCOMPARE(theme->property("accentLabel").value<QColor>().rgb(), QColor(Qt::black).rgb());
        QCOMPARE(theme->property("accentSecondaryLabel").value<QColor>().rgb(), QColor(Qt::black).rgb());
        QVERIFY(std::abs(theme->property("accentSecondaryLabel").value<QColor>().alphaF() - 0.75) < 0.01);
        QCOMPARE(textColor("row", "Item"), QColor(Qt::black).rgb());
        QCOMPARE(item("check")->property("markColor").value<QColor>().rgb(), QColor(Qt::black).rgb());
        QCOMPARE(textColor("primary", "Save"), QColor(Qt::black).rgb());
        QCOMPARE(textColor("entry", "Action"), QColor(Qt::black).rgb());
        QCOMPARE(textColor("danger", "Delete"), QColor(Qt::white).rgb());
    }
}

void ControlsTest::barOfTheSliderReachesTheEnds()
{
    load(R"(Slider { objectName: "slider"; x: 50; y: 20; width: 200; value: 0.5 })");
    auto* slider = item("slider");
    const auto* bar = item("bar");
    slider->setProperty("value", 1);
    QTRY_COMPARE(bar->width(), slider->width());
    slider->setProperty("value", 0);
    QTRY_COMPARE(bar->width(), 0.0);
}

void ControlsTest::trackOfTheSliderGoesAlongPastAnEnd()
{
    load(R"(Slider { objectName: "slider"; x: 50; y: 20; width: 200; value: 0.9 })");
    auto* slider = item("slider");
    const auto* bar = item("bar");
    const auto end = [&] { return bar->mapToItem(slider, QPointF(bar->width(), 0)).x(); };
    press(at(slider, 0.9));
    move(at(slider, 1) + QPoint(60, 0));
    QCOMPARE(slider->property("value").toDouble(), 1.0);
    QTRY_VERIFY(end() > slider->width() + 3);
    QVERIFY(bar->height() < 5);
    release(at(slider, 1) + QPoint(60, 0));
    QTRY_COMPARE(end(), slider->width());
    QCOMPARE(bar->height(), 6.0);
    QCOMPARE(slider->property("value").toDouble(), 1.0);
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
    GlassBackdrop { id: back; anchors.fill: parent }
    ComboBox { objectName: "combo"; backdrop: back; x: 100; y: 150; model: ["First", "Second", "Third"] }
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
    QTest::qWait(250); // A shorter press is a click, however far it goes.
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

void ControlsTest::popUpListStaysWhereItIsWhenAnotherIsChosen()
{
    load(popUpButton);
    auto* combo = item("combo");
    auto* popup = combo->property("popup").value<QObject*>();
    click(at(combo, 0.5));
    QTRY_VERIFY(popup->property("opened").toBool());
    const double y = popup->property("y").toDouble();
    combo->setProperty("currentIndex", 2);
    QCOMPARE(popup->property("y").toDouble(), y);
}

void ControlsTest::popUpListLightsWhatIsUnderThePointer()
{
    load(popUpButton);
    auto* combo = item("combo");
    click(at(combo, 0.5));
    QTRY_VERIFY(combo->property("popup").value<QObject*>()->property("opened").toBool());
    auto* list = combo->property("popup").value<QObject*>()->property("contentItem").value<QQuickItem*>();
    const auto lit = [&] {
        QStringList names;
        for (auto* row : list->property("contentItem").value<QQuickItem*>()->childItems())
            if (row->property("lit").toBool()) names += row->property("text").toString();
        return names.join(' ');
    };
    for (const auto* name : {"Third", "Second", "First", "Third"}) {
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = showing(list, name)));
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        move(at(row, 0.4));
        move(at(row, 0.5));
        QTRY_COMPARE(lit(), QString(name));
    }
}

void ControlsTest::popUpListScrollsOnlyWhereTheWindowIsTooLow_data()
{
    QTest::addColumn<bool>("ownWindow");
    QTest::addColumn<int>("entries");
    QTest::addColumn<bool>("scrolls");
    for (const bool own : {false, true}) {
        const char* where = own ? "window" : "item";
        QTest::addRow("few, %s", where) << own << 3 << false;
        QTest::addRow("as many as fit, %s", where) << own << 13 << false;
        QTest::addRow("too many, %s", where) << own << 40 << true;
    }
}

void ControlsTest::popUpListScrollsOnlyWhereTheWindowIsTooLow()
{
    QFETCH(bool, ownWindow);
    QFETCH(int, entries);
    QFETCH(bool, scrolls);
    // A size of the text at which nothing ends on whole pixels.
    engine_->singletonInstance<QObject*>("GlassUi", "GlassTheme")->setProperty("unit", 1.07);
    load(ownWindow ? QByteArray(popUpButton).replace("backdrop: back;", "") : QByteArray(popUpButton));
    auto* combo = item("combo");
    QStringList model;
    for (int index = 0; index < entries; ++index) model += QString::number(index);
    combo->setProperty("model", model);
    auto* popup = combo->property("popup").value<QObject*>();
    QVERIFY(QMetaObject::invokeMethod(popup, "open"));
    QTRY_VERIFY(popup->property("opened").toBool());
    auto* list = popup->property("contentItem").value<QQuickItem*>();
    QTRY_COMPARE(list->window() != view_.get(), ownWindow);
    QTRY_VERIFY(showing(list, "0"));
    QTRY_COMPARE(list->property("interactive").toBool(), scrolls);
    if (scrolls) QTRY_VERIFY(popup->property("height").toDouble() > view_->height() - 20);
    QVERIFY(popup->property("height").toDouble() <= view_->height());
}

// Prevents a ComboBox popup from resizing horizontally when scrolling materializes a wider offscreen item.
void ControlsTest::comboBoxPopupWidthStaysConstantWhileScrolling()
{
    load(popUpButton);
    auto* combo = item("combo");
    QStringList model;
    for (int i = 0; i < 45; ++i)
        model += i == 40 ? QStringLiteral("A much wider option that starts well outside the initial viewport") : QStringLiteral("Short %1").arg(i);
    combo->setProperty("model", model);
    auto* popup = combo->property("popup").value<QObject*>();
    QVERIFY(QMetaObject::invokeMethod(popup, "open"));
    QTRY_VERIFY(popup->property("opened").toBool());
    auto* list = popup->property("contentItem").value<QQuickItem*>();
    QVERIFY(list && QQuickTest::qWaitForPolish(list->window()));
    const qreal initialWidth = popup->property("width").toDouble();
    QVERIFY(initialWidth > 200);
    QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, 40), Q_ARG(int, 2)));
    QTRY_VERIFY(showing(list, "A much wider option that starts well outside the initial viewport"));
    QCOMPARE(popup->property("width").toDouble(), initialWidth);
}

// Prevents press-drag-release on a scrolled popup-window Menu from missing the highlighted scrolled row.
void ControlsTest::scrolledMenuReleaseActivatesHighlightedRow()
{
    load(R"(
        property int picked: -1
        property int triggers: 0
        Item {
            objectName: "trigger"
            x: 20; y: 20; width: 100; height: 40
            T.ContextMenu.menu: Menu {
                id: longMenu
                objectName: "longMenu"
                Instantiator {
                    model: 40
                    delegate: MenuItem {
                        required property int index
                        objectName: "item-" + index
                        text: "Action " + index
                        onTriggered: { page.picked = index; ++page.triggers }
                    }
                    onObjectAdded: (index, object) => longMenu.insertItem(index, object as T.MenuItem)
                    onObjectRemoved: (index, object) => longMenu.removeItem(object as T.MenuItem)
                }
            }
        })");
    QTest::mousePress(view_.get(), Qt::RightButton, {}, at(item("trigger"), 0.2));
    auto* menu = object("longMenu");
    QTRY_VERIFY(menu && menu->property("opened").toBool());
    auto* list = menu->property("contentItem").value<QQuickItem*>();
    QVERIFY(list && list->window() && list->window() != view_.get());
    QTRY_VERIFY(list->property("contentHeight").toDouble() > list->height() + 100);
    list->setProperty("contentY", list->property("contentHeight").toDouble() - list->height());
    QVERIFY(QQuickTest::qWaitForPolish(list->window()));
    auto* target = named(list, QStringLiteral("item-38"));
    QTRY_VERIFY((target = named(list, QStringLiteral("item-38"))) && target->height() > 0);
    const QPoint global = target->mapToGlobal(QPointF(target->width() / 2, target->height() / 2)).toPoint();
    const QPoint inView = view_->mapFromGlobal(global);
    QTest::mouseMove(view_.get(), inView - QPoint(4, 0));
    QTest::mouseMove(view_.get(), inView);
    QTRY_COMPARE(menu->property("currentIndex").toInt(), 38);
    QTest::mouseRelease(view_.get(), Qt::RightButton, {}, inView);
    QTRY_COMPARE(view_->rootObject()->property("picked").toInt(), 38);
    QCOMPARE(view_->rootObject()->property("triggers").toInt(), 1);
}

// Prevents ItemDelegate from showing tooltips when text fits or omitting them when elided.
void ControlsTest::itemDelegateShowsToolTipOnlyWhenTruncated()
{
    load(R"(
        ItemDelegate { objectName: "shortRow"; x: 10; y: 10; width: 240; text: "Fits" }
        ItemDelegate { objectName: "longRow"; x: 10; y: 50; width: 80; text: "A label far too long to fit inside this narrow delegate" }
    )");
    const auto tipOf = [](QQuickItem* row) -> QObject* {
        for (auto* child : row->findChildren<QObject*>())
            if (child->inherits("QQuickToolTip")) return child;
        return nullptr;
    };
    auto* shortRow = item("shortRow");
    auto* longRow = item("longRow");
    auto* shortTip = tipOf(shortRow);
    auto* longTip = tipOf(longRow);
    QVERIFY(shortTip && longTip);
    shortTip->setProperty("delay", 0);
    longTip->setProperty("delay", 0);
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    QVERIFY(!shortRow->property("truncated").toBool());
    QVERIFY(longRow->property("truncated").toBool());

    move(at(shortRow, 0.5));
    QTRY_VERIFY(shortRow->property("hovered").toBool());
    QVERIFY(!shortTip->property("visible").toBool());

    move(at(longRow, 0.5));
    QTRY_VERIFY(longTip->property("opened").toBool());
    QCOMPARE(longTip->property("text").toString(), longRow->property("text").toString());
}

void ControlsTest::menuLightsNothingWhereNothingCanBeChosen()
{
    load(R"(
        GlassBackdrop { id: back; anchors.fill: parent }
        Menu {
            objectName: "menu"
            backdrop: back
            MenuItem { objectName: "copy"; text: "Copy" }
            MenuItem { objectName: "paste"; text: "Paste"; enabled: false }
        })");
    auto* menu = object("menu");
    QMetaObject::invokeMethod(menu, "popup", Q_ARG(QQuickItem*, view_->rootObject()), Q_ARG(qreal, 50), Q_ARG(qreal, 50));
    QTRY_VERIFY(menu->property("opened").toBool());
    move(at(item("copy"), 0.4));
    move(at(item("copy"), 0.5));
    QTRY_COMPARE(menu->property("currentIndex").toInt(), 0);
    move(at(item("paste"), 0.5));
    QTRY_COMPARE(menu->property("currentIndex").toInt(), -1);
    move(at(item("copy"), 0.5));
    QTRY_COMPARE(menu->property("currentIndex").toInt(), 0);
    move({450, 390});
    QTRY_COMPARE(menu->property("currentIndex").toInt(), -1);
}

void ControlsTest::menuThatMovesUnderThePointerKeepsItsChoice()
{
    load(R"(
        GlassBackdrop { id: back; anchors.fill: parent }
        Menu {
            objectName: "menu"
            backdrop: back
            MenuItem { objectName: "copy"; text: "Copy" }
            MenuItem { objectName: "paste"; text: "Paste" }
        })");
    auto* menu = object("menu");
    QMetaObject::invokeMethod(menu, "popup", Q_ARG(QQuickItem*, view_->rootObject()), Q_ARG(qreal, 50), Q_ARG(qreal, 50));
    QTRY_VERIFY(menu->property("opened").toBool());
    const QPoint place = at(item("copy"), 0.5);
    move(place - QPoint(5, 0));
    move(place);
    QTRY_COMPARE(menu->property("currentIndex").toInt(), 0);
    menu->setProperty("y", menu->property("y").toDouble() - item("copy")->height());
    QTest::qWait(100);
    QCOMPARE(menu->property("currentIndex").toInt(), 0);
    move(place + QPoint(1, 0));
    QTRY_COMPARE(menu->property("currentIndex").toInt(), 1);
}

void ControlsTest::menuOfAButtonOpensAgainOnItsWayBack()
{
    loadDropMenu(20);
    auto* menu = object("menu");
    const auto opened = [&] { return menu->property("opened").toBool(); };
    click(at(item("button"), 0.5));
    QTRY_VERIFY(opened());
    QMetaObject::invokeMethod(menu, "close");
    QVERIFY(!opened() && menu->property("visible").toBool());
    QMetaObject::invokeMethod(menu, "show");
    QTRY_VERIFY(opened());
    // Also once the time for the way back is over.
    QTest::qWait(700);
    QVERIFY(opened());
}

void ControlsTest::submenuOfADropMenuLiesWhereThereIsRoom_data()
{
    QTest::addColumn<int>("x"); // of the button, in a window 500 wide
    QTest::addColumn<int>("side"); // of the menu, or 0 over it
    QTest::newRow("right") << 20 << 1;
    QTest::newRow("left") << 280 << -1;
    QTest::newRow("over") << 160 << 0;
}

void ControlsTest::submenuOfADropMenuLiesWhereThereIsRoom()
{
    QFETCH(int, x);
    QFETCH(int, side);
    loadDropMenu(x);
    click(at(item("button"), 0.5));
    QTRY_VERIFY(object("menu")->property("opened").toBool());
    auto* rows = view_->contentItem();
    QQuickItem* more = nullptr;
    QTRY_VERIFY((more = grown(rows, "More")));
    click(at(more, 0.5));
    auto* submenu = object("submenu");
    QTRY_VERIFY(submenu->property("opened").toBool());
    const auto place = [](QObject* menu) {
        auto* list = menu->property("contentItem").value<QQuickItem*>();
        return list->mapRectToScene({0, 0, list->width(), list->height()});
    };
    const auto lies = [&] {
        const QRectF outer = place(object("menu"));
        const QRectF inner = place(submenu);
        // Beside it, it covers no more than the edge.
        return inner.left() > outer.right() - 20 ? 1 : inner.right() < outer.left() + 20 ? -1 : 0;
    };
    QTRY_COMPARE(lies(), side);
    QTRY_VERIFY(QRectF(rows->boundingRect()).contains(place(submenu)));
    // What is in it can be chosen, and that closes all.
    QQuickItem* inner = nullptr;
    QTRY_VERIFY((inner = grown(rows, "Inner")));
    click(at(inner, 0.5));
    QTRY_VERIFY(!object("menu")->property("visible").toBool());
    QCOMPARE(view_->rootObject()->property("chosen").toString(), QStringLiteral("Inner"));
}

void ControlsTest::titleOfASubmenuLeadsBack()
{
    loadDropMenu(160); // no room beside the menu
    click(at(item("button"), 0.5));
    auto* menu = object("menu");
    auto* submenu = object("submenu");
    QTRY_VERIFY(menu->property("opened").toBool());
    QQuickItem* row = nullptr;
    QTRY_VERIFY((row = grown(view_->contentItem(), "More")));
    click(at(row, 0.5));
    QTRY_VERIFY(submenu->property("opened").toBool());
    QQuickItem* title = nullptr;
    QTRY_VERIFY((title = grown(submenu->property("contentItem").value<QQuickItem*>(), "More")));
    click(at(title, 0.5));
    QTRY_VERIFY(!submenu->property("visible").toBool());
    QVERIFY(menu->property("opened").toBool());
    click(at(showing(view_->contentItem(), "Last"), 0.5));
    QTRY_VERIFY(!menu->property("visible").toBool());
    QCOMPARE(view_->rootObject()->property("chosen").toString(), QStringLiteral("Last"));
}

// Press, pull to a row, let go, as in every menu of Apple.
void ControlsTest::pressOnAButtonGoesOnIntoItsMenu()
{
    loadDropMenu(20);
    auto* menu = object("menu");
    const QPoint button = at(item("button"), 0.5);
    press(button);
    QMetaObject::invokeMethod(menu, "show");
    QTRY_VERIFY(menu->property("opened").toBool());
    auto* rows = view_->contentItem();
    QQuickItem* more = nullptr;
    QTRY_VERIFY((more = grown(rows, "More")));
    move(at(more, 0.5));
    // The submenu comes without a click and is reached in the same pull.
    QTRY_VERIFY(object("submenu")->property("opened").toBool());
    QQuickItem* inner = nullptr;
    QTRY_VERIFY((inner = grown(rows, "Inner")));
    move(at(inner, 0.5));
    release(at(inner, 0.5));
    QTRY_VERIFY(!menu->property("visible").toBool());
    QCOMPARE(view_->rootObject()->property("chosen").toString(), QStringLiteral("Inner"));
}

// The button gives way to the press, but the menu lies where it was.
void ControlsTest::heldButtonAndAClickedOneOpenTheMenuInTheSamePlace()
{
    loadDropMenu(20);
    auto* menu = object("menu");
    const auto place = [&]() -> QPointF {
        auto* row = grown(view_->contentItem(), "Last");
        return row ? row->mapToScene({0, 0}) : QPointF();
    };
    const auto rests = [&] {
        const QPointF before = place();
        QTest::qWait(100);
        return !before.isNull() && before == place();
    };
    const QPoint button = at(item("button"), 0.5);
    click(button);
    QVERIFY(QTest::qWaitFor(rests));
    const QPointF clicked = place();
    QMetaObject::invokeMethod(menu, "close");
    QTRY_VERIFY(!menu->property("visible").toBool());

    press(button);
    QTRY_VERIFY(menu->property("opened").toBool());
    release(button);
    QVERIFY(QTest::qWaitFor(rests));
    QVERIFY(QLineF(place(), clicked).length() < 0.1);
}

void ControlsTest::pressTakenAwayChoosesNothing()
{
    loadDropMenu(20);
    auto* menu = object("menu");
    click(at(item("button"), 0.5));
    QTRY_VERIFY(menu->property("opened").toBool());
    QQuickItem* first = nullptr;
    QTRY_VERIFY((first = grown(view_->contentItem(), "First")));
    auto* last = showing(view_->contentItem(), "Last");
    auto* finger = QTest::createTouchDevice();
    QTest::touchEvent(view_.get(), finger).press(0, at(first, 0.5));
    QTest::touchEvent(view_.get(), finger).move(0, at(last, 0.5));
    QTRY_COMPARE(menu->property("currentIndex").toInt(), 2);
    QTouchEvent cancel(QEvent::TouchCancel, finger);
    QCoreApplication::sendEvent(view_.get(), &cancel);
    QVERIFY(menu->property("opened").toBool());
    QCOMPARE(view_->rootObject()->property("chosen").toString(), QString());
}

void ControlsTest::tilesOfAMenuRunTheirActions()
{
    load(R"(
        property string chosen
        GlassBackdrop { id: back; anchors.fill: parent }
        ToolGroup {
            id: button
            x: 20
            backdrop: back
            ToolButton { icon.name: "add" }
            DropMenu {
                objectName: "menu"
                button: button
                backdrop: back
                DropTiles {
                    actions: [T.Action { text: "Left"; onTriggered: page.chosen += text },
                              T.Action { text: "Off"; enabled: false; onTriggered: page.chosen += text },
                              T.Action { text: "Right"; onTriggered: page.chosen += text }]
                }
                DropMenuItem { text: "Row"; onTriggered: page.chosen += text }
            }
        }
    )");
    auto* menu = object("menu");
    auto* rows = view_->contentItem();
    const auto chosen = [&] { return view_->rootObject()->property("chosen").toString(); };
    const auto open = [&] {
        QMetaObject::invokeMethod(menu, "show");
        QTRY_VERIFY(menu->property("opened").toBool());
    };

    open();
    QQuickItem* tile = nullptr;
    QTRY_VERIFY((tile = grown(rows, "Off")));
    click(at(tile, 0.5));
    QVERIFY(menu->property("opened").toBool());
    click(at(showing(rows, "Right"), 0.5));
    QTRY_VERIFY(!menu->property("visible").toBool());
    QCOMPARE(chosen(), QStringLiteral("Right"));

    open();
    key(Qt::Key_Down);
    key(Qt::Key_Left);
    key(Qt::Key_Left);
    key(Qt::Key_Return);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QCOMPARE(chosen(), QStringLiteral("RightLeft"));
}

void ControlsTest::clickReachesWhatIsBesideAMenuOnItsWayBack()
{
    loadDropMenu(20);
    auto* page = view_->rootObject();
    auto* menu = object("menu");
    QMetaObject::invokeMethod(menu, "show");
    QTRY_VERIFY(menu->property("opened").toBool());
    QMetaObject::invokeMethod(menu, "close");
    QVERIFY(menu->property("visible").toBool());
    click({490, 390});
    QCOMPARE(page->property("clicksBeside").toInt(), 1);
}

void ControlsTest::menuComesOutOfAButtonThatGetsItsWidthLater()
{
    loadDropMenu(20);
    auto* button = item("button");
    button->setWidth(0);
    QMetaObject::invokeMethod(object("menu"), "show");
    QTRY_VERIFY(object("menu")->property("opened").toBool());
    button->setWidth(28);
    QTRY_VERIFY(grown(view_->contentItem(), "Last"));
    QMetaObject::invokeMethod(object("menu"), "close");
    QTRY_VERIFY(!object("menu")->property("visible").toBool());
}

void ControlsTest::submenuLyingOverItsMenuLetsOnlyItselfBeChosen()
{
    loadDropMenu(160); // no room beside the menu
    auto* menu = object("menu");
    auto* submenu = object("submenu");
    auto* rows = view_->contentItem();
    const auto openSubmenu = [&] {
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = grown(rows, "More")));
        click(at(row, 0.5));
        QTRY_VERIFY(submenu->property("opened").toBool());
    };
    click(at(item("button"), 0.5));
    QTRY_VERIFY(menu->property("opened").toBool());
    openSubmenu();
    // The row under the pointer is the one that is lit.
    QQuickItem* inner = nullptr;
    QTRY_VERIFY((inner = grown(rows, "Inner")));
    move(at(inner, 0.4));
    move(at(inner, 0.5));
    QCOMPARE(submenu->property("currentIndex").toInt(), 0);
    // A click on what is below, or beside both, only leads back.
    click(at(showing(rows, "First"), 0.5));
    QTRY_VERIFY(!submenu->property("visible").toBool());
    QVERIFY(menu->property("opened").toBool());
    openSubmenu();
    click({490, 390});
    QTRY_VERIFY(!submenu->property("visible").toBool());
    QVERIFY(menu->property("opened").toBool());
    QCOMPARE(view_->rootObject()->property("chosen").toString(), QString());
    click({490, 390});
    QTRY_VERIFY(!menu->property("visible").toBool());
}

void ControlsTest::keysGoIntoASubmenuAndBack_data()
{
    QTest::addColumn<int>("x");
    QTest::newRow("beside") << 20;
    QTest::newRow("over") << 160;
}

void ControlsTest::keysGoIntoASubmenuAndBack()
{
    QFETCH(int, x);
    loadDropMenu(x);
    auto* menu = object("menu");
    auto* submenu = object("submenu");
    QMetaObject::invokeMethod(menu, "show"); // with no pointer on its rows
    QTRY_VERIFY(menu->property("opened").toBool());
    key(Qt::Key_Down);
    key(Qt::Key_Down);
    key(Qt::Key_Right);
    QTRY_VERIFY(submenu->property("opened").toBool());
    key(Qt::Key_Left);
    QTRY_VERIFY(!submenu->property("visible").toBool());
    QVERIFY(menu->property("opened").toBool());
    QCOMPARE(menu->property("currentIndex").toInt(), 1);
    key(Qt::Key_Right);
    QTRY_VERIFY(submenu->property("opened").toBool());
    key(Qt::Key_Return);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QCOMPARE(view_->rootObject()->property("chosen").toString(), QStringLiteral("Inner"));
}

void ControlsTest::submenuStaysWhileThePointerHeadsForIt()
{
    load(R"(
        GlassBackdrop { id: back; anchors.fill: parent }
        Menu {
            objectName: "menu"
            backdrop: back
            Menu {
                objectName: "tall"; title: "Tall"; backdrop: back
                Repeater { model: 8; MenuItem { text: "Row" } }
            }
            Menu { objectName: "other"; title: "Other"; backdrop: back; MenuItem { text: "Row" } }
            MenuItem { text: "Plain" }
        })");
    auto* menu = object("menu");
    const auto current = [&] { return menu->property("currentIndex").toInt(); };
    const auto open = [&](const char* name) { return object(name)->property("visible").toBool(); };
    QMetaObject::invokeMethod(menu, "popup", Q_ARG(QQuickItem*, view_->rootObject()), Q_ARG(qreal, 20), Q_ARG(qreal, 20));
    QTRY_VERIFY(menu->property("opened").toBool());
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    auto* rows = view_->contentItem();
    auto* tall = showing(rows, "Tall");
    auto* other = showing(rows, "Other");
    auto* plain = showing(rows, "Plain");
    QVERIFY(tall && other && plain);

    // Nothing opens any more once the menu goes away.
    move(at(tall, 0.2));
    QTRY_COMPARE(current(), 0);
    QMetaObject::invokeMethod(menu, "close");
    QTRY_VERIFY(!open("menu"));
    QVERIFY(!open("tall"));
    QMetaObject::invokeMethod(menu, "popup", Q_ARG(QQuickItem*, view_->rootObject()), Q_ARG(qreal, 20), Q_ARG(qreal, 20));
    QTRY_VERIFY(menu->property("opened").toBool());

    // A click opens it as well, and is no choice that would leave it lit.
    move(at(tall, 0.2));
    click(at(tall, 0.3));
    QTRY_VERIFY(object("tall")->property("opened").toBool());
    // Its rows have their places from the next frame on.
    QTRY_VERIFY(object("tall")->property("contentItem").value<QQuickItem*>()->height() > 0);

    // Slantwise to the submenu over the next item.
    move(at(tall, 0.3));
    move(at(other, 0.8));
    QCOMPARE(current(), 0);
    QVERIFY(open("tall"));
    // Where the pointer stays, it was meant.
    QTRY_COMPARE(current(), 1);
    QVERIFY(!open("tall"));
    QTRY_VERIFY(open("other"));

    // Straight to another item.
    move(at(other, 0.3));
    move(at(plain, 0.3));
    QCOMPARE(current(), 2);
    QVERIFY(!open("other"));
    for (auto* row : {tall, other, plain}) {
        QVariant lit;
        for (auto* up = row; up && !lit.isValid(); up = up->parentItem())
            lit = up->property("lit");
        QCOMPARE(lit.toBool(), row == plain);
    }
}

void ControlsTest::pressOutsideOfAMenu_data()
{
    QTest::addColumn<Qt::MouseButton>("button");
    QTest::addColumn<bool>("submenu");
    QTest::addColumn<bool>("shadow");
    QTest::newRow("left") << Qt::LeftButton << false << false;
    QTest::newRow("right") << Qt::RightButton << false << false;
    QTest::newRow("right, with a submenu") << Qt::RightButton << true << false;
    QTest::newRow("right, in the shadow of the menu") << Qt::RightButton << false << true;
}

// It closes the menu and does nothing else, but the right button opens the menu
// of what it is on right away.
void ControlsTest::pressOutsideOfAMenu()
{
    QFETCH(Qt::MouseButton, button);
    QFETCH(bool, submenu);
    QFETCH(bool, shadow);
    load(R"(
        property int presses: 0
        property int chosen: 0
        Item {
            objectName: "one"
            width: 100; height: 60
            T.ContextMenu.menu: Menu {
                objectName: "first"
                Menu { objectName: "inner"; title: "More"; MenuItem { text: "Inside" } }
            }
        }
        Item {
            objectName: "other"
            x: 380; y: 320; width: 100; height: 60
            T.ContextMenu.menu: Menu {
                objectName: "second"
                MenuItem { objectName: "only"; text: "Only"; onTriggered: ++page.chosen }
            }
        }
        MouseArea { anchors.fill: parent; onPressed: ++page.presses; onReleased: ++page.presses })");
    const auto open = [&](const char* menu) { auto* shown = object(menu); return shown && shown->property("opened").toBool(); };
    QTest::mouseClick(view_.get(), Qt::RightButton, {}, at(item("one"), 0.1));
    QTRY_VERIFY(open("first"));
    if (submenu) {
        QTest::keyClick(view_.get(), Qt::Key_Down);
        QTest::keyClick(view_.get(), Qt::Key_Right);
        QTRY_VERIFY(open("inner"));
    }
    if (shadow) { // The system gives the press to the window of the menu.
        auto* first = object("first")->property("contentItem").value<QQuickItem*>()->window();
        QVERIFY(first && first != view_.get());
        const QPoint corner(first->width() - 3, first->height() - 3);
        item("other")->setPosition(view_->mapFromGlobal(first->mapToGlobal(corner)) - QPoint(10, 10));
        QTest::mousePress(first, button, {}, corner);
    } else {
        QTest::mousePress(view_.get(), button, {}, at(item("other"), 0.1));
    }
    QTRY_VERIFY(!object("first")->property("visible").toBool());
    QVERIFY(!open("inner"));
    QCOMPARE(view_->rootObject()->property("presses").toInt(), 0);
    if (button == Qt::LeftButton) {
        QTest::mouseRelease(view_.get(), button, {}, at(item("other"), 0.1));
        QCOMPARE(view_->rootObject()->property("presses").toInt(), 0);
        QVERIFY(!open("second"));
        return;
    }
    // The same press goes on to an item and chooses it.
    QTRY_VERIFY(open("second"));
    auto* only = item("only");
    QTRY_VERIFY(only->height() > 0 && QQuickTest::qWaitForPolish(only->window()));
    for (const double share : {0.4, 0.5})
        QTest::mouseMove(view_.get(), view_->mapFromGlobal(only->mapToGlobal(only->width() * share, only->height() / 2).toPoint()));
    QTest::mouseRelease(view_.get(), button, {}, view_->mapFromGlobal(only->mapToGlobal(only->width() / 2, only->height() / 2).toPoint()));
    QTRY_COMPARE(view_->rootObject()->property("chosen").toInt(), 1);
}

// Qt takes the focus of a menu's item from the window that the menu belongs to.
// That window was left with an item of the menu as the one in focus, and the
// program crashed once the menu was gone.
void ControlsTest::menuInItsOwnWindowLeavesTheFocusWhereItWas()
{
    load(R"(
        Item { objectName: "page"; focus: true }
        Menu {
            objectName: "menu"
            popupType: T.Popup.Window
            MenuItem { objectName: "copy"; text: "Copy" }
            MenuItem { objectName: "paste"; text: "Paste"; enabled: false }
        })");
    auto* page = item("page");
    page->forceActiveFocus();
    auto* menu = object("menu");
    const auto current = [&] { return menu->property("currentIndex").toInt(); };
    // No item has it while the menu's window is the active one.
    const auto left = [&] { return !view_->activeFocusItem() || view_->activeFocusItem() == page; };
    QMetaObject::invokeMethod(menu, "popup", Q_ARG(QQuickItem*, view_->rootObject()), Q_ARG(qreal, 20), Q_ARG(qreal, 20));
    QTRY_VERIFY(menu->property("opened").toBool());
    auto* copy = item("copy");
    QTRY_VERIFY(copy->window() != view_.get());
    QVERIFY(QQuickTest::qWaitForPolish(copy->window()));
    QTest::mouseMove(copy->window(), at(copy, 0.4));
    QTest::mouseMove(copy->window(), at(copy, 0.5));
    QTRY_COMPARE(current(), 0);
    QTest::mouseMove(copy->window(), at(item("paste"), 0.5));
    QTRY_COMPARE(current(), -1);
    QVERIFY(left());
    QTest::keyClick(copy->window(), Qt::Key_Down);
    QCOMPARE(current(), 0);
    QMetaObject::invokeMethod(menu, "close");
    QTRY_VERIFY(!menu->property("visible").toBool());
    QVERIFY(left());
}

// Qt gives all input to a menu whose window stays.
void ControlsTest::choosingInASubmenuClosesBothWindows()
{
    load(R"(
        Menu {
            objectName: "menu"
            popupType: T.Popup.Window
            Menu {
                objectName: "submenu"
                title: "More"
                popupType: T.Popup.Window
                MenuItem { objectName: "copy"; text: "Copy" }
            }
        })");
    auto* menu = object("menu");
    auto* submenu = object("submenu");
    QMetaObject::invokeMethod(menu, "popup", Q_ARG(QQuickItem*, view_->rootObject()), Q_ARG(qreal, 20), Q_ARG(qreal, 20));
    QTRY_VERIFY(menu->property("opened").toBool());
    QMetaObject::invokeMethod(submenu, "open");
    QTRY_VERIFY(submenu->property("opened").toBool());
    auto* copy = item("copy");
    QPointer<QWindow> window = copy->window();
    QVERIFY(window && window != view_.get());
    QVERIFY(QQuickTest::qWaitForPolish(copy->window()));
    QTest::mouseClick(copy->window(), Qt::LeftButton, {}, at(copy, 0.5));
    QTRY_VERIFY(!menu->property("visible").toBool() && !submenu->property("visible").toBool());
    QTRY_VERIFY(!window || !window->isVisible());
}

void ControlsTest::keysPassOverHiddenMenuItems()
{
    load(R"(
        GlassBackdrop { id: back; anchors.fill: parent }
        Menu {
            objectName: "menu"
            backdrop: back
            MenuItem { text: "Hidden"; visible: false }
            MenuItem { text: "First" }
            MenuItem { objectName: "second"; text: "Second" }
            MenuItem { text: "Third" }
        })");
    auto* menu = object("menu");
    const auto current = [&] { return menu->property("currentIndex").toInt(); };
    QMetaObject::invokeMethod(menu, "open");
    QTRY_VERIFY(menu->property("opened").toBool());
    key(Qt::Key_Down);
    QCOMPARE(current(), 1);
    item("second")->setVisible(false);
    key(Qt::Key_Down);
    QCOMPARE(current(), 3);
    item("second")->setVisible(true);
    key(Qt::Key_Up);
    QCOMPARE(current(), 2);
}

void ControlsTest::menuItemIsTriggeredOnce()
{
    load(R"(
        property int count: 0
        GlassBackdrop { id: back; anchors.fill: parent }
        Menu {
            objectName: "menu"
            backdrop: back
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

void ControlsTest::menuOfAButtonGivesTheButtonBack()
{
    load(R"(
        property string chosen
        GlassBackdrop { id: back; anchors.fill: parent }
        ToolGroup {
            objectName: "button"
            backdrop: back
            ToolButton { icon.name: "add" }
            DropMenu {
                objectName: "menu"
                button: button
                backdrop: back
                DropMenuItem { text: "First"; onTriggered: page.chosen += text }
                DropMenuItem { text: "Second"; onTriggered: page.chosen += text }
            }
            id: button
        }
    )");
    auto* menu = object("menu");
    auto* button = qobject_cast<QQuickItem*>(object("button"));
    QMetaObject::invokeMethod(menu, "open");
    QTRY_VERIFY(menu->property("opened").toBool());
    QCOMPARE(button->opacity(), 0.0); // The menu has it now.
    auto* second = showing(view_->contentItem(), "Second");
    QVERIFY(second);
    // Where it is once the menu has come out of the button.
    QTRY_VERIFY(qFuzzyCompare(second->mapToScene({100, 0}).x() - second->mapToScene({0, 0}).x(), 100));
    click(at(second, 0.5));
    QTRY_VERIFY(!menu->property("visible").toBool());
    QCOMPARE(view_->rootObject()->property("chosen").toString(), QStringLiteral("Second"));
    QCOMPARE(button->opacity(), 1.0);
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
    auto* plain = object("menu")->property("background").value<QQuickItem*>()->findChild<QQuickItem*>("plainPanel");
    QVERIFY(plain && plain->isVisible());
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

void ControlsTest::numberFieldEndsWithTheNumberItShows_data()
{
    QTest::addColumn<QByteArray>("typed");
    QTest::addColumn<double>("number");
    QTest::newRow("a number") << QByteArray("200") << 200.0;
    QTest::newRow("a number, then nothing") << QByteArray("200\b\b\b") << 1500.0;
    QTest::newRow("a number, then one too large") << QByteArray("20000") << 5000.0;
}

void ControlsTest::numberFieldEndsWithTheNumberItShows()
{
    QFETCH(const QByteArray, typed);
    QFETCH(const double, number);
    load(R"(
        NumberField { objectName: "field"; maximum: 5000; number: 1500 }
        Item { objectName: "elsewhere"; focus: true })");
    auto* field = item("field");
    QSignalSpy edited(field, SIGNAL(edited(double)));
    field->forceActiveFocus();
    QMetaObject::invokeMethod(field, "selectAll");
    for (const char letter : typed) QTest::keyClick(view_.get(), letter == '\b' ? Qt::Key_Backspace : Qt::Key(letter));
    item("elsewhere")->forceActiveFocus();
    QCOMPARE(field->property("value").toDouble(), number);
    QCOMPARE(edited.last().first().toDouble(), number);
}

void ControlsTest::numberInputsRejectInvalidText_data()
{
    QTest::addColumn<QString>("text");
    QTest::newRow("grouped thousands") << QStringLiteral("1,000");
    QTest::newRow("wrong unit") << QStringLiteral("50MB");
    QTest::newRow("trailing letters") << QStringLiteral("12abc");
    QTest::newRow("scientific") << QStringLiteral("1e3");
    QTest::newRow("decimal in integer") << QStringLiteral("12.5");
}

void ControlsTest::numberInputsRejectInvalidText()
{
    QFETCH(const QString, text);
    load(R"(
        NumberField { objectName: "field"; maximum: 5000; number: 1500; suffix: " KB/s" }
        SpinBox { objectName: "spin"; y: 40; from: 0; to: 5000; value: 1200; suffix: " ms" }
        NumberField { objectName: "decimal"; y: 80; decimals: 1; maximum: 10; number: 1.5 }
        Item { objectName: "elsewhere"; focus: true })");
    const auto pasteText = [&](QQuickItem* control, const QString& input) {
        control->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(control, "selectAll"));
        QKeyEvent event(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier, input);
        QCoreApplication::sendEvent(view_.get(), &event);
    };

    auto* field = item("field");
    QSignalSpy edited(field, SIGNAL(edited(double)));
    pasteText(field, text);
    QCOMPARE(edited.size(), 0);
    item("elsewhere")->forceActiveFocus();
    QCOMPARE(field->property("value").toInt(), 1500);
    QCOMPARE(edited.size(), 0);
    QCOMPARE(field->property("contentItem").value<QQuickItem*>()->property("text").toString(), QStringLiteral("1500 KB/s"));

    pasteText(field, QStringLiteral("  250 KB/s  "));
    QCOMPARE(edited.size(), 1);
    QCOMPARE(edited.last().first().toDouble(), 250.0);
    item("elsewhere")->forceActiveFocus();
    QCOMPARE(field->property("value").toInt(), 250);

    auto* spin = item("spin");
    pasteText(spin, text);
    key(Qt::Key_Return);
    QCOMPARE(spin->property("value").toInt(), 1200);
    QTRY_COMPARE(spin->property("contentItem").value<QQuickItem*>()->property("text").toString(), QStringLiteral("1200 ms"));

    auto* decimal = item("decimal");
    QSignalSpy decEdited(decimal, SIGNAL(edited(double)));
    pasteText(decimal, QStringLiteral(" 2.5 "));
    QCOMPARE(decEdited.size(), 1);
    QCOMPARE(decEdited.last().first().toDouble(), 2.5);
    item("elsewhere")->forceActiveFocus();
    QCOMPARE(decimal->property("value").toInt(), 25);
    decEdited.clear();
    pasteText(decimal, QStringLiteral("2.5px"));
    QCOMPARE(decEdited.size(), 0);
    item("elsewhere")->forceActiveFocus();
    QCOMPARE(decEdited.size(), 0);
    QCOMPARE(decimal->property("value").toInt(), 25);
}

void ControlsTest::textMenuTellsOfItsEdits_data()
{
    QTest::addColumn<QByteArray>("control");
    QTest::addColumn<QString>("entry");
    for (const auto* control : {"TextField", "TextArea"})
        for (const auto* entry : {"Cut", "Paste", "Delete", "Undo"})
            QTest::addRow("%s %s", control, entry) << QByteArray(control) << QString::fromLatin1(entry);
}

// A dialog stores what a field tells it.
void ControlsTest::textMenuTellsOfItsEdits()
{
    QFETCH(const QByteArray, control);
    QFETCH(const QString, entry);
    load(control + R"( { id: field; objectName: "field"; property string told; text: "abc"; onTextEdited: told = text }
        TextMenu { objectName: "menu"; editor: field.editor ?? field })");
    auto* editor = object("menu")->property("editor").value<QQuickItem*>();
    editor->forceActiveFocus();
    QTest::keyClick(view_.get(), Qt::Key_X);
    QVERIFY(QMetaObject::invokeMethod(editor, "selectAll"));
    if (entry == "Paste") QVERIFY(QMetaObject::invokeMethod(editor, "copy"));
    const auto text = [&] { return object("field")->property("text").toString(); };
    const QString before = text();
    if (entry == "Paste") QVERIFY(QMetaObject::invokeMethod(editor, "deselect"));
    const QQmlListReference items(object("menu"), "contentData");
    for (qsizetype index = 0; index < items.count(); ++index)
        if (items.at(index)->property("text").toString() == entry) QMetaObject::invokeMethod(items.at(index), "triggered");
    QVERIFY(text() != before);
    QCOMPARE(object("field")->property("told").toString(), text());
}

void ControlsTest::hintStaysInsideItsField()
{
    load(R"(SearchField { objectName: "field"; width: 90; placeholderText: "Search for a name or an address" })");
    auto* field = item("field");
    const auto parts = field->findChildren<QQuickItem*>();
    const auto hint = std::ranges::find_if(parts, [&](auto* part) { return part->property("text") == field->property("placeholderText"); });
    QVERIFY(hint != parts.end());
    QVERIFY((*hint)->property("contentWidth").toReal() > 0);
    QVERIFY((*hint)->x() + (*hint)->property("contentWidth").toReal() <= field->width());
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
    // Now Escape is for whoever comes next, such as a dialog. So it is when
    // the text cannot be changed.
    const auto escapes = [&] {
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, {});
        QCoreApplication::sendEvent(view_.get(), &escape);
        return !escape.isAccepted();
    };
    QVERIFY(escapes());
    field->setProperty("text", "abc");
    field->setProperty("readOnly", true);
    QVERIFY(escapes());
    QCOMPARE(field->property("text").toString(), "abc");
}

void ControlsTest::textIsSelectedFromWhereTheDragBegan_data()
{
    QTest::addColumn<QByteArray>("content");
    QTest::newRow("field") << QByteArray(R"(TextField { objectName: "text"; width: 300; text: "mmmmmmmmmmmmmm" })");
    QTest::newRow("search") << QByteArray(R"(SearchField { objectName: "text"; width: 300; text: "mmmmmmmmmmmmmm" })");
    QTest::newRow("area") << QByteArray(R"(TextArea { id: area; width: 300; height: 30; text: "mmmmmmmmmmmmmm"
        Component.onCompleted: editor.objectName = "text" })");
}

void ControlsTest::textIsSelectedFromWhereTheDragBegan()
{
    QFETCH(const QByteArray, content);
    load(content);
    auto* text = item("text");
    const auto place = [&](int position) {
        // TextInput leaves out its padding here, TextEdit does not.
        QRectF first, rect;
        QMetaObject::invokeMethod(text, "positionToRectangle", qReturnArg(first), 0);
        QMetaObject::invokeMethod(text, "positionToRectangle", qReturnArg(rect), position);
        const double start = text->property("leftPadding").toDouble();
        return text->mapToScene({start + rect.x() - first.x(), text->height() / 2}).toPoint();
    };
    QTRY_VERIFY(place(6) != place(0)); // the text is laid out
    // Twice: the second time it has the focus and a selection.
    for (const int from : {6, 9}) {
        press(place(from));
        QCOMPARE(text->property("cursorPosition").toInt(), from);
        QCOMPARE(text->property("selectedText").toString(), QString());
        for (const int to : {from + 1, from + 3, 12, 3}) {
            move(place(to));
            QCOMPARE(text->property("selectionStart").toInt(), std::min(from, to));
            QCOMPARE(text->property("selectionEnd").toInt(), std::max(from, to));
        }
        release(place(3));
        QCOMPARE(text->property("selectionStart").toInt(), 3);
        QCOMPARE(text->property("selectionEnd").toInt(), from);
    }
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

void ControlsTest::clicksInARowSelectAWordAndAll()
{
    load(R"(TextField { objectName: "text"; x: 20; y: 20; width: 300; text: "one two three" })");
    auto* text = item("text");
    QRectF rect;
    QMetaObject::invokeMethod(text, "positionToRectangle", qReturnArg(rect), 5);
    const QPoint at = text->mapToScene({text->property("leftPadding").toDouble() + rect.x() + 1, 10}).toPoint();
    const auto selected = [&] { return text->property("selectedText").toString(); };
    click(at);
    QCOMPARE(selected(), QString());
    click(at);
    QCOMPARE(selected(), QStringLiteral("two"));
    click(at);
    QCOMPARE(selected(), QStringLiteral("one two three"));
    click(at);
    QCOMPARE(selected(), QString());
}

void ControlsTest::dragAfterClicksInARowGoesByWordsAndParagraphs_data()
{
    QTest::addColumn<int>("clicks");
    QTest::addColumn<int>("to");
    QTest::addColumn<QString>("selected");
    QTest::newRow("word") << 2 << 13 << "five";
    QTest::newRow("on over words") << 2 << 20 << "five six";
    QTest::newRow("back over words") << 2 << 10 << "four five";
    QTest::newRow("paragraph") << 3 << 13 << "four five six";
    QTest::newRow("back over paragraphs") << 3 << 1 << "one two\nfour five six";
    QTest::newRow("on over paragraphs") << 3 << 24 << "four five six\nseven";
}

void ControlsTest::dragAfterClicksInARowGoesByWordsAndParagraphs()
{
    QFETCH(const int, clicks);
    QFETCH(const int, to);
    load(R"(TextArea { id: area; width: 300; height: 200; text: "one two\nfour five six\nseven"
        Component.onCompleted: editor.objectName = "text" })");
    auto* text = item("text");
    const auto place = [&](int position) {
        QRectF rect;
        QMetaObject::invokeMethod(text, "positionToRectangle", qReturnArg(rect), position);
        return text->mapToScene(rect.center()).toPoint();
    };
    QTRY_VERIFY(place(5) != place(0));
    for (int count = 1; count < clicks; ++count) click(place(14));
    press(place(14));
    move(place(to));
    release(place(to));
    QTEST(text->property("selectedText").toString().replace(QChar::ParagraphSeparator, u'\n'), "selected");
}

void ControlsTest::toolTipIsOpaqueWhenItComesBackWhileItFades()
{
    load(R"(Item { ToolTip { objectName: "tip"; delay: 0; text: "Tip" } })");
    QObject* tip = object("tip");
    tip->setProperty("visible", true);
    QTRY_VERIFY(tip->property("opened").toBool());
    tip->setProperty("visible", false);
    QTRY_VERIFY(tip->property("opacity").toDouble() < 0.9);
    tip->setProperty("visible", true);
    QTRY_VERIFY(tip->property("opened").toBool());
    QCOMPARE(tip->property("opacity").toDouble(), 1.0);
}

// The one before is still fading then.
void ControlsTest::scrollBarTakesThePointerOnlyFromItsKnobOn()
{
    load(R"(
        property int clicks: 0
        Flickable {
            objectName: "list"
            anchors.fill: parent
            contentHeight: 2000
            MouseArea { objectName: "content"; width: 500; height: 2000; hoverEnabled: true; onClicked: clicks += 1 }
            T.ScrollBar.vertical: ScrollBar { objectName: "bar" }
        })");
    const auto clicks = [&] { return view_->rootObject()->property("clicks").toInt(); };
    auto* bar = item("bar");
    auto* knob = bar->property("contentItem").value<QQuickItem*>();
    const QPoint edge(int(view_->width()) - 6, 300);
    QTRY_VERIFY(!knob->isVisible());
    QTest::mouseMove(view_.get(), {100, 300});
    QVERIFY(!knob->isVisible());
    // In its strip it shows, and what lies below has the pointer nevertheless.
    QTest::mouseMove(view_.get(), edge);
    QTRY_VERIFY(knob->isVisible());
    QVERIFY(object("content")->property("containsMouse").toBool());
    click(edge);
    QCOMPARE(clicks(), 1);
    QCOMPARE(object("list")->property("contentY").toDouble(), 0.0);
    // On the knob it gets wide, and all of the strip is its own.
    const double narrow = knob->width();
    QTest::mouseMove(view_.get(), at(knob, 0.5));
    QTRY_VERIFY(knob->width() > narrow);
    click(edge);
    QCOMPARE(clicks(), 1);
    QTRY_VERIFY(object("list")->property("contentY").toDouble() > 0);
    // Until the pointer has left and it is gone.
    QTest::mouseMove(view_.get(), {100, 300});
    QTRY_VERIFY(!knob->isVisible());
    QTest::mouseMove(view_.get(), {edge.x(), 390});
    QTRY_VERIFY(knob->isVisible());
    click({edge.x(), 390});
    QCOMPARE(clicks(), 2);
}

void ControlsTest::progressBarEndsAtTheLatestValue()
{
    load(R"(ProgressBar { objectName: "bar"; width: 200; value: 0.2 })");
    auto* bar = item("bar");
    QCOMPARE(bar->property("shownPosition").toDouble(), 0.2);
    // The second comes while it is still on its way to the first.
    bar->setProperty("value", 0.9);
    bar->setProperty("value", 0.4);
    QTRY_COMPARE(bar->property("shownPosition").toDouble(), 0.4);
}

void ControlsTest::onlyTheLatestToolTipIsSeen()
{
    load(R"(Item {
        ToolTip { objectName: "first"; delay: 0; text: "First" }
        ToolTip { objectName: "second"; delay: 0; text: "Second" }
    })");
    auto* first = object("first");
    auto* second = object("second");
    const auto seen = [](QObject* tip) { return tip->property("visible").toBool() && tip->property("contentItem").value<QQuickItem*>()->isVisible(); };
    first->setProperty("visible", true);
    QTRY_VERIFY(seen(first));
    first->setProperty("visible", false);
    second->setProperty("visible", true);
    QTRY_VERIFY(seen(second));
    QVERIFY(!seen(first));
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

void ControlsTest::pointerOverAWindowButtonShowsTheSignsOfAll()
{
    load("WindowButtons { objectName: 'buttons'; x: 100; y: 100 }");
    const auto signs = [&] {
        double least = 1, most = 0;
        for (const auto* name : {"close", "minimize", "maximize"}) {
            const double shown = item(name)->property("signOpacity").toDouble();
            least = std::min(least, shown);
            most = std::max(most, shown);
        }
        return std::pair(least, most);
    };
    move({10, 10});
    QTRY_COMPARE(signs(), std::pair(0.0, 0.0));
    move(at(item("minimize"), 0.5));
    QTRY_COMPARE(signs(), std::pair(1.0, 1.0));
    move({10, 10});
    QTRY_COMPARE(signs(), std::pair(0.0, 0.0));
    // The window reports the pointer over this one, which gets no events then.
    item("maximize")->setProperty("hovered", true);
    QTRY_COMPARE(signs(), std::pair(1.0, 1.0));
}

void ControlsTest::windowButtonActsWhereItIsReleased()
{
    load("WindowButtons { objectName: 'buttons'; x: 100; y: 100 }");
    QSignalSpy closed(object("buttons"), SIGNAL(closeRequested()));
    const QPoint middle = at(item("close"), 0.5);
    press(middle);
    move(middle + QPoint(0, 60));
    release(middle + QPoint(0, 60));
    QCOMPARE(closed.count(), 0);
    press(middle);
    move(middle + QPoint(0, 60));
    move(middle);
    release(middle);
    QCOMPARE(closed.count(), 1);
}

void ControlsTest::whatHasABarFollowsAWheelHoweverFastItTurns()
{
    // With what the user has set, the list could be too short for so many turns.
    constexpr int lines = 3;
    QStyleHints* hints = QGuiApplication::styleHints();
    const auto restore = qScopeGuard([hints, before = hints->wheelScrollLines()] { hints->setWheelScrollLines(before); });
    hints->setWheelScrollLines(lines);
    load(R"(
    ListView {
        objectName: "list"
        width: 200; height: 300
        boundsBehavior: Flickable.StopAtBounds
        model: 2000
        delegate: Item { width: 200; height: 20 }
        T.ScrollBar.vertical: ScrollBar {}
    })");
    auto* list = item("list");
    const auto place = [&] { return list->property("contentY").toDouble(); };
    for (int i = 0; i < 60; ++i)
        QTest::wheelEvent(view_.get(), QPointF(100, 100), {0, -120});
    QTRY_COMPARE(place(), 60 * lines * 100 / 3.0);
    QTest::wheelEvent(view_.get(), QPointF(100, 100), {0, 120});
    QTRY_COMPARE(place(), 59 * lines * 100 / 3.0);
}

void ControlsTest::aWheelGoesOnOutsideWhatCannotScrollFurther()
{
    load(R"(
    Flickable {
        objectName: "outer"
        width: 200; height: 300; contentHeight: 3000
        T.ScrollBar.vertical: ScrollBar {}
        Flickable {
            objectName: "inner"
            width: 200; height: 200; contentHeight: 220
            T.ScrollBar.vertical: ScrollBar {}
        }
    })");
    QTest::wheelEvent(view_.get(), QPointF(100, 100), {0, -120});
    QTRY_COMPARE(item("inner")->property("contentY").toDouble(), 20.0);
    QCOMPARE(item("outer")->property("contentY").toDouble(), 0.0);
    QTRY_VERIFY([&] {
        QTest::wheelEvent(view_.get(), QPointF(100, 100), {0, -120});
        return item("outer")->property("contentY").toDouble() > 0;
    }());
}

namespace {
const QByteArray sampleTable = R"(
    Table {
        objectName: "table"
        width: 420; height: 200
        sortRole: "name"
        property string log
        columns: [
            TableColumn { title: "Name"; role: "name"; width: 150 },
            TableColumn { title: "Size"; role: "size"; width: 100; minimumWidth: 60 },
            TableColumn { title: "Kind"; role: "kind"; width: 100 },
            TableColumn { title: "Hidden"; role: "hidden"; shown: false }
        ]
        model: [{name: "a", size: 1, kind: "x"}, {name: "b", size: 2, kind: "y"}, {name: "c", size: 3, kind: "z"}]
        onActivated: index => log += "open " + index + ";"
        onSortRequested: (role, descending) => log += role + " " + descending + ";"
    })";
}

void ControlsTest::tableSelectsActivatesAndSorts()
{
    load(sampleTable);
    auto* table = item("table");
    const auto log = [&] { return table->property("log").toString(); };
    const auto current = [&] { return table->property("currentIndex").toInt(); };
    QVERIFY(!showing(table, "Hidden"));
    QCOMPARE(current(), -1);

    click(at(showing(table, "b"), 0.5));
    QCOMPARE(current(), 1);
    QCOMPARE(log(), QString());
    key(Qt::Key_Return);
    key(Qt::Key_End);
    QCOMPARE(current(), 2);
    key(Qt::Key_Up);
    key(Qt::Key_Up);
    key(Qt::Key_Up);
    QCOMPARE(current(), 0);
    QTest::mouseDClick(view_.get(), Qt::LeftButton, {}, at(showing(table, "z"), 0.5));
    QCOMPARE(log(), "open 1;open 2;");

    // Its own column turns round, another one starts from the beginning.
    table->setProperty("log", "");
    click(at(showing(table, "Name"), 0.5));
    click(at(showing(table, "Size"), 0.5));
    QCOMPARE(log(), "name true;size false;");
}

// Several rows are selected as in a file manager: a press on one of them must
// not lose the others, as they may be about to be dragged.
void ControlsTest::tableLeavesTheSelectionToItsModel()
{
    load(R"(
        Table {
            objectName: "table"
            width: 400; height: 300
            property string log
            columns: TableColumn { role: "name" }
            model: ["a", "b", "c", "d"].map((name, index) => ({ name: name, chosen: index === 1 || index === 2 }))
            selectedRole: "chosen"
            draggable: true
            findsTyped: true
            onSelectionRequested: (index, modifiers) => log += index + (modifiers === Qt.ShiftModifier ? "+shift" : modifiers === Qt.ControlModifier ? "+ctrl" : "") + ";"
            onDragStarted: index => log += "drag " + index + ";"
            onTyped: text => log += text + ";"
        })");
    auto* table = item("table");
    const auto log = [&] {
        const auto text = table->property("log").toString();
        table->setProperty("log", "");
        return text;
    };
    const auto row = [&](const char* name) { return at(showing(table, QLatin1String(name)), 0.5); };
    click(row("a"));
    QCOMPARE(log(), "0;");
    QTest::mouseClick(view_.get(), Qt::LeftButton, Qt::ControlModifier, row("d"));
    QTest::mouseClick(view_.get(), Qt::LeftButton, Qt::ShiftModifier, row("c"));
    QCOMPARE(log(), "3+ctrl;2+shift;");

    press(row("b"));
    QCOMPARE(log(), QString());
    release(row("b"));
    QCOMPARE(log(), "1;");
    press(row("b"));
    move(row("b") + QPoint(40, 0));
    move(row("b") + QPoint(80, 0));
    release(row("b") + QPoint(80, 0));
    QCOMPARE(log(), "drag 1;");
    QTest::mouseClick(view_.get(), Qt::RightButton, {}, row("c"));
    QCOMPARE(log(), QString());

    click({200, 280}); // Below the rows.
    QCOMPARE(log(), "-1;");
    key(Qt::Key_C);
    key(Qt::Key_Space);
    QCOMPARE(log(), "c;c ;");
}

void ControlsTest::linesOfTheTableChangeTheWidthsBesideThem()
{
    load(sampleTable);
    auto* table = item("table");
    const auto width = [&](const char* role) { return named(table, QStringLiteral("TableHeading/") + QLatin1String(role))->width(); };
    // Total user widths (350) < available width (400): excess goes to the first column.
    QCOMPARE(width("name"), 200);
    QCOMPARE(width("size"), 100);
    QCOMPARE(width("kind"), 100);
    QCOMPARE(table->property("contentWidth").toDouble(), 420.0);

    // Widening the table gives extra room only to the first column.
    table->setWidth(520);
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    QCOMPARE(width("name"), 300);
    QCOMPARE(width("size"), 100);
    QCOMPARE(width("kind"), 100);

    // Dragging Name's right divider wider keeps other columns unchanged and enables horizontal scroll.
    const auto drag = [&](const char* divider, int by) {
        const QPoint from = at(named(table, QStringLiteral("TableLine/") + QLatin1String(divider)), 0.5);
        press(from);
        move(from + QPoint(by / 2, 0));
        move(from + QPoint(by, 0));
        release(from + QPoint(by, 0));
    };
    drag("size", 40);
    QCOMPARE(width("name"), 340);
    QCOMPARE(width("size"), 100);
    QCOMPARE(width("kind"), 100);
    QVERIFY(table->property("contentWidth").toDouble() > table->width());

    // Narrowing the table never squishes user column widths.
    table->setWidth(300);
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    QCOMPARE(width("name"), 340);
    QCOMPARE(width("size"), 100);
    QCOMPARE(width("kind"), 100);
    QVERIFY(table->property("contentWidth").toDouble() > 300);

    // Dragging Size narrower clamps to its minimumWidth without altering other columns.
    table->setWidth(600);
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    drag("kind", -80);
    QCOMPARE(width("size"), 60);
    QCOMPARE(width("kind"), 100);
}

// They are seen there, blurred, but the bar and the header are what one means.
void ControlsTest::rowsUnderTheBarAreNotForThePointer()
{
    load(R"(
        Toolbar { id: bar; objectName: "bar"; width: 420; title: "Title" }
        Table {
            objectName: "table"
            bar: bar
            y: bar.height; width: 420; height: 200
            property string log
            columns: TableColumn { title: "Name"; role: "name"; width: 150 }
            model: Array.from({length: 40}, (none, index) => ({name: "row " + index}))
            onSelectionRequested: index => log += index + ";"
            onSortRequested: log += "sort;"
        }
        Table { bar: bar; y: bar.height; width: 420; height: 200; visible: false })");
    auto* table = item("table");
    const auto log = [&] {
        const QString text = table->property("log").toString();
        table->setProperty("log", "");
        return text;
    };
    item("bar")->property("view").value<QQuickItem*>()->setProperty("contentY", 300);
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    click(at(item("bar"), 0.5));
    QCOMPARE(log(), QString());
    const QPoint header = table->mapToScene({200, 10}).toPoint();
    click(header);
    QCOMPARE(log(), "sort;");
    click(header + QPoint(0, 60));
    QVERIFY(!log().isEmpty());
    table->setEnabled(false);
    click(header);
    QCOMPARE(log(), QString());
}

// Each button can be pressed, however narrow the bar is.
void ControlsTest::whatAToolbarHasNoRoomForIsInItsMenu()
{
    load(R"(
        Toolbar {
            objectName: "bar"; width: 600; title: "Title"
            ToolGroup {
                ToolButton { objectName: "first"; tip: "First"; icon.name: "add" }
                ToolButton { objectName: "second"; tip: "Second"; icon.name: "trash"; onClicked: choices.popup(bar) }
                ToolButton { objectName: "third"; tip: "Third"; icon.name: "edit"; wanted: false }
            }
            id: bar
            Menu { id: choices; objectName: "choices"; MenuItem { text: "One" } }
        })");
    auto* bar = item("bar");
    QVERIFY(item("second")->isVisible());
    QVERIFY(!item("ToolbarMore")->isVisible());

    bar->setWidth(130);
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    QVERIFY(!item("second")->isVisible());
    click(at(item("ToolbarMore"), 0.5));
    auto* menu = item("bar")->findChild<QObject*>("ToolbarMoreMenu");
    QTRY_VERIFY(menu->property("opened").toBool());
    QCOMPARE(menu->property("count").toInt(), 2);
    QTest::keyClick(view_.get(), Qt::Key_Down);
    QTest::keyClick(view_.get(), Qt::Key_Down);
    QTest::keyClick(view_.get(), Qt::Key_Return);
    // It opens a menu of its own.
    auto* choices = bar->findChild<QObject*>("choices");
    QTRY_VERIFY(choices->property("opened").toBool());
    QTRY_VERIFY(!menu->property("visible").toBool());
    QVERIFY(choices->property("opened").toBool());
}

void ControlsTest::symbolHandlesLogosAndImageUrls()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral("There is no symbol")));
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString picturePath = directory.filePath(QStringLiteral("icon.png"));
    QImage picture(4, 4, QImage::Format_ARGB32);
    picture.fill(Qt::transparent);
    QVERIFY(picture.save(picturePath));
    const QString pictureUrl = QUrl::fromLocalFile(picturePath).toString();

    load(QByteArray(R"(
        readonly property bool providerAllowed: SymbolSet.isImage("image://file-icons/file/x")
        readonly property bool localAllowed: SymbolSet.isImage("file:///C:/icon.png")
        readonly property bool uncRefused: SymbolSet.isImage("file://server/share/icon.png")
        readonly property bool remoteRefused: SymbolSet.isImage("https://example.com/icon.png")
        readonly property bool missingLogoKnown: SymbolSet.has("os/synology")
        Symbol { objectName: "ubuntu"; name: "os/ubuntu"; shaded: true }
        Symbol { objectName: "linux"; name: "os/linux" }
        Symbol { objectName: "windows"; name: "os/windows"; shaded: true }
        Symbol { objectName: "macos"; name: "os/macos" }
        Symbol { objectName: "android"; name: "os/android" }
        Symbol { objectName: "terminal"; name: "terminal"; shaded: true }
        Symbol { objectName: "picture"; name: ")") + pictureUrl.toUtf8() + R"("; shaded: true }
    )");

    auto* root = view_->rootObject();
    QVERIFY(root->property("providerAllowed").toBool());
    QVERIFY(root->property("localAllowed").toBool());
    QVERIFY(!root->property("uncRefused").toBool());
    QVERIFY(!root->property("remoteRefused").toBool());
    QVERIFY(!root->property("missingLogoKnown").toBool());

    const auto activeLoaders = [](QQuickItem* symbol) {
        int count = 0;
        for (QQuickItem* child : symbol->childItems())
            if (child->inherits("QQuickLoader") && child->property("active").toBool()) ++count;
        return count;
    };

    for (const char* name : {"ubuntu", "linux"}) {
        auto* symbol = item(name);
        QVERIFY(symbol);
        QVERIFY(symbol->property("isLogo").toBool());
        QVERIFY(!symbol->property("isImage").toBool());
        QVERIFY(symbol->property("fromLogoFont").toBool());
        QVERIFY(!symbol->property("character").toString().isEmpty());
        QCOMPARE(activeLoaders(symbol), 0);
    }
    for (const char* name : {"windows", "macos", "android"}) {
        auto* symbol = item(name);
        QVERIFY(symbol);
        QVERIFY(symbol->property("isLogo").toBool());
        QVERIFY(!symbol->property("isImage").toBool());
        QVERIFY(!symbol->property("fromLogoFont").toBool());
        QVERIFY(!symbol->property("character").toString().isEmpty());
        QCOMPARE(activeLoaders(symbol), 0);
    }

    auto* terminal = item("terminal");
    QVERIFY(terminal && !terminal->property("isLogo").toBool() && !terminal->property("isImage").toBool());
    QCOMPARE(activeLoaders(terminal), 1);

    auto* pictureSymbol = item("picture");
    QVERIFY(pictureSymbol && pictureSymbol->property("isImage").toBool() && !pictureSymbol->property("isLogo").toBool());
    QCOMPARE(activeLoaders(pictureSymbol), 1);
}

void ControlsTest::contextMenu_placesAtPointerEdgeAndKeyboardFocus()
{
    // Pure pointer placement flips away from screen edges and clamps inside bounds.
    const QRectF bounds(10, 10, 480, 380);
    const QSizeF menuSize(140, 100);
    QCOMPARE(glass_ui::placeMenuAtPoint({100, 100}, menuSize, bounds), QPointF(100, 100));
    QCOMPARE(glass_ui::placeMenuAtPoint({460, 100}, menuSize, bounds), QPointF(320, 100));
    QCOMPARE(glass_ui::placeMenuAtPoint({100, 360}, menuSize, bounds), QPointF(100, 260));
    QCOMPARE(glass_ui::placeMenuAtPoint({460, 360}, menuSize, bounds), QPointF(320, 260));
    const QPointF oversize = glass_ui::placeMenuAtPoint({200, 200}, {600, 500}, bounds);
    QCOMPARE(oversize, bounds.topLeft());

    // Shared ContextMenu entry on TextField (pointer away from caret keeps selection)
    // and on a generic item near the edge / keyboard-focused list item.
    load(R"(
        GlassBackdrop { id: back; anchors.fill: parent }
        TextField {
            id: field
            objectName: "field"
            x: 20; y: 20; width: 420
            text: "hello world from a wide text field"
        }
        Item {
            id: corner
            objectName: "corner"
            x: 340; y: 260; width: 150; height: 130
            ContextMenu.menu: Menu {
                id: cornerMenu
                objectName: "cornerMenu"
                backdrop: back
                MenuItem { text: "First option" }
                MenuItem { text: "Second option" }
                MenuItem { text: "Third option" }
            }
        }
        ListView {
            id: list
            objectName: "list"
            x: 20; y: 120; width: 180; height: 120
            clip: true
            focus: false
            model: 20
            currentIndex: 12
            delegate: Item {
                required property int index
                width: 180; height: 24
                Text { text: "Row " + parent.index }
            }
            ContextMenu.menu: Menu {
                id: listMenu
                objectName: "listMenu"
                backdrop: back
                MenuItem { text: "Inspect row" }
            }
        }
    )");

    auto* field = item("field");
    field->forceActiveFocus();
    QVERIFY(QMetaObject::invokeMethod(field, "select", Q_ARG(int, 0), Q_ARG(int, 5)));
    QCOMPARE(field->property("selectedText").toString(), QStringLiteral("hello"));

    // Right-click near the far right end of the text field, far from the caret at index 0.
    const QPoint clickPoint = field->mapToScene({field->width() - 20, field->height() / 2}).toPoint();
    QContextMenuEvent mouseOnField(QContextMenuEvent::Mouse, clickPoint, view_->mapToGlobal(clickPoint));
    QCoreApplication::sendEvent(view_.get(), &mouseOnField);
    QQuickWindow* textMenuWin = nullptr;
    QTRY_VERIFY(([&] {
        for (QWindow* w : QGuiApplication::topLevelWindows())
            if (w->isVisible() && w->transientParent() == view_.get() && w->type() == Qt::Popup)
                return (textMenuWin = qobject_cast<QQuickWindow*>(w)) != nullptr;
        return false;
    })());
    QVERIFY(QTest::qWaitForWindowExposed(textMenuWin));
    QCOMPARE(field->property("selectedText").toString(), QStringLiteral("hello"));
    const int globalClickX = view_->mapToGlobal(clickPoint).x();
    const int caretGlobalX = view_->mapToGlobal(field->mapToScene({10, 10}).toPoint()).x();
    // Opened near the pointer rather than near the caret at the left edge.
    const QRect textMenuRect(textMenuWin->position(), textMenuWin->size());
    QVERIFY(std::abs(textMenuRect.center().x() - globalClickX) < std::abs(textMenuRect.center().x() - caretGlobalX));
    QTest::keyClick(textMenuWin, Qt::Key_Escape);
    QTRY_VERIFY(!textMenuWin->isVisible());

    // Near the bottom-right corner of the window, an overlay menu stays inside bounds.
    const QPoint edgeClick(485, 385);
    QContextMenuEvent mouseOnCorner(QContextMenuEvent::Mouse, edgeClick, view_->mapToGlobal(edgeClick));
    QCoreApplication::sendEvent(view_.get(), &mouseOnCorner);
    auto* cornerMenu = object("cornerMenu");
    QTRY_VERIFY(cornerMenu->property("opened").toBool());
    auto* cornerContent = cornerMenu->property("contentItem").value<QQuickItem*>();
    QVERIFY(cornerContent);
    QTRY_VERIFY(cornerContent->height() > 0 && QQuickTest::qWaitForPolish(view_.get()));
    auto* cornerPopup = cornerContent->parentItem();
    QVERIFY(cornerPopup);
    const QRectF placed = cornerPopup->mapRectToScene({0, 0, cornerPopup->width(), cornerPopup->height()});
    QVERIFY(QRectF(QPointF(), view_->size()).contains(placed));
    QVERIFY(placed.right() <= edgeClick.x() + 1);
    QVERIFY(placed.bottom() <= edgeClick.y() + 1);
    QMetaObject::invokeMethod(cornerMenu, "close");
    QTRY_VERIFY(!cornerMenu->property("visible").toBool());

    // Keyboard open on a scrolled ListView scrolls the current item into view and anchors at it.
    view_->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(view_.get()));
    auto* list = item("list");
    list->setProperty("contentY", 0.0);
    QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    list->forceActiveFocus();
    QTRY_VERIFY(view_->activeFocusItem() != nullptr);
    QContextMenuEvent keyOnList(QContextMenuEvent::Keyboard, QPoint(0, 0), view_->mapToGlobal(QPoint(0, 0)));
    QCoreApplication::sendEvent(view_.get(), &keyOnList);
    auto* listMenu = object("listMenu");
    QTRY_VERIFY(listMenu->property("opened").toBool());
    auto* currentItem = list->property("currentItem").value<QQuickItem*>();
    QVERIFY(currentItem);
    const QRectF listRect = list->mapRectToScene({0, 0, list->width(), list->height()});
    const QRectF rowRect = currentItem->mapRectToScene({0, 0, currentItem->width(), currentItem->height()});
    QVERIFY(listRect.intersects(rowRect));
    auto* listMenuItem = listMenu->property("contentItem").value<QQuickItem*>();
    QVERIFY(listMenuItem);
    QTRY_VERIFY(listMenuItem->height() > 0 && QQuickTest::qWaitForPolish(view_.get()));
    auto* listMenuPopup = listMenuItem->parentItem();
    QVERIFY(listMenuPopup);
    const QRectF listMenuRect = listMenuPopup->mapRectToScene({0, 0, listMenuPopup->width(), listMenuPopup->height()});
    QVERIFY(QRectF(QPointF(), view_->size()).contains(listMenuRect));
    QVERIFY(std::abs(listMenuRect.left() - rowRect.left()) < 20);
}

void ControlsTest::popover_reopeningWhileClosingContinuesWithoutJumpingToZero()
{
    load(R"(
        Button {
            objectName: "button"; x: 100; y: 40; width: 60
            Popover {
                objectName: "popover"
                contentItem: Item { implicitWidth: 160; implicitHeight: 80 }
            }
        }
    )");
    auto* popover = object("popover");
    QMetaObject::invokeMethod(popover, "open");
    QTRY_VERIFY(popover->property("opened").toBool());
    QTRY_VERIFY(popover->property("opacity").toDouble() > 0.95);

    QMetaObject::invokeMethod(popover, "close");
    QTRY_VERIFY(popover->property("opacity").toDouble() < 0.95 && popover->property("opacity").toDouble() > 0.1);
    const double mid = popover->property("opacity").toDouble();
    QMetaObject::invokeMethod(popover, "open");
    double minimum = std::min(mid, popover->property("opacity").toDouble());
    for (int step = 0; step < 30 && !popover->property("opened").toBool(); ++step) {
        minimum = std::min(minimum, popover->property("opacity").toDouble());
        QTest::qWait(10);
    }
    QTRY_VERIFY(popover->property("opened").toBool());
    QTRY_VERIFY(popover->property("opacity").toDouble() > 0.95);
    QVERIFY(minimum > 0.05);
}

void ControlsTest::dropSubmenu_closesAndKeepsParentSelectionWhenWindowShrinks()
{
    loadDropMenu(20);
    click(at(item("button"), 0.5));
    auto* menu = object("menu");
    auto* submenu = object("submenu");
    QTRY_VERIFY(menu->property("opened").toBool());
    QQuickItem* more = nullptr;
    QTRY_VERIFY((more = grown(view_->contentItem(), "More")));
    click(at(more, 0.5));
    QTRY_VERIFY(submenu->property("opened").toBool());
    QCOMPARE(submenu->property("over").toBool(), false);
    QCOMPARE(menu->property("currentIndex").toInt(), 1);

    // Narrow the window so side-by-side placement no longer fits.
    view_->resize(260, 400);
    view_->rootObject()->setWidth(260);
    QTRY_VERIFY(!submenu->property("visible").toBool());
    QVERIFY(menu->property("opened").toBool());
    QCOMPARE(menu->property("currentIndex").toInt(), 1);
}

QTEST_MAIN(ControlsTest)
#include "controls_test.moc"
