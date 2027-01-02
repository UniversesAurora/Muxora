#include "terminal_hints.hpp"

#include "common/window_resizing.hpp"
#include "terminal/terminal_pane.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <terminal_view/terminal_view.hpp>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QQuickItem>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto dimmingKey = u"terminal.dimInactivePanes"_s;
const auto sizeKey = u"terminal.showSizeOnResize"_s;

} // namespace

void TerminalHints::declareSettings(SettingsRegistry& settings, const QString& general, const QString& colors)
{
    settings.add({.category = general,
                  .id = u"terminal.scrollBarMarks"_s,
                  .title = QCoreApplication::translate("Muxora", "Marks on the scroll bar"),
                  .description = QCoreApplication::translate("Muxora", "Where each command is, with shell integration: red when it failed, blue while it runs. Also where a search has found something. A click goes there."),
                  .defaultValue = true});
    settings.add({.category = general,
                  .id = sizeKey,
                  .title = QCoreApplication::translate("Muxora", "Show columns and rows while resizing"),
                  .defaultValue = true});
    settings.add({.category = colors,
                  .id = dimmingKey,
                  .title = QCoreApplication::translate("Muxora", "Dim panes without the focus"),
                  .description = QCoreApplication::translate("Muxora", "By how many percent, where a tab has several panes. What is in them fades into their background."),
                  .kind = SettingDefinition::Kind::Integer,
                  .defaultValue = 0,
                  .minimum = 0,
                  .maximum = 90});
}

TerminalHints::TerminalHints(WindowManager& windows, QQmlEngine& engine, QObject* parent)
    : QObject(parent)
    , windows_(windows)
    , engine_(engine)
{
    connect(&windows, &WindowManager::layoutChanged, this, &TerminalHints::dim);
    connect(&windows.settings(), &SettingsRegistry::changed, this, &TerminalHints::dim);
}

void TerminalHints::follow(TerminalPane* terminal, PaneId pane)
{
    terminals_.insert(pane, terminal);
    connect(terminal, &QObject::destroyed, this, [this, pane, terminal] { terminals_.removeIf([&](const auto& each) { return each.value() == terminal; }); });
    connect(&terminal->view(), &terminal_view::TerminalView::gridSizeChanged, this, [this, terminal] {
        // Other things change the size too, such as a panel that opens.
        const bool drags = QGuiApplication::mouseButtons() & Qt::LeftButton || resizesWindow();
        if (drags && windows_.settings().value(sizeKey).toBool())
            showSize(*terminal);
    });
    dim();
}

void TerminalHints::dim()
{
    const double dimming = windows_.settings().value(dimmingKey).toInt() / 100.0;
    for (const auto& [pane, terminal] : std::as_const(terminals_).asKeyValueRange()) {
        const TabId tab = windows_.model().tabForPane(pane);
        const bool apart = windows_.model().panes(tab).size() > 1 && windows_.model().tabs().value(tab).activePane != pane;
        terminal->view().setDimming(apart ? dimming : 0);
    }
}

void TerminalHints::showSize(TerminalPane& terminal)
{
    auto* sign = terminal.findChild<QQuickItem*>(u"TerminalSizeSign"_s, Qt::FindDirectChildrenOnly);
    if (!sign) {
        sign = createPage(engine_, u"TerminalSizeSign"_s, {{u"terminal"_s, QVariant::fromValue<QQuickItem*>(&terminal.view())}});
        sign->setParent(&terminal);
        sign->setParentItem(&terminal);
    }
    const terminal_core::Size& size = terminal.view().gridSize();
    QMetaObject::invokeMethod(sign, "show", size.columns, size.rows);
}

} // namespace muxora
