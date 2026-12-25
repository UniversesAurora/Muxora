// SPDX-License-Identifier: MIT
// Quick presentation wiring: retained geometry/color updates, scene graph
// resource recreation, frame-paced motion, visibility and window ownership.
// This is not a visual baseline or a complete application performance test.
#include "quick/masked_item.hpp"
#include "quick/path_item.hpp"
#include "quick/body_shadow_item.hpp"
#include "quick/anchor_shadow_item.hpp"
#include "quick/group_surface_item.hpp"
#include "quick/tab_label_item.hpp"
#include "docking/surface_geometry.hpp"

#include <QGuiApplication>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;
using namespace window_system::quick;

namespace {
QPainterPath rectangle(const QRectF& rect)
{
    QPainterPath path; path.addRect(rect); return path;
}

QColor pixelAt(const QImage& image, const QQuickWindow& window, QPointF point)
{
    return image.pixelColor(qRound(point.x() * image.width() / window.width()),
                            qRound(point.y() * image.height() / window.height()));
}

void prepareWindow(QQuickWindow& window)
{
    window.setTitle(QStringLiteral("WindowSystem Quick rendering test"));
    window.setColor(Qt::black);
    window.resize(360, 240);
    window.setPersistentGraphics(false);
    window.setPersistentSceneGraph(false);
}
} // namespace

class QuickRenderingTest final : public QObject {
    Q_OBJECT
private slots:
    void aTabLabelDrawsAllItsParts()
    {
        QQuickWindow window;
        prepareWindow(window);
        auto* item = new TabLabelItem(window.contentItem());
        TabLabelPresentation label;
        label.parts.tab = QRect(24, 30, 180, 28);
        label.parts.number = QRect(28, 30, 12, 28);
        label.parts.icon = QRect(46, 36, 16, 16);
        label.parts.title = QRect(66, 30, 100, 28);
        label.parts.action = QRect(174, 34, 20, 20);
        label.state.shape = TabShape::Row;
        label.state.selected = true;
        label.state.number = QStringLiteral("3");
        label.state.title = QStringLiteral("Title");
        QPixmap iconPixmap(16, 16);
        iconPixmap.fill(Qt::darkGray);
        label.state.icon = QIcon(iconPixmap);
        label.state.actionIcon = QIcon(iconPixmap);
        label.state.actionShown = true;
        label.state.actionOpacity = 1;
        label.naturalWidth = 40;
        TabStripLabelStyle style;
        style.metrics.rowHeight = 28;
        style.palette.active = Qt::white;
        style.palette.text = Qt::black;
        style.palette.mutedText = Qt::darkGray;
        // Whether anything stands out in `slot` from the tab beside it, apart
        // from the tab's rounded corners.
        const auto drawn = [&](const QImage& image, const QRect& slot) {
            const auto part = slot.adjusted(0, 6, 0, -6);
            const int beside = qGray(pixelAt(image, window, {150, 44}).rgb());
            for (qreal y = part.top(); y < part.bottom(); y += 0.5)
                for (qreal x = part.left(); x < part.right(); x += 0.5)
                    if (qAbs(qGray(pixelAt(image, window, {x, y}).rgb()) - beside) > 60) return true;
            return false;
        };

        QVERIFY(item->setLabel(label, style));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto image = window.grabWindow();
        QVERIFY(drawn(image, label.parts.number));
        QVERIFY(drawn(image, label.parts.icon));
        QVERIFY(drawn(image, label.parts.title));
        QVERIFY(drawn(image, label.parts.action));

        label.state.actionShown = false;
        QVERIFY(item->setLabel(label, style));
        image = window.grabWindow();
        QVERIFY(drawn(image, label.parts.title));
        QVERIFY(!drawn(image, label.parts.action));

        item->clearLabel();
        image = window.grabWindow();
        QCOMPARE(pixelAt(image, window, {150, 44}), QColor(Qt::black));
        for (const auto& part : {label.parts.number, label.parts.icon, label.parts.title}) QVERIFY(!drawn(image, part));
    }

