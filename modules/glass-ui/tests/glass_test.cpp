// SPDX-License-Identifier: MIT
#include "items/menu_morph.hpp"
#include "motion/animation_pace.hpp"

#include <QImage>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QScopeGuard>
#include <QTest>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <glass_ui/glass_ui.hpp>

// Glass changes the tones of what is behind it, so these tests only ask which
// color is behind.
class GlassTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();
    void showsWhatChangesBehind();
    void showsWhatIsBehindItsNewPlace_data();
    void showsWhatIsBehindItsNewPlace();
    void liesOverOtherGlass();
    void showsTheVeilOverItsBackdrop();
    void brightnessChangesGlassWithoutAPress();
    void letsThroughWhatItsBackdropDoesNotCover();
    void replacesWhatIsBelowAlsoWhereItIsClear();
    void backdropIsOnlyUsedByVisibleGlass();
    void groupDrawsItsMembersWhereTheyAre();
    void groupUsesTheBackdropWhileAMemberIsSeen();
    void groupTakesNoMoreThanItCanDraw();
    void groupOutlivesItsMembersAndTheBackdrop();
    void movesToAnotherWindow();
    void atRestDrawsNothing();
    void fadesInAlsoWithoutFrames();
    void menuGivesItsButtonBackAsItIs();
    void symbolLiesInTheMiddle_data();
    void symbolLiesInTheMiddle();

private:
    void load(const QByteArray& content);
    QQuickItem* item(const char* name) const { return view_->rootObject()->findChild<QQuickItem*>(QLatin1String(name)); }
    static bool isRed(const QColor& color) { return color.red() > color.blue() + 40; }
    static bool isBlue(const QColor& color) { return color.blue() > color.red() + 40; }
    static QColor at(QQuickWindow* window, const QPoint& point)
    {
        const QImage image = window->grabWindow();
        return image.pixelColor((QPointF(point) * image.devicePixelRatio()).toPoint());
    }

    std::unique_ptr<QQmlEngine> engine_;
    std::unique_ptr<QQuickView> view_;
};

void GlassTest::initTestCase()
{
    // Keep scene-graph animation steps at fixed frame intervals so slow GPU
    // readbacks in grabWindow() under parallel test load never trip Qt's
    // QSGDefaultAnimationDriver into wall-clock jumps across handoff.
    qputenv("QSG_FIXED_ANIMATION_STEP", "1");
    glass_ui::registerModule();
}

void GlassTest::init()
{
    engine_ = std::make_unique<QQmlEngine>();
    // The test environment asks for less motion, which is part of what is tested here.
    engine_->singletonInstance<QObject*>("GlassUi", "GlassTheme")->setProperty("reduceMotion", false);
    view_ = std::make_unique<QQuickView>(engine_.get(), nullptr);
    view_->resize(400, 200);
    view_->show();
    QVERIFY(QTest::qWaitForWindowExposed(view_.get()));
}

void GlassTest::cleanup()
{
    view_.reset();
    engine_.reset();
}

// Red on the left half, blue on the right one.
void GlassTest::load(const QByteArray& content)
{
    QQmlComponent component(engine_.get());
    component.setData(R"(
import QtQuick
import GlassUi
Item {
    width: 400; height: 200
    GlassBackdrop {
        id: scenery
        objectName: "scenery"
        anchors.fill: parent
        Rectangle { objectName: "left"; width: 200; height: 200; color: "red" }
        Rectangle { objectName: "right"; x: 200; width: 200; height: 200; color: "blue" }
    }
)" + content + "\n}", QUrl());
    auto* root = component.create();
    QVERIFY2(root, qPrintable(component.errorString()));
    view_->setContent(QUrl(), nullptr, root);
}

void GlassTest::showsWhatChangesBehind()
{
    load("Glass { x: 50; y: 50; width: 100; height: 100; radius: 20; backdrop: scenery }");
    QVERIFY(isRed(at(view_.get(), {100, 100})));
    item("left")->setProperty("color", QColor(Qt::blue));
    QVERIFY(isBlue(at(view_.get(), {100, 100})));
}

void GlassTest::showsWhatIsBehindItsNewPlace_data()
{
    QTest::addColumn<QByteArray>("moved");
    QTest::newRow("itself") << QByteArray("glass");
    QTest::newRow("with what it is in") << QByteArray("panel");
}

void GlassTest::showsWhatIsBehindItsNewPlace()
{
    QFETCH(QByteArray, moved);
    load("Item { objectName: 'panel'; width: 100; height: 100; Glass { objectName: 'glass'; y: 50; width: 100; height: 100; backdrop: scenery } }");
    QVERIFY(isRed(at(view_.get(), {50, 100})));
    item(moved)->setX(300);
    QVERIFY(isBlue(at(view_.get(), {350, 100})));
}

