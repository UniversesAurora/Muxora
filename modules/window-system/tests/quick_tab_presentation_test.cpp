// SPDX-License-Identifier: MIT
// Quick rendering design sections 2 and 4: a tab strip controller publishes
// both planes; the Quick consumer outlives its source safely.
// Dimensions: horizontal/right placement x base/lift x source lifetime.
#include "tab_strip_harness.hpp"
#include "quick/tab_foreground_item.hpp"
#include "quick/tab_label_item.hpp"
#include "quick/tab_label_text_item.hpp"
#include "quick/tab_strip_item.hpp"
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>

using namespace window_system;
using namespace window_system::quick;

class QuickTabPresentationTest final : public QObject {
    Q_OBJECT
private slots:
    void publishedFramesOutliveTheirSource_data()
    {
        QTest::addColumn<TabBarPlacement>("placement");
        QTest::newRow("horizontal") << TabBarPlacement::Top;
        QTest::newRow("right-mirrored") << TabBarPlacement::Right;
    }

    void publishedFramesOutliveTheirSource()
    {
        QFETCH(TabBarPlacement, placement);
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(ShaderEffect|QML|shader|texture).*")));
        QQuickWindow window;
        auto format = window.format();
        format.setSamples(4);
        window.setFormat(format);
        window.resize(600, 420);
        auto* strip = new TabStripItem(window.contentItem());
        auto* foreground = new TabForegroundItem(window.contentItem());
        foreground->setZ(1);

        auto source = std::make_unique<TabStripController>(defaultTheme(), stripEnvironment());
        source->setAppearance({}, placement);
        for (int index = 0; index < 3; ++index) {
            const auto tab = source->addTab({}, QStringLiteral("Workspace %1").arg(index));
            source->setTabData(tab, QUuid::createUuid());
        }
        source->setAvailableSize({600, 420});
        resize(*source, source->displaySize({600, 420}));
        source->setSurfaceContext(placement == TabBarPlacement::Top
            ? QRectF(0, source->environment().size.height(), 600, 300) : QRectF(-400, 0, 400, 420), 1);
        source->setCurrentIndex(0);
        std::shared_ptr<const TabPresentationFrame> published;
        const auto publish = [&] {
            published = source->presentationFrame();
            strip->setSize(published->size);
            return strip->setFrame(published->base) && foreground->setFrame(published->foreground);
        };
        QVERIFY(publish());
        QCOMPARE(strip->labelCount(), 3);
        const auto initial = published;
        source->setTabText(0, QStringLiteral("Updated before lift العربية"));
        const auto id = source->tabData(0).toUuid();
        source->setDraggedTab(id);
        source->setLiftedWithAnchor(QPoint(80, 100), DragAnchor{{10, 8}, source->displayTabRect(0).size()});
        QVERIFY(publish());
        QVERIFY(published != initial);
        QVERIFY(initial->foreground->carried.isEmpty());
        QCOMPARE(published->foreground->carried.size(), 1);
        QCOMPARE(published->foreground->carried[0].id, id);
        QCOMPARE(published->foreground->carried[0].label.state.title, QStringLiteral("Updated before lift العربية"));
        QVERIFY(!published->foreground->shadows.isEmpty());
        TabLabelItem* lifted = nullptr;
        for (auto* item : foreground->childItems())
            if (auto* label = dynamic_cast<TabLabelItem*>(item)) lifted = label;
        QVERIFY(lifted);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY(lifted->textItem()->renderStats().nativeTextBuilds > 0);
        QTRY_VERIFY(foreground->shadowStats().textureUploads > 0);

        // Destroying the source does not invalidate the already published
        // values or their window-owned native resources.
        source->setTabText(0, QStringLiteral("Never published"));
        source.reset();
        QSignalSpy rendered(&window, &QQuickWindow::frameSwapped);
        window.requestUpdate();
        QTRY_VERIFY(!rendered.isEmpty());
        QCOMPARE(published->foreground->carried[0].label.state.title, QStringLiteral("Updated before lift العربية"));
    }
};

QTEST_MAIN(QuickTabPresentationTest)
#include "quick_tab_presentation_test.moc"