    void tabContentIsMaskedOnlyWhereItLeavesTheTab()
    {
        QQuickWindow window;
        prepareWindow(window);
        auto* item = new TabLabelItem(window.contentItem());
        const auto masked = [&] {
            for (const auto* child : item->findChildren<QQuickItem*>())
                if (child->property("hasContour").toBool()) return true;
            return false;
        };
        TabLabelPresentation label;
        label.parts.tab = QRect(24, 30, 180, 28);
        label.parts.title = QRect(60, 30, 110, 28); // As high as the tab, like every title slot.
        label.state.title = QStringLiteral("Title");
        for (const auto shape : {TabShape::Top, TabShape::Bottom, TabShape::Row, TabShape::Tile})
            for (const bool selected : {false, true}) {
                label.state.shape = shape;
                label.state.selected = selected;
                QVERIFY(item->setLabel(label, {}));
                QVERIFY2(!masked(), qPrintable(QStringLiteral("shape %1 selected %2").arg(int(shape)).arg(selected)));
            }
        label.parts.title.setRight(label.parts.tab.right() + 10);
        QVERIFY(item->setLabel(label, {}));
        QVERIFY(masked());
    }

    void maskedContentStaysOnThePixelsOfTheWindow()
    {
        // At fractional scales a strip starts within a pixel. Its layer must
        // not: a box on whole pixels of the window keeps its sharp edges.
        QQuickWindow window;
        prepareWindow(window);
        const qreal ratio = window.effectiveDevicePixelRatio();
        auto* item = new MaskedItem(window.contentItem());
        item->setPosition(QPointF(20.5, 20.5) / ratio);
        item->setSize(QSizeF(60.5, 40.5) / ratio);
        QVERIFY(item->setFades({{QRect(0, 0, 1, 1), Qt::LeftEdge, {}}}));
        auto* box = new PathItem(item->contentItem());
        box->setPosition(QPointF(9.5, 9.5) / ratio);
        QPainterPath path; path.addRect(QRectF(QPointF(), QSizeF(20, 31) / ratio));
        box->setSize(path.boundingRect().size()); box->setFill(Qt::white);
        QVERIFY(box->setPath(path));
        const auto image = window.grabWindow();
        for (const int x : {30, 49}) for (const int y : {30, 60}) QCOMPARE(image.pixelColor(x, y), QColor(Qt::white));
        for (const int x : {29, 50}) QCOMPARE(image.pixelColor(x, 45), QColor(Qt::black));
        for (const int y : {29, 61}) QCOMPARE(image.pixelColor(40, y), QColor(Qt::black));
    }

    // A vertical strip's active row bridges the one-pixel gap to its card.
    // That sliver is too thin for an inset antialiasing band; it must not
    // take the group's shadows and joint with it.
    void verticalJointSliverKeepsTheGroupSurface()
    {
        QQuickWindow window; prepareWindow(window);
        auto* item = new GroupSurfaceItem(window.contentItem());
        item->setSize(window.size());
        TabGroupSurfaceFrame frame;
        frame.groupBounds = QRect(QPoint(), window.size()); frame.body = QRectF(223, 0, 120, 200); frame.radius = 8;
        frame.elevation = elevationProfile(ElevationLevel::BodyRest);
        prepareTabGroupSurfaceFrame(frame);
        QPainterPath sliver;
        sliver.moveTo(223, 28); sliver.lineTo(222.556, 30.222); sliver.lineTo(222, 30.778); sliver.lineTo(222, 61.222);
        sliver.lineTo(222.556, 61.778); sliver.lineTo(223, 64); sliver.closeSubpath();
        frame.extension = {sliver, Qt::white, 1};
        QVERIFY(item->setFrame(frame));
        QCOMPARE(item->geometryError(), PathGeometryError::None);
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY(item->renderStats().textureUploads > 0);
    }