void GlassTest::liesOverOtherGlass()
{
    load(R"(
    GlassBackdrop {
        id: panel
        anchors.fill: parent
        Glass { x: 20; y: 20; width: 160; height: 160; radius: 20; backdrop: scenery }
    }
    Glass { x: 60; y: 60; width: 80; height: 80; radius: 20; backdrop: panel })");
    QVERIFY(isRed(at(view_.get(), {100, 100})));
    // Reaches the upper glass through the lower one.
    item("left")->setProperty("color", QColor(Qt::blue));
    QVERIFY(isBlue(at(view_.get(), {100, 100})));
}

void GlassTest::showsTheVeilOverItsBackdrop()
{
    load("Glass { objectName: 'glass'; x: 50; y: 50; width: 100; height: 100; radius: 20; backdrop: scenery }");
    QVERIFY(isRed(at(view_.get(), {100, 100})));
    item("glass")->setProperty("veil", QColor(Qt::blue));
    QVERIFY(isBlue(at(view_.get(), {100, 100})));
}

void GlassTest::brightnessChangesGlassWithoutAPress()
{
    load("Glass { objectName: 'glass'; x: 50; y: 50; width: 100; height: 100; radius: 20; backdrop: scenery; dark: true }");
    item("left")->setProperty("color", QColor("#808080"));
    auto* glass = item("glass");
    const int plainDark = qGray(at(view_.get(), {100, 100}).rgb());
    glass->setProperty("brightness", 0.12);
    QVERIFY(qGray(at(view_.get(), {100, 100}).rgb()) > plainDark + 5);

    glass->setProperty("dark", false);
    glass->setProperty("brightness", 0.0);
    const int plainLight = qGray(at(view_.get(), {100, 100}).rgb());
    glass->setProperty("brightness", -0.08);
    QVERIFY(qGray(at(view_.get(), {100, 100}).rgb()) < plainLight - 5);
}

void GlassTest::letsThroughWhatItsBackdropDoesNotCover()
{
    load(R"(
    GlassBackdrop { id: empty; anchors.fill: parent }
    Glass { x: 50; y: 50; width: 100; height: 100; radius: 20; backdrop: empty })");
    QVERIFY(isRed(at(view_.get(), {100, 100})));
}

// So that the desktop shows there, not the ground of the window.
void GlassTest::replacesWhatIsBelowAlsoWhereItIsClear()
{
    load(R"(
    GlassBackdrop { id: clear; anchors.fill: parent; replaces: true }
    Glass { x: 50; y: 50; width: 100; height: 100; radius: 20; backdrop: clear })");
    QCOMPARE(at(view_.get(), {300, 100}).alpha(), 0);
}

void GlassTest::backdropIsOnlyUsedByVisibleGlass()
{
    load("Glass { objectName: 'glass'; visible: false; width: 100; height: 100; backdrop: scenery }");
    QCOMPARE(item("scenery")->property("used").toBool(), false);
    item("glass")->setVisible(true);
    QCOMPARE(item("scenery")->property("used").toBool(), true);
    item("glass")->setProperty("formed", 0);
    QCOMPARE(item("scenery")->property("used").toBool(), false);
    item("glass")->setProperty("formed", 1);
    item("glass")->setWidth(0);
    QCOMPARE(item("scenery")->property("used").toBool(), false);
    item("glass")->setWidth(100);
    QCOMPARE(item("scenery")->property("used").toBool(), true);
    delete item("glass");
    QCOMPARE(item("scenery")->property("used").toBool(), false);
}

void GlassTest::groupDrawsItsMembersWhereTheyAre()
{
    // On white, to tell glass from what is next to it.
    load(R"(
    Rectangle { anchors.fill: parent }
    GlassGroup { id: buttons; anchors.fill: parent; backdrop: scenery }
    Glass { width: 60; height: 60; y: 70; x: 50; group: buttons }
    Glass { objectName: 'second'; width: 60; height: 60; y: 70; x: 280; group: buttons })");
    QVERIFY(isRed(at(view_.get(), {80, 100})));
    QVERIFY(isBlue(at(view_.get(), {310, 100})));
    item("second")->setX(130);
    QVERIFY(isRed(at(view_.get(), {160, 100})));
    QCOMPARE(at(view_.get(), {310, 100}), QColor(Qt::white));
    item("second")->setVisible(false);
    QCOMPARE(at(view_.get(), {160, 100}), QColor(Qt::white));
    QVERIFY(isRed(at(view_.get(), {80, 100})));
}

