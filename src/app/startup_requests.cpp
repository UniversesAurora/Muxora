#include "startup_requests.hpp"

#include "session_restore.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"
#include "workspace_host/placeholder_content.hpp"

#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;
using Kind = StartupOptions::Request::Kind;

namespace {

const QString restoreWithRequests = u"workbench.restoreSessionsWithRequests"_s;

} // namespace

void StartupRequests::declareSettings(SettingsRegistry& settings)
{
    settings.add({.category = u"terminal/restart"_s,
                  .id = restoreWithRequests,
                  .title = QCoreApplication::translate("Muxora", "Also open the windows of the last time when started to open something"),
                  .description = QCoreApplication::translate("Muxora", "When the command line names a server, a profile or a directory."),
                  .defaultValue = true});
}

StartupRequests::StartupRequests(WindowManager& windows, TerminalSetup& terminals, SshSetup& ssh, SessionRestore& sessions,
                                 QObject* parent)
    : QObject(parent), windows_(windows), terminals_(terminals), ssh_(ssh), sessions_(sessions)
{
    connect(&terminals_, &TerminalSetup::extraDetectionFinished, this, &StartupRequests::openPending);
}

bool StartupRequests::restores(const StartupOptions& options) const
{
    return options.restore.value_or(sessions_.wanted() && (!options.opens() || windows_.settings().value(restoreWithRequests).toBool()));
}

void StartupRequests::open(const StartupOptions& options)
{
    const bool nothing = options.requests.isEmpty() && options.command.isEmpty();
    const bool isNew = options.newWindow || nothing || windows_.model().windows().isEmpty();
    if (!isNew && !options.opens())
        return;
    const WindowId window = isNew ? createInitialWindow(windows_) : windows_.context().window;
    QStringList missing;
    bool deferred = false;
    for (const auto& [kind, name] : options.requests) {
        if (kind == Kind::Script)
            continue;
        if (kind == Kind::Terminal && terminals_.isPendingProfile(name)) {
            pending_.append({window, name, options.directory});
            deferred = true;
            continue;
        }
        const bool opened = kind == Kind::Terminal
            ? terminals_.open(window, name, options.directory)
            : ssh_.openIn(window, SessionCatalog::sessionId(name).isEmpty() ? ssh_.catalog().referenceTo(name) : name, options.remoteDirectory);
        if (opened)
            sessions_.takeInTurn(windows_.context(window).pane);
        else
            missing << name;
    }
    if (windows_.context(window).tab.isNull() && !deferred)
        populateInitialWorkspace(windows_, window);
    windows_.activateWindow(window);
    if (!missing.isEmpty())
        windows_.setStatus(window, QCoreApplication::translate("Muxora", "There is no such server or profile: %1").arg(missing.join(u", "_s)));
}

void StartupRequests::openPending()
{
    if (pending_.isEmpty())
        return;
    QMap<WindowId, QStringList> missingByWindow;
    QList<WindowId> touchedWindows;
    for (const auto& item : std::exchange(pending_, {})) {
        if (!windows_.model().window(item.window))
            continue;
        if (!touchedWindows.contains(item.window))
            touchedWindows << item.window;
        if (terminals_.open(item.window, item.profile, item.directory))
            sessions_.takeInTurn(windows_.context(item.window).pane);
        else
            missingByWindow[item.window] << item.profile;
    }
    for (const WindowId window : touchedWindows) {
        if (windows_.context(window).tab.isNull())
            populateInitialWorkspace(windows_, window);
        if (const QStringList missing = missingByWindow.value(window); !missing.isEmpty())
            windows_.setStatus(window, QCoreApplication::translate("Muxora", "There is no such server or profile: %1").arg(missing.join(u", "_s)));
    }
}

bool StartupRequests::run(const StartupOptions& options)
{
    for (const auto& [kind, name] : options.requests) {
        if (kind == Kind::Script)
            windows_.execute(u"lua.run"_s, {{u"file"_s, name}}); // Says itself what is wrong.
    }
    return options.command.isEmpty() || windows_.execute(options.command);
}

} // namespace muxora