    void groupFramesKeepResourcesAcrossReplacementAndWindowChanges()
    {
        QQuickWindow first, second; prepareWindow(first); prepareWindow(second);
        auto* item = new GroupSurfaceItem(first.contentItem());
        item->setSize(first.size());
        const auto makeFrame = [&] {
            SurfaceGeometryInput input; input.body = {20, 60, 280, 140}; input.anchor = {80, 32, 120, 28};
            const auto geometry = surfaceGeometry(input);
            TabGroupSurfaceFrame frame;
            frame.groupBounds = QRect(QPoint(), first.size()); frame.body = geometry.body; frame.radius = geometry.bodyRadius;
            frame.elevation = elevationProfile(ElevationLevel::BodyRest);
            frame.anchors.append({geometry, elevationProfile(ElevationLevel::AnchorRaised)});
            prepareTabGroupSurfaceFrame(frame);
            return frame;
        };
        // The source frame dies before the first scene-graph synchronization.
        QVERIFY(item->setFrame(makeFrame()));
        first.show(); QVERIFY(QTest::qWaitForWindowExposed(&first));
        QTRY_VERIFY(item->renderStats().textureUploads > 0);
        const auto originalUploads = item->renderStats().textureUploads;
        auto replacement = makeFrame(); replacement.style.shadow = QColor(Qt::blue);
        QVERIFY(item->setFrame(replacement));
        QTRY_VERIFY(item->renderStats().textureUploads > originalUploads);
        item->setParentItem(second.contentItem()); item->setParent(second.contentItem());
        const auto beforeMove = item->renderStats().textureUploads;
        QVERIFY(item->setFrame(makeFrame()));
        second.show(); QVERIFY(QTest::qWaitForWindowExposed(&second));
        QTRY_VERIFY(item->renderStats().textureUploads > beforeMove);
        const auto beforeRelease = item->renderStats().textureUploads;
        QSignalSpy released(&second, &QQuickWindow::sceneGraphInvalidated);
        second.hide(); QTRY_VERIFY(!second.isExposed()); second.releaseResources();
        QTRY_VERIFY(!released.isEmpty());
        second.show(); QVERIFY(QTest::qWaitForWindowExposed(&second));
        QTRY_VERIFY(item->renderStats().textureUploads > beforeRelease);
    }

    void anchorBordersRespectCoverageAndFollowTheirWindow()
    {
        QQuickWindow first, second; prepareWindow(first); prepareWindow(second);
        first.setColor(Qt::white); second.setColor(Qt::white);
        auto* item = new AnchorShadowItem(first.contentItem());
        SurfaceGeometryInput input; input.body = {20, 80, 300, 130}; input.anchor = {100, 52, 120, 28};
        input.covered = true;
        auto style = ElevationStyle{}; style.highContrast = true; style.contrastBorder = Qt::red;
        item->setShadow(surfaceGeometry(input), elevationProfile(ElevationLevel::BodyRest),
            elevationProfile(ElevationLevel::AnchorRaised), style);
        first.show(); QVERIFY(QTest::qWaitForWindowExposed(&first));
        const auto image = first.grabWindow();
        const auto border = pixelAt(image, first, {160, 52});
        QVERIFY(border.red() > border.green());
        QCOMPARE(pixelAt(image, first, {160, 82}), QColor(Qt::white));
        first.hide(); QTRY_VERIFY(!first.isExposed()); first.releaseResources();
        first.show(); QVERIFY(QTest::qWaitForWindowExposed(&first));
        const auto shownAgain = pixelAt(first.grabWindow(), first, {160, 52});
        QVERIFY(shownAgain.red() > shownAgain.green());
        item->setParentItem(second.contentItem()); item->setParent(second.contentItem());
        second.show(); QVERIFY(QTest::qWaitForWindowExposed(&second));
        const auto movedBorder = pixelAt(second.grabWindow(), second, {160, 52});
        QVERIFY(movedBorder.red() > movedBorder.green());
        QCOMPARE(pixelAt(first.grabWindow(), first, {160, 52}), QColor(Qt::white));
    }

