// SPDX-License-Identifier: MIT
// Carrier and departure samples own their data after the source is gone. A
// strip's carrier frames are shared while nothing changes, keep their content
// across sample-only changes and stay as they were when published.
#include "docking/tab_drag_visual.hpp"
#include "docking/tab_strip_controller.hpp"
#include "docking/tab_incoming_state.hpp"
#include "style/tab_departure.hpp"

#include <QGuiApplication>
#include <QSet>
#include <QTest>

using namespace window_system;

namespace {
TabParts parts()
{
    return {QRect(0, 0, 240, 32), {}, {}, QRect(12, 0, 212, 32), {}};
}

std::shared_ptr<TabCarrierLabels> labels()
{
    auto content = std::make_shared<TabCarrierLabels>();
    TabLabelPresentation label;
    label.parts = parts();
    label.state.title = QStringLiteral("Carrier title");
    content->labels.append({QUuid::createUuid(), std::move(label)});
    return content;
}

std::shared_ptr<TabCarrierFrame> frame(std::shared_ptr<const TabCarrierLabels> content)
{
    auto sample = std::make_shared<TabCarrierFrame>();
    sample->content = std::move(content);
    for (const auto& label : sample->content->labels)
        sample->samples.append({label.label.parts, 1, 1});
    return sample;
}

TabDragVisual visual(std::shared_ptr<const TabCarrierFrame> sample)
{
    TabDragVisual result;
    result.size = {240, int(sample->samples.size()) * 34};
    result.pieces.append({QPoint(4, 4), std::move(sample)});
    return result;
}

} // namespace

class TabCarrierPresentationTest final : public QObject {
    Q_OBJECT
private slots:
    void incomingStateOwnsTheCarrierAndPredictsFromTheLatestPointer()
    {
        TabIncomingState state;
        TabLayout layout; layout.gap.append(QRect(20, 0, 120, 32));
        const TabDragArea area{{600, 100}, {0, 3}, 32, 4};
        const auto row = TabDragConstraint::HorizontalRow;
        auto content = labels(); std::weak_ptr<const TabCarrierLabels> owner = content;
        auto descriptor = visual(frame(content)); descriptor.size = {160, 32};
        descriptor.active = QRect(20, 0, 120, 32);
        descriptor.sourceAnchor = DragAnchor{{90, 7}, {120, 32}};
        descriptor.identity = content->labels.first().id;
        const auto id = descriptor.identity;
        QCOMPARE(state.replace(std::move(descriptor), {150, 40}, layout, area, row), TabIncomingState::Change::Enter);
        content.reset(); QVERIFY(!owner.expired());
        QCOMPARE(state.visual().identity, id);
        const auto displayed = state.rect(layout, area, row);
        QCOMPARE(displayed, QRect(40, 3, 160, 32));
        QCOMPARE(state.reorderOffset(), std::optional(displayed.center() - (layout.gap.first().center() + area.origin)));
        QCOMPARE(state.rectAt({450, 40}, layout, area, row).left(), 340);
        QCOMPARE(state.rect(layout, area, row), displayed);
        auto retained = state.visual();
        QCOMPARE(state.replace(retained, {450, 40}, layout, area, row), TabIncomingState::Change::Update);
        QCOMPARE(state.rect(layout, area, row).left(), 340);
        state.resetReorderOffset(); QVERIFY(!state.reorderOffset());
        QCOMPARE(state.replace({}, {}, layout, area, row), TabIncomingState::Change::Leave);
        QVERIFY(state.visual().empty()); QVERIFY(state.rect(layout, area, row).isEmpty());
        QVERIFY(!state.reorderOffset());
        QCOMPARE(state.replace({}, {10, 20}, layout, area, row), TabIncomingState::Change::None);
        QVERIFY(!owner.expired()); retained = {}; QVERIFY(owner.expired());
    }

    void incomingStateReprojectsTheOriginalAnchorAfterResizing()
    {
        TabIncomingState state; const TabLayout layout;
        const TabDragArea area{{600, 100}, {}, 32, 4};
        auto descriptor = visual(frame(labels())); descriptor.size = {100, 32};
        descriptor.active = QRect(20, 0, 60, 32);
        descriptor.sourceAnchor = DragAnchor{{90, 7}, {120, 32}};
        const auto row = TabDragConstraint::HorizontalRow;
        QCOMPARE(state.replace(std::move(descriptor), {150, 40}, layout, area, row), TabIncomingState::Change::Enter);
        QCOMPARE(state.rect(layout, area, row).left(), 85);
        const auto tile = state.rectAt({150, 40}, layout, area, TabDragConstraint::CompactTile);
        QCOMPARE(tile.topLeft(), QPoint(101, 25));
        QVERIFY(!state.reorderOffset());
    }

