// SPDX-License-Identifier: MIT
// The strip, foreground and label values a controller publishes: what they
// describe on every side, and that they outlive the controller.
#include "tab_strip_harness.hpp"

#include <QGuiApplication>
#include <QTest>

using namespace window_system;

class TabLabelPresentationTest final : public QObject {
    Q_OBJECT
private slots:
    void foregroundFramesOwnLocalAndIncomingDragData()
    {
        for (auto side : {TabBarPlacement::Top, TabBarPlacement::Bottom, TabBarPlacement::Left, TabBarPlacement::Right}) {
            auto bar = std::make_unique<TabStripController>(defaultTheme(), stripEnvironment());
            bar->setAppearance(TabAppearance{}, side);
            resize(*bar, bar->vertical() ? QSize(220, 300) : QSize(700, 80)); bar->setAvailableSize(bar->environment().size);
            for (int index = 0; index < 4; ++index) { bar->addTab({}, QStringLiteral("Workspace %1").arg(index)); bar->setTabData(index, QUuid::createUuid()); }
            bar->setCurrentIndex(1);
            const auto id = bar->tabData(1).toUuid(); const auto area = bar->tabRect(1);
            const auto point = area.center(), grab = area.center() - area.topLeft();
            bar->setDraggedTab(id); bar->setDropPreview(1, false, {bar->tabExtent(1, false)}); bar->setLifted(point, grab);
            const auto local = bar->captureForegroundFrame();
            QCOMPARE(local->carried.size(), 1); QCOMPARE(local->carried.first().id, id);
            QCOMPARE(local->carried.first().label.parts.tab, bar->liftedRect());
            QVERIFY(local->carried.first().label.state.lifted);
            QCOMPARE(local->carried.first().label.state.outerRight, side == TabBarPlacement::Right);
            const auto original = local->carried.first().label.parts;
            bar->setLifted({}); bar->setDraggedTab({}); bar->setDropPreview(-1, false, {});
            const auto bounds = bar->carrierBounds(); TabDragVisual visual;
            visual.identity = id; visual.size = bounds.size(); visual.active = area.translated(-bounds.topLeft());
            visual.anchor = point - bounds.topLeft(); visual.pieces.append({-bounds.topLeft(), bar->carrierFrame()});
            bar->setIncomingVisual(std::move(visual), point);
            const auto incoming = bar->captureForegroundFrame();
            QVERIFY(incoming->incoming); QCOMPARE(incoming->incoming->origin, bar->incomingRect().topLeft());
            bar.reset();
            QCOMPARE(local->carried.first().label.parts.tab, original.tab);
            QCOMPARE(local->carried.first().label.state.title, QStringLiteral("Workspace 1"));
            QCOMPARE(incoming->incoming->visual.pieces.first().frame->content->labels.at(1).id, id);
        }
    }

    void foregroundFolderFramesRetainTheHeaderIdentity()
    {
        auto bar = std::make_unique<TabStripController>(defaultTheme(), stripEnvironment());
        TabAppearance policy; policy.showNumbers = true;
        bar->setAppearance(policy, TabBarPlacement::Left); resize(*bar, QSize(220, 300)); bar->setAvailableSize(bar->environment().size);
        for (int index = 0; index < 4; ++index) { bar->addTab({}, QStringLiteral("Workspace %1").arg(index)); bar->setTabData(index, QUuid::createUuid()); }
        TabStripFolder folder{QUuid::createUuid(), QStringLiteral("Folder"), {}, false, 1, 3};
        bar->setFolders({folder}); const auto header = bar->folderHeaderRect(0);
        const auto base = bar->captureStripFrame();
        QCOMPARE(base->lanes.first().folders.first().id, folder.id);
        bar->setDraggedFolder(folder.id); bar->setLifted(header.center(), header.center() - header.topLeft());
        const auto carried = bar->captureForegroundFrame();
        QVERIFY(carried->folder); QCOMPARE(carried->carried.size(), 3); QVERIFY(carried->folderLine);
        bar.reset();
        QCOMPARE(carried->folder->id, folder.id); QCOMPARE(carried->folder->state.name, folder.name);
        QCOMPARE(carried->carried.first().label.state.title, QStringLiteral("Workspace 1"));
        QCOMPARE(carried->carried.first().label.state.number, QStringLiteral("2"));
    }