void GlassTest::groupUsesTheBackdropWhileAMemberIsSeen()
{
    load(R"(
    GlassGroup { id: buttons; anchors.fill: parent; backdrop: scenery }
    Glass { objectName: 'first'; width: 60; height: 60; group: buttons }
    Glass { objectName: 'second'; visible: false; width: 60; height: 60; group: buttons })");
    const auto used = [&] { return item("scenery")->property("used").toBool(); };
    QVERIFY(used());
    item("first")->setVisible(false);
    QVERIFY(!used());
    item("second")->setVisible(true);
    QVERIFY(used());
    item("second")->setHeight(0);
    QVERIFY(!used());
}

void GlassTest::groupTakesNoMoreThanItCanDraw()
{
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("no room"));
    QByteArray glasses;
    for (int index = 0; index < 9; ++index)
        glasses += "Glass { objectName: '" + QByteArray::number(index) + "'; width: 20; height: 40; y: 50; x: "
            + QByteArray::number(22 * index) + "; backdrop: scenery; group: buttons }\n";
    load("Rectangle { anchors.fill: parent }\nGlassGroup { id: buttons; anchors.fill: parent; backdrop: scenery }\n" + glasses);
    QList<QQuickItem*> in, out;
    for (int index = 0; index < 9; ++index) {
        auto* glass = item(QByteArray::number(index));
        (glass->property("group").value<QObject*>() ? in : out) << glass;
        QVERIFY(isRed(at(view_.get(), glass->mapToScene({10, 20}).toPoint())));
    }
    QCOMPARE(out.size(), 1);
    // With room again it can join.
    const QVariant group = in.last()->property("group");
    delete in.takeFirst();
    out.first()->setProperty("group", group);
    QCOMPARE(out.first()->property("group"), group);
    QVERIFY(isRed(at(view_.get(), out.first()->mapToScene({10, 20}).toPoint())));
}

void GlassTest::groupOutlivesItsMembersAndTheBackdrop()
{
    load(R"(
    Rectangle { anchors.fill: parent }
    GlassGroup { id: buttons; anchors.fill: parent; backdrop: scenery }
    Glass { objectName: 'first'; width: 60; height: 60; y: 70; x: 50; group: buttons }
    Glass { width: 60; height: 60; y: 70; x: 280; group: buttons })");
    QVERIFY(isRed(at(view_.get(), {80, 100})));
    delete item("first");
    QCOMPARE(at(view_.get(), {80, 100}), QColor(Qt::white));
    QVERIFY(isBlue(at(view_.get(), {310, 100})));
    delete item("scenery");
    QCOMPARE(at(view_.get(), {310, 100}), QColor(Qt::white));
}

void GlassTest::movesToAnotherWindow()
{
    load("Glass { x: 50; y: 50; width: 100; height: 100; backdrop: scenery }");
    QVERIFY(isRed(at(view_.get(), {100, 100})));
    QQuickWindow other;
    other.resize(400, 200);
    other.show();
    QVERIFY(QTest::qWaitForWindowExposed(&other));
    auto* root = view_->rootObject();
    root->setParentItem(other.contentItem());
    QVERIFY(isRed(at(&other, {100, 100})));
    item("left")->setProperty("color", QColor(Qt::blue));
    QVERIFY(isBlue(at(&other, {100, 100})));
    root->setParentItem(view_->contentItem());
    QVERIFY(isBlue(at(view_.get(), {100, 100})));
}

void GlassTest::atRestDrawsNothing()
{
    load(R"(
    GlassBackdrop {
        id: panel
        anchors.fill: parent
        Glass { x: 20; y: 20; width: 160; height: 160; backdrop: scenery }
    }
    Glass { objectName: 'glass'; x: 60; y: 60; width: 80; height: 80; backdrop: panel })");
    auto* glass = item("glass");
    glass->setProperty("pressPoint", QPointF(40, 40));
    glass->setProperty("pressed", true);
    glass->setProperty("pressed", false);
    std::atomic_int frames = 0; // counted on the thread that draws
    const auto counting = connect(view_.get(), &QQuickWindow::frameSwapped, view_.get(), [&] { ++frames; }, Qt::DirectConnection);
    // The press and the frames after it end...
    QTRY_VERIFY(([&] {
        frames = 0;
        QTest::qWait(200);
        return frames == 0;
    })());
    disconnect(counting);
}

