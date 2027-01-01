#pragma once

#include "devices/device_targets.hpp"
#include "devices/device_transport.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QHash>
#include <QObject>

namespace muxora {

// Terminals that are reached without SSH: opening them, and what their user
// can tell the other side besides typing.
class DeviceConnections final : public QObject {
    Q_OBJECT

public:
    // `contentType` is that of their panes.
    DeviceConnections(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, const QString& contentType,
                      QObject* parent);

    [[nodiscard]] std::unique_ptr<TerminalTransport> open(window_system::PaneId pane, const TelnetTarget& target, const QByteArray& terminal,
                                                          const terminal_core::Size& size, TerminalTransport::Callbacks callbacks);
    [[nodiscard]] std::unique_ptr<TerminalTransport> open(window_system::PaneId pane, const RawTarget& target,
                                                          TerminalTransport::Callbacks callbacks);
    // At the speed that the user has chosen in this terminal since.
    [[nodiscard]] std::unique_ptr<TerminalTransport> open(window_system::PaneId pane, const SerialTarget& target,
                                                          TerminalTransport::Callbacks callbacks);
    // Once the terminal is closed, or connected in another way.
    void forget(window_system::PaneId pane) { connections_.remove(pane); }

    // Offers the usual ones, `first` at the top.
    void chooseBaudRate(window_system::WindowId window, const QString& port, int first, std::function<void(int baudRate)> chosen);

signals:
    void baudRateChanged(window_system::PaneId pane, const muxora::SerialTarget& now);

private:
    struct Connection {
        DeviceTransport::Access access;
        // Only of serial ports. They differ once the user has chosen another speed.
        std::optional<SerialTarget> asked = {};
        std::optional<SerialTarget> used = {};
    };
    void addCommands(const QString& contentType);
    bool applyBaudRate(window_system::WindowId window, window_system::PaneId pane, const QString& port, int rate);
    bool changeBaudRate(const window_system::CommandContext& context);
    // Since the user was asked, it may have been closed or connected elsewhere.
    [[nodiscard]] bool isAt(window_system::PaneId pane, const QString& port) const;

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    QHash<window_system::PaneId, Connection> connections_;
};

} // namespace muxora
