#pragma once

#include "agent/agent.hpp"
#include "sessions/ssh_config/managed_config_sync.hpp"

#include <window_system/window_manager.hpp>

#include <QObject>

namespace muxora {

// Sees to it that the program which lets ssh and others use the keys in Muxora
// runs, or can be started by ssh, while the user wants that.
class AgentControl final : public QObject {
    Q_OBJECT

public:
    // `userDirectory` only when the program would not find it by itself.
    AgentControl(window_system::WindowManager& windows, const QString& program, const QString& userDirectory = {},
                 const QString& pipe = agentPipeName());

    static void declareSettings(window_system::SettingsRegistry& settings);
    [[nodiscard]] static bool wanted(const window_system::SettingsRegistry& settings);

    // For the sessions that others use.
    [[nodiscard]] ssh::KeyAgent agent() const;

signals:
    void changed();

private:
    // `now`: the user has just changed it.
    void follow(bool now);
    void run(const QString& what);
    [[nodiscard]] QString commandForSsh() const; // Empty when ssh cannot start it.
    void report(const QString& problem);

    window_system::WindowManager& windows_;
    QString program_;
    QStringList arguments_;
    QString pipe_;
};

// What the system runs when the user logs in; empty for nothing.
[[nodiscard]] QString loginCommand();
[[nodiscard]] bool setLoginCommand(const QString& command);
// The same file or directory by a name without spaces, empty when it has none.
[[nodiscard]] QString pathWithoutSpaces(const QString& path);

} // namespace muxora