    void bodyShadowsResizeWithoutNewImagesOrUploads()
    {
        QQuickWindow window;
        prepareWindow(window); window.setColor(Qt::white);
        auto* shadow = new BodyShadowItem(window.contentItem());
        shadow->setPosition({40, 40}); shadow->setSize({240, 140});
        const auto profile = elevationProfile(ElevationLevel::BodyRaised);
        shadow->setShadow(8, profile, {});
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.rendererInterface()->graphicsApi() != QSGRendererInterface::Software);
        auto image = window.grabWindow(); QVERIFY(!image.isNull());
        const auto below = pixelAt(image, window, {160, 182});
        QVERIFY(below.red() < 250); QCOMPARE(below.red(), below.green());
        QCOMPARE(pixelAt(image, window, {160, 100}), QColor(Qt::white));
        const auto warm = shadow->renderStats();
        QCOMPARE(warm.textureUploads, 1);
        QVERIFY(warm.imageBytesUploaded < 200 * 200 * 4);
        ElevationRenderer cache;
        const auto images = cache.cacheStats().generatedImages;
        for (int width : {180, 200, 260, 210}) {
            shadow->setWidth(width);
            QVERIFY(!window.grabWindow().isNull());
        }
        QCOMPARE(shadow->renderStats().textureUploads, warm.textureUploads);
        QCOMPARE(shadow->renderStats().imageBytesUploaded, warm.imageBytesUploaded);
        QVERIFY(shadow->renderStats().geometryUpdates > warm.geometryUpdates);
        QCOMPARE(cache.cacheStats().generatedImages, images);

