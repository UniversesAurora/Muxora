#include "terminal_scroll_bar.hpp"

#include "terminal/terminal_pane.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <terminal_view/terminal_view.hpp>

using namespace Qt::StringLiterals;

namespace muxora {

void addScrollBar(TerminalPane& pane, window_system::WindowManager& windows, QQmlEngine& engine)
{
    terminal_view::TerminalView& view = pane.view();
    QObject::connect(&view, &terminal_view::TerminalView::scrollableChanged, &view, [&view, &windows, &engine] {
        QQuickItem* bar = createStyledPage(engine, windows, u"TerminalScrollBar"_s, {{u"view"_s, QVariant::fromValue<QObject*>(&view)}});
        bar->setParent(&view);
        bar->setParentItem(&view); // Turning the wheel over it still scrolls.
    }, Qt::SingleShotConnection);
}

} // namespace muxora