    void stripFramesOwnTheirLabelsAndKeepFrozenLayersSeparate()
    {
        auto bar = std::make_unique<TabStripController>(defaultTheme(), stripEnvironment());
        TabAppearance policy; policy.stickySizing = StickyTabSizing::Compact;
        policy.showNewTabButton = false; bar->setAppearance(policy, TabBarPlacement::Top);
        resize(*bar, QSize(500, 40)); bar->setAvailableSize(bar->environment().size);
        for (int index = 0; index < 10; ++index) {
            bar->addTab({}, QStringLiteral("Workspace %1").arg(index)); bar->setTabData(index, QUuid::createUuid());
        }
        bar->setStickyCount(2); bar->setCurrentIndex(1);
        const auto original = bar->captureStripFrame();
        QCOMPARE(original->lanes.size(), 1);
        const auto& lane = original->lanes.first();
        QCOMPARE(lane.frozen.size(), 2); QCOMPARE(lane.frozen.last().id, bar->tabData(1).toUuid());
        QVERIFY(lane.frozen.last().label.state.selected);
        QVERIFY(lane.regularClip.left() > lane.viewport.left());
        for (const auto& label : lane.regular) {
            QVERIFY(bar->indexOf(label.id) >= 2); QVERIFY(!label.label.state.selected);
            QVERIFY(label.label.parts.tab.intersects(lane.regularClip));
        }
        const auto id = lane.frozen.last().id;
        bar->setTabText(1, QStringLiteral("Changed")); bar->setCurrentIndex(5);
        bar->ensureVisible(5);
        const auto changed = bar->captureStripFrame();
        QCOMPARE(changed->lanes.first().regular.last().id, bar->tabData(5).toUuid());
        QVERIFY(changed->lanes.first().regular.last().label.state.selected);
        bar->setScrollOffset(bar->maximumScrollOffset());
        const auto scrolled = bar->captureStripFrame();
        QVERIFY(!scrolled->lanes.first().fades.isEmpty());
        bar.reset();
        QCOMPARE(lane.frozen.last().id, id);
        QCOMPARE(lane.frozen.last().label.state.title, QStringLiteral("Workspace 1"));
        QCOMPARE(lane.frozen.last().content->title, QStringLiteral("Workspace 1"));
        QCOMPARE(changed->lanes.first().frozen.last().label.state.title, QStringLiteral("Changed"));
        QVERIFY(!original->style->closeIcon.isNull());
    }

    void stripFramesDescribeAllSidesWithoutWidgetPainting()
    {
        for (auto side : {TabBarPlacement::Top, TabBarPlacement::Bottom, TabBarPlacement::Left, TabBarPlacement::Right}) {
            TabStripController bar(defaultTheme(), stripEnvironment()); TabAppearance policy;
            policy.showNewTabButton = false; policy.multiline = true;
            bar.setAppearance(policy, side); resize(bar, bar.vertical() ? QSize(220, 240) : QSize(500, 140));
            bar.setAvailableSize(bar.environment().size);
            for (int index = 0; index < 7; ++index) { bar.addTab({}, QStringLiteral("Workspace %1").arg(index)); bar.setTabData(index, QUuid::createUuid()); }
            bar.setCurrentIndex(3);
            const auto frame = bar.captureStripFrame();
            QCOMPARE(frame->vertical, bar.vertical()); QVERIFY(!frame->lanes.isEmpty());
            int active = 0;
            for (const auto& lane : frame->lanes) for (const auto& sample : lane.regular) {
                QCOMPARE(sample.label.state.outerRight, side == TabBarPlacement::Right);
                QCOMPARE(sample.label.surface.has_value(), sample.label.state.selected);
                if (sample.label.state.selected) { ++active; QCOMPARE(sample.id, bar.tabData(3).toUuid()); }
            }
            QCOMPARE(active, 1);
        }
    }