        ElevationStyle contrast;
        contrast.highContrast = true; contrast.contrastBorder = Qt::red;
        shadow->setShadow(8, profile, contrast);
        image = window.grabWindow();
        const auto edge = pixelAt(image, window, {40, 100});
        QVERIFY(edge.red() > edge.green());
        QCOMPARE(shadow->renderStats().textureUploads, warm.textureUploads + 1);
        shadow->setShadow(8, elevationProfile(ElevationLevel::Flat), contrast);
        QCOMPARE(pixelAt(window.grabWindow(), window, {40, 100}), QColor(Qt::white));
    }

    void bodyShadowsFollowTheirWindow()
    {
        QQuickWindow first, second;
        prepareWindow(first); prepareWindow(second);
        first.setColor(Qt::white); second.setColor(Qt::white);
        auto* shadow = new BodyShadowItem(first.contentItem());
        shadow->setPosition({40, 40}); shadow->setSize({240, 140});
        shadow->setShadow(8, elevationProfile(ElevationLevel::BodyRaised), {});
        first.show(); QVERIFY(QTest::qWaitForWindowExposed(&first));
        QVERIFY(pixelAt(first.grabWindow(), first, {160, 182}).red() < 250);
        first.hide(); QTRY_VERIFY(!first.isExposed()); first.releaseResources();
        first.show(); QVERIFY(QTest::qWaitForWindowExposed(&first));
        QVERIFY(pixelAt(first.grabWindow(), first, {160, 182}).red() < 250);
        shadow->setParentItem(second.contentItem()); shadow->setParent(second.contentItem());
        second.show(); QVERIFY(QTest::qWaitForWindowExposed(&second));
        QVERIFY(pixelAt(second.grabWindow(), second, {160, 182}).red() < 250);
        QCOMPARE(pixelAt(first.grabWindow(), first, {160, 182}), QColor(Qt::white));
    }

    void multisampleTarget_acceptsPartialJoinsAndShoulderTips()
    {
        QQuickWindow window;
        prepareWindow(window);
        auto format = window.format(); format.setSamples(4); window.setFormat(format);
        auto* item = new PathItem(window.contentItem(), PathAntialiasing::Multisample);
        item->setSize(QSizeF(360, 240)); item->setFill(Qt::red);
        SurfaceGeometryInput input;
        input.body = QRectF(20, 80, 220, 140); input.anchor = QRectF(65, 52, 100, 28);
        input.joinProgress = 0.5;
        const auto geometry = surfaceGeometry(input);
        QVERIFY(item->setPath(geometry.mergedPath));
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto image = window.grabWindow(); QVERIFY(!image.isNull());
        QCOMPARE(pixelAt(image, window, {100, 65}), QColor(Qt::red));
        QCOMPARE(pixelAt(image, window, {130, 150}), QColor(Qt::red));
        QVERIFY(item->setPath(geometry.anchorPath));
        image = window.grabWindow();
        QCOMPARE(pixelAt(image, window, {100, 65}), QColor(Qt::red));
        QCOMPARE(pixelAt(image, window, {130, 150}), QColor(Qt::black));
    }

    void geometryAndMaterialChanges_reachTheGpu()
    {
        QQuickWindow window;
        prepareWindow(window);
        auto* item = new PathItem(window.contentItem());
        item->setSize(QSizeF(360, 240));
        QVERIFY(item->setPath(rectangle({20, 20, 120, 80})));
        item->setFill(Qt::red);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.rendererInterface()->graphicsApi() != QSGRendererInterface::Software);
        auto image = window.grabWindow();
        QVERIFY(!image.isNull());
        QCOMPARE(pixelAt(image, window, {60, 60}), QColor(Qt::red));
        QCOMPARE(pixelAt(image, window, {200, 60}), QColor(Qt::black));

        item->setFill(Qt::green);
        QVERIFY(item->setPath(rectangle({160, 20, 120, 80})));
        image = window.grabWindow();
        QCOMPARE(pixelAt(image, window, {60, 60}), QColor(Qt::black));
        QCOMPARE(pixelAt(image, window, {200, 60}), QColor(Qt::green));

        item->setOpacity(0.5);
        image = window.grabWindow();
        const auto blended = pixelAt(image, window, {200, 60});
        QVERIFY(blended.green() >= 126 && blended.green() <= 129);
        QCOMPARE(blended.red(), 0);

        QVERIFY(item->setPath({}));
        image = window.grabWindow();
        QCOMPARE(pixelAt(image, window, {200, 60}), QColor(Qt::black));
    }

    void rejectedMesh_clearsPreviousGeometry()
    {
        QQuickWindow window;
        prepareWindow(window);
        auto* item = new PathItem(window.contentItem()); item->setSize(QSizeF(360, 240));
        item->setFill(Qt::red);
        QVERIFY(item->setPath(rectangle({20, 20, 200, 100})));
        window.show(); QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCOMPARE(pixelAt(window.grabWindow(), window, {60, 60}), QColor(Qt::red));
        QPainterPath hole; hole.addRect({20, 20, 200, 100}); hole.addRect({40, 40, 10, 10});
        QVERIFY(!item->setPath(hole));
        QCOMPARE(item->geometryError(), PathGeometryError::NestedContours);
        QCOMPARE(pixelAt(window.grabWindow(), window, {60, 60}), QColor(Qt::black));
    }

    void sceneGraphRecreation_restoresCurrentPresentation()
    {
        QQuickWindow first, second;
        prepareWindow(first); prepareWindow(second);
        auto* item = new PathItem(first.contentItem()); item->setSize(QSizeF(360, 240));
        item->setFill(Qt::blue);
        QVERIFY(item->setPath(rectangle({20, 20, 120, 80})));
        first.show(); QVERIFY(QTest::qWaitForWindowExposed(&first));
        QCOMPARE(pixelAt(first.grabWindow(), first, {60, 60}), QColor(Qt::blue));
        first.hide();
        QTRY_VERIFY(!first.isExposed());
        first.releaseResources();
        first.show(); QVERIFY(QTest::qWaitForWindowExposed(&first));
        QTRY_VERIFY(first.isSceneGraphInitialized());
        QCOMPARE(pixelAt(first.grabWindow(), first, {60, 60}), QColor(Qt::blue));

        item->setParentItem(second.contentItem()); item->setParent(second.contentItem());
        second.show(); QVERIFY(QTest::qWaitForWindowExposed(&second));
        QCOMPARE(pixelAt(second.grabWindow(), second, {60, 60}), QColor(Qt::blue));
        QCOMPARE(pixelAt(first.grabWindow(), first, {60, 60}), QColor(Qt::black));
    }

};

WINDOW_SYSTEM_TEST_MAIN(QuickRenderingTest, "quick-rendering", Gui)
#include "quick_rendering_test.moc"
