#pragma once

#include "startup_options.hpp"

#include <window_system/layout_model.hpp>

#include <QList>
#include <QObject>

namespace window_system {
class SettingsRegistry;
class WindowManager;
}

namespace muxora {

class SessionRestore;
class SshSetup;
class TerminalSetup;

// Does what the command line asks for, of this process or of one started
// later. Tells the user what could not be done.
class StartupRequests final : public QObject {
    Q_OBJECT

public:
    static void declareSettings(window_system::SettingsRegistry& settings);

    StartupRequests(window_system::WindowManager& windows, TerminalSetup& terminals, SshSetup& ssh, SessionRestore& sessions,
                    QObject* parent = nullptr);

    // Whether to begin with the windows of the last time.
    [[nodiscard]] bool restores(const StartupOptions& options) const;
    // Shows a window with what is to be opened; with nothing, a new one.
    void open(const StartupOptions& options);
    // Scripts and the command, which need what the user's own script sets up.
    // False when one could not be started.
    bool run(const StartupOptions& options);

private:
    struct PendingRequest {
        window_system::WindowId window;
        QString profile;
        QString directory;
    };

    void openPending();

    window_system::WindowManager& windows_;
    TerminalSetup& terminals_;
    SshSetup& ssh_;
    SessionRestore& sessions_;
    QList<PendingRequest> pending_;
};

} // namespace muxora