    void sharedContentChangesOnlyWithItsSourceAndOutlivesTheBar()
    {
        auto bar = std::make_unique<TabStripController>(defaultTheme(), stripEnvironment());
        TabAppearance policy; policy.showNumbers = true;
        TabColorPreset preset; preset.id = QStringLiteral("custom"); policy.colors = {preset};
        bar->setAppearance(policy, TabBarPlacement::Top);
        bar->addTab({}, QStringLiteral("First")); bar->addTab({}, QStringLiteral("Second"));
        const auto first = bar->labelContent(0), second = bar->labelContent(1);
        QCOMPARE(bar->labelContent(0), first);
        bar->setCurrentIndex(1);
        QCOMPARE(bar->labelContent(0), first);
        bar->setTabText(0, QStringLiteral("Edited"));
        const auto edited = bar->labelContent(0);
        QVERIFY(edited != first); QCOMPARE(first->title, QStringLiteral("First"));
        QCOMPARE(bar->labelContent(1), second);
        bar->setTabIcon(0, iconFor(QStringLiteral("files")));
        QVERIFY(!bar->labelContent(0)->icon.isNull()); QVERIFY(edited->icon.isNull());
        TabRecord record; record.colorId = preset.id; bar->setTabMetadata(0, record);
        const auto retained = bar->labelContent(0);
        QVERIFY(retained->preset); QCOMPARE(retained->preset->id, preset.id);
        QCOMPARE(bar->tabPreset(0), &*retained->preset);
        bar.reset();
        QCOMPARE(retained->title, QStringLiteral("Edited"));
        QCOMPARE(retained->number, QStringLiteral("1"));
        QVERIFY(!retained->style->closeIcon.isNull());
    }

    void contentTracksIndexFontDirectionAndPlacement()
    {
        TabStripController bar(defaultTheme(), stripEnvironment());
        TabAppearance policy; policy.showNumbers = true;
        bar.setAppearance(policy, TabBarPlacement::Top);
        for (int index = 0; index < 12; ++index) bar.addTab({}, QStringLiteral("Title %1").arg(index));
        const auto original = bar.labelContent(10);
        QCOMPARE(original->number, QStringLiteral("11"));
        bar.removeTab(0);
        const auto shifted = bar.labelContent(9);
        QCOMPARE(shifted->title, original->title); QCOMPARE(shifted->number, QStringLiteral("10"));
        QCOMPARE(shifted->numberExtent, QFontMetrics(bar.environment().font).horizontalAdvance(QStringLiteral("10")));
        QCOMPARE(original->number, QStringLiteral("11"));
        auto font = bar.environment().font; font.setPixelSize(21); setFont(bar, font);
        const auto resized = bar.labelContent(9);
        QVERIFY(resized->style != shifted->style); QCOMPARE(resized->style->font, font);
        QCOMPARE(resized->numberExtent, QFontMetrics(bar.environment().font).horizontalAdvance(QStringLiteral("10")));
        setLayoutDirection(bar, Qt::RightToLeft);
        QCOMPARE(bar.labelContent(9)->style->direction, Qt::RightToLeft);
        bar.setAppearance(policy, TabBarPlacement::Right);
        QCOMPARE(bar.labelContent(9)->style->stickyIcon.name(), QStringLiteral("sticky-vertical"));
        policy.showNumbers = false; bar.setAppearance(policy, TabBarPlacement::Right);
        QVERIFY(bar.labelContent(9)->number.isEmpty()); QCOMPARE(bar.labelContent(9)->numberExtent, 0);
    }
};

QTEST_MAIN(TabLabelPresentationTest)
#include "tab_label_presentation_test.moc"