// The menu draws the button itself until it is gone. Nobody should see where
// one takes over from the other.
void GlassTest::menuGivesItsButtonBackAsItIs()
{
    load(R"(
        ToolGroup {
            id: button
            x: 340; y: 20
            buttonHeight: 28
            backdrop: scenery
            state: GlassMaterial.Active
            ToolButton { icon.name: "add"; implicitWidth: implicitHeight; horizontalPadding: 0 }
        }
        DropMenu {
            objectName: "menu"
            button: button
            alignRight: true
            backdrop: scenery
            Repeater { model: 10; DropMenuItem { text: "Row" } }
        }
    )");
    item("right")->setProperty("color", QColor(Qt::white));
    view_->rootObject()->setHeight(500);
    QTRY_COMPARE(view_->height(), 500);
    // How much of the symbol there is in each quarter of the button.
    const auto ink = [this] {
        const QImage image = view_->grabWindow();
        const double ratio = image.devicePixelRatio();
        std::array<double, 4> quarters{};
        for (int y = int(26 * ratio); y < int(42 * ratio); ++y) {
            for (int x = int(346 * ratio); x < int(362 * ratio); ++x)
                quarters[size_t(2 * (y >= 34 * ratio) + (x >= 354 * ratio))] += std::max(0, 235 - qGray(image.pixel(x, y)));
        }
        return quarters;
    };
    const auto before = ink();
    QVERIFY(std::ranges::min(before) > 0);
    auto* menu = view_->rootObject()->findChild<QObject*>("menu");
    auto* morph = menu->findChild<glass_ui::MenuMorph*>();
    QVERIFY(morph);
    QMetaObject::invokeMethod(menu, "show");
    QTRY_VERIFY(menu->property("opened").toBool());
    QTRY_VERIFY(!morph->moving());
    QMetaObject::invokeMethod(menu, "close");
    auto last = before;
    int pictures = 0;
    for (;; ++pictures) {
        QTest::qWait(1);
        if (!menu->property("visible").toBool())
            break;
        const auto now = ink();
        if (!menu->property("visible").toBool())
            break;
        last = now;
    }
    QVERIFY(pictures > 1);
    for (size_t quarter = 0; quarter < 4; ++quarter)
        QVERIFY2(std::abs(last[quarter] - before[quarter]) < 0.05 * before[quarter],
                 qPrintable(QStringLiteral("quarter %1: %2, then %3").arg(quarter).arg(last[quarter]).arg(before[quarter])));
}

// As while the screen is off, when an AI program opens something and takes a
// picture of the window. In this suite, since only the render loop of real
// graphics moves animations on with its frames.
void GlassTest::fadesInAlsoWithoutFrames()
{
    load("Rectangle { objectName: 'new'; width: 9; height: 9; opacity: 0; NumberAnimation on opacity { objectName: 'fade'; running: false; to: 1; duration: 200 } }");
    class NoFrames : public QObject {
        bool eventFilter(QObject*, QEvent* event) override { return event->type() == QEvent::UpdateRequest; }
    } noFrames;
    view_->installEventFilter(&noFrames);
    glass_ui::paceAnimationsByTimer(true);
    const auto framesAgain = qScopeGuard([] { glass_ui::paceAnimationsByTimer(false); });
    view_->rootObject()->findChild<QObject*>("fade")->setProperty("running", true);
    QTRY_COMPARE(item("new")->opacity(), 1.0);
}

// On a round ground, one pixel beside the middle is seen.
void GlassTest::symbolLiesInTheMiddle_data()
{
    QTest::addColumn<double>("ground");
    QTest::addColumn<double>("size");
    QTest::newRow("whole") << 16.0 << 10.0;
    QTest::newRow("odd") << 20.0 << 13.0;
    QTest::newRow("fractions") << 17.23 << 10.77;
}

void GlassTest::symbolLiesInTheMiddle()
{
    QFETCH(double, ground);
    QFETCH(double, size);
    load(QStringLiteral("Rectangle { anchors.fill: parent; color: 'white' }"
        "Item { x: 20; y: 20; width: %1; height: %1; Symbol { x: (parent.width - width) / 2; y: x; name: 'close'; color: 'black'; size: %2 } }")
        .arg(ground).arg(size).toUtf8());
    const QImage image = view_->grabWindow();
    double x = 0, y = 0, ink = 0;
    for (int row = 0; row < image.height(); ++row)
        for (int column = 0; column < image.width(); ++column) {
            const double here = 255 - qGray(image.pixel(column, row));
            x += here * (column + 0.5);
            y += here * (row + 0.5);
            ink += here;
        }
    QVERIFY(ink > 0);
    const double middle = (20 + ground / 2) * image.devicePixelRatio();
    QVERIFY2(std::abs(x / ink - middle) < 0.15, qPrintable(QString::number(x / ink - middle)));
    QVERIFY2(std::abs(y / ink - middle) < 0.15, qPrintable(QString::number(y / ink - middle)));
}

QTEST_MAIN(GlassTest)
#include "glass_test.moc"