    void departuresOwnTheirData()
    {
        const auto id = QUuid::createUuid();
        TabVisualState transitions;
        QVector<TabDepartureSample> samples;
        const QPoint origin(300, 200);
        {
            const auto source = labels()->labels.first().label;
            auto retired = std::make_shared<TabRetiredLabel>();
            retired->label = source; retired->visibility = 0.8;
            TabLabelVisual visual{source.parts.tab, TabShape::Row, false, true, false, source.parts, retired};
            visual.global.translate(origin);
            for (auto* part : {&visual.parts.tab, &visual.parts.icon, &visual.parts.number, &visual.parts.title, &visual.parts.action})
                part->translate(origin);
            transitions.insert(id, visual);
        }
        sampleTabDepartures(transitions, origin, 0.5, samples);
        QCOMPARE(samples.size(), 1); QCOMPARE(samples.first().id, id);
        QCOMPARE(samples.first().label.parts.tab, parts().tab);
        QCOMPARE(samples.first().label.presence.opacity, 0.4);
        transitions.clear();
        QCOMPARE(samples.first().label.state.title, QStringLiteral("Carrier title"));
    }

    // A strip's carrier frame is the same object until something changes. A
    // reveal change only replaces the samples: the content is shared and the
    // earlier frame keeps its values, and two frame buffers take turns while
    // a reveal animates. The tab's identity, title, selection and font each
    // replace the content and leave the earlier content as it was.
    void stripCarrierFramesAreSharedImmutableAndInvalidated()
    {
        TabStripController strip(defaultTheme());
        strip.setAppearance({}, TabBarPlacement::Left);
        for (int index = 0; index < 5; ++index)
            strip.setTabData(strip.addTab({}, QStringLiteral("Workspace %1").arg(index)), QUuid::createUuid());
        strip.setAvailableSize({180, 500});
        auto environment = strip.environment();
        environment.size = strip.displaySize({180, 500}); environment.font = QGuiApplication::font();
        environment.animations = false;
        strip.setEnvironment(environment);
        strip.setCurrentIndex(0); strip.setCarriedDisplay(true);

        {
            const auto first = strip.carrierFrame();
            QCOMPARE(first->samples.size(), 5);
            for (int query = 0; query < 100; ++query) QCOMPARE(strip.carrierFrame().get(), first.get());
            strip.setColumnReveal(0.5);
            const auto revealed = strip.carrierFrame();
            QVERIFY(revealed != first);
            QCOMPARE(revealed->content.get(), first->content.get());
            QCOMPARE(first->samples[0].titleOpacity, qreal(1));
            QCOMPARE(revealed->samples[0].titleOpacity, qreal(0.5));
            QCOMPARE(first->content->labels[0].label.state.titleOpacity, qreal(1));
        }
        // Only frames nobody holds are reused.
        std::shared_ptr<const TabCarrierFrame> current;
        QSet<const TabCarrierFrame*> buffers;
        for (int step = 1; step <= 100; ++step) {
            strip.setColumnReveal(step % 2 ? 0.4 : 0.6);
            auto next = strip.carrierFrame();
            buffers.insert(next.get());
            if (current) QCOMPARE(current->samples[0].titleOpacity, step % 2 ? qreal(0.6) : qreal(0.4));
            current = std::move(next);
        }
        QCOMPARE(buffers.size(), 2);
        current.reset();
        strip.setColumnReveal(1);

        const auto before = strip.carrierFrame();
        const auto original = before->content->labels[0].id, replacement = QUuid::createUuid();
        strip.setTabData(0, replacement);
        const auto renamed = strip.carrierFrame();
        QVERIFY(renamed->content != before->content);
        QCOMPARE(renamed->content->labels[0].id, replacement);
        QCOMPARE(before->content->labels[0].id, original);
        strip.setTabText(0, QStringLiteral("Changed title"));
        QCOMPARE(strip.carrierFrame()->content->labels[0].label.state.title, QStringLiteral("Changed title"));
        strip.setCurrentIndex(1);
        const auto selected = strip.carrierFrame();
        QVERIFY(!selected->content->labels[0].label.state.selected);
        QVERIFY(selected->content->labels[1].label.state.selected);
        environment.font.setPixelSize(21); strip.setEnvironment(environment);
        const auto resized = strip.carrierFrame();
        QCOMPARE(resized->content->labels[0].label.font.pixelSize(), 21);
        QVERIFY(resized->samples[0].parts.tab.height() >= selected->samples[0].parts.tab.height());
        QCOMPARE(selected->content->labels[0].label.font.pixelSize(), QGuiApplication::font().pixelSize());
        strip.setColumnReveal(0);
        QVERIFY(strip.carrierFrame()->content != resized->content);
    }
};

QTEST_MAIN(TabCarrierPresentationTest)
#include "tab_carrier_presentation_test.moc"
