#include "compose_strip.hpp"

#include "terminal/terminal_pane.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <window_system/interface_appearance.hpp>

#include <QCoreApplication>
#include <QFontInfo>
#include <QTimer>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const QString stripId = u"compose"_s;

} // namespace

ComposeStrip::ComposeStrip(WindowManager& windows, QuickWorkspace& workspace, QQmlEngine& engine, ComposeBar::IsSsh isSsh)
    : windows_(windows)
    , workspace_(workspace)
    , engine_(engine)
    , isSsh_(std::move(isSsh))
{
    workspace.addStrip({.id = stripId, .title = QCoreApplication::translate("Muxora", "Compose bar"),
                        .create = [this](WindowId window) { return create(window); }});
    windows.commands().add({.id = u"terminal.compose"_s, .title = QCoreApplication::translate("Muxora", "Go to the compose bar"),
                            .category = u"terminal"_s,
                            .enabled = [this](const CommandContext& context) { return windows_.toolbarState(context.window, stripId).has_value(); },
                            .execute = [this](const CommandContext& context) {
                                windows_.setToolbarsVisible(context.window, true);
                                windows_.setToolbarVisible(context.window, stripId, true);
                                // Shown for the first time, it is there after that.
                                QTimer::singleShot(0, this, [this, window = context.window] { edit(window); });
                                return true;
                            }});
    connect(&windows.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (!ids.contains(u"terminal.fontFamily")) return;
        for (const auto& bar : std::as_const(bars_)) if (bar) bar->setProperty("fontFamily", fontFamily());
    });
}

QQuickItem* ComposeStrip::create(WindowId window)
{
    auto* bar = new ComposeBar(windows_, workspace_, window, isSsh_, sent_);
    auto* item = createPage(engine_, u"ComposeBar"_s, {{u"bar"_s, QVariant::fromValue<QObject*>(bar)}, {u"fontFamily"_s, fontFamily()}});
    bar->setParent(item);
    bars_.insert(window, item);
    return item;
}

void ComposeStrip::edit(WindowId window)
{
    if (const auto bar = bars_.value(window)) QMetaObject::invokeMethod(bar, "edit");
}

QString ComposeStrip::fontFamily() const
{
    auto font = TerminalPane::usualFont();
    font.setFamilies(interfaceFontFamilies(windows_.settings().value(u"terminal.fontFamily"_s).toString()) + font.families());
    return QFontInfo(prepareFont(font)).family(); // Else Qt looks through all that are installed.
}

} // namespace muxora
