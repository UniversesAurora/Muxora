#include "terminal_scroll_bar.hpp"

#include "scroll_bar_marks.hpp"
#include "terminal/terminal_pane.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <glass_ui/glass_ui.hpp>
#include <glass_ui/wheel_motion.hpp>
#include <terminal_view/terminal_view.hpp>
#include <window_system/settings_registry.hpp>

#include <QQuickWindow>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

namespace {

// Its places are in item units, and count from where the wheel began to turn:
// new output may move all rows meanwhile.
void followWheel(terminal_view::TerminalView& view, QQmlEngine& engine)
{
    auto* wheel = new glass_ui::WheelMotion(&view);
    auto at = std::make_shared<int>(0); // in device pixels
    // It moves by the pixels of a window, and may have none in between.
    QObject::connect(&view, &QQuickItem::windowChanged, wheel, &glass_ui::WheelMotion::stop);
    QObject::connect(wheel, &glass_ui::WheelMotion::moved, &view, [&view, at](double to) {
        const int next = qRound(to * view.window()->effectiveDevicePixelRatio());
        view.scrollBy(next - std::exchange(*at, next));
    });
    QObject::connect(&view, &terminal_view::TerminalView::wheelTurned, wheel, [&view, &engine, wheel, at](int rows) {
        if (!wheel->running())
            *at = int(view.pixelsAbove() % view.rowPixels()); // It may have been stopped between two rows.
        const double ratio = view.window()->effectiveDevicePixelRatio();
        const double row = view.rowPixels() / ratio;
        wheel->setStill(glass_ui::reducesMotion(engine));
        wheel->turn(rows * row, *at / ratio, (*at - view.pixelsAbove()) / ratio, (*at + view.pixelsBelow()) / ratio, row);
    });
}

} // namespace

void addScrolling(TerminalPane& pane, window_system::SettingsRegistry& settings, QQmlEngine& engine)
{
    terminal_view::TerminalView& view = pane.view();
    followWheel(view, engine);
    QObject::connect(&view, &terminal_view::TerminalView::scrollableChanged, &view, [&view, &settings, &engine] {
        QQuickItem* bar = createPage(engine, u"TerminalScrollBar"_s, {{u"view"_s, QVariant::fromValue<QObject*>(&view)}});
        bar->setParent(&view);
        bar->setParentItem(&view); // Turning the wheel over it still scrolls.
        auto* marks = new ScrollBarMarks(view, *bar);
        const auto useSetting = [marks, &settings] { marks->setWanted(settings.value(u"terminal.scrollBarMarks"_s).toBool()); };
        useSetting();
        QObject::connect(&settings, &window_system::SettingsRegistry::changed, marks, useSetting);
    }, Qt::SingleShotConnection);
}

} // namespace muxora
