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
    // It listens at `pipe` when it runs with these arguments. It follows
    // the setting by itself too, also when Muxora does not run.
    AgentControl(window_system::WindowManager& windows, const QString& program, const QStringList& arguments, const QString& pipe);
    ~AgentControl() override;

    static void declareSettings(window_system::SettingsRegistry& settings);
    [[nodiscard]] static bool wanted(const window_system::SettingsRegistry& settings);

    [[nodiscard]] bool running() const { return running_; }
    void start();
    void turnOn();

    // For the sessions that others use.
    [[nodiscard]] ssh::KeyAgent agent() const;

signals:
    void changed();

private:
    void follow();
    [[nodiscard]] QString statusText() const;
    [[nodiscard]] QString commandForSsh() const; // Empty when ssh cannot start it.
    void report(const QString& problem);

    window_system::WindowManager& windows_;
    QString program_;
    QStringList arguments_;
    QString pipe_;
    std::unique_ptr<QObject> watch_;
    bool running_ = false;
};

// What the system runs when the user logs in; empty for nothing.
[[nodiscard]] QString loginCommand();
[[nodiscard]] bool setLoginCommand(const QString& command);
// The same file or directory by a name without spaces, empty when it has none.
[[nodiscard]] QString pathWithoutSpaces(const QString& path);

} // namespace muxora
