#pragma once

#include "completion/command_completion.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <functional>
#include <memory>
#include <unordered_map>

class QQmlEngine;

namespace muxora {

class TerminalAutocompletePane;
class TerminalPane;

// Terminal command autocomplete popup, inline hint, commands and settings.
// Stays completely dormant when disabled: no per-pane state, completion engine,
// history, specs, event filters or popup items exist for disabled terminals.
class TerminalAutocomplete final : public QObject {
    Q_OBJECT

public:
    struct PaneBinding {
        QJsonObject ownSettings;
        QString host; // Empty when this terminal does not support autocomplete (e.g. Telnet, serial, CMD).
        std::function<CommandCompletion::Session()> makeSession;
    };
    using Provider = std::function<PaneBinding(TerminalPane* pane, window_system::PaneId paneId)>;

    static void declareSettings(window_system::SettingsRegistry& settings);

    TerminalAutocomplete(window_system::WindowManager& windows,
                         window_system::QuickWorkspace& workspace,
                         QQmlEngine& engine,
                         QString historyDirectory,
                         QObject* parent = nullptr);
    ~TerminalAutocomplete() override;

    void registerProvider(const QString& contentType, Provider provider);
    // Attaches only when autocomplete is enabled for this pane; allocates nothing otherwise.
    void syncPane(TerminalPane* pane, window_system::PaneId paneId);
    void refreshSettings();

signals:
    // Emitted once all active completion sessions have been released so providers
    // can drop lazy resources (auxiliary SSH channels, local files, worker queues).
    void released();

private:
    friend class TerminalAutocompletePane;

    struct PaneSettings {
        bool enabled = false;
        bool manualOnly = false;
        bool inlineHint = false;
        CommandCompletion::Sources sources;

        friend bool operator==(const PaneSettings&, const PaneSettings&) = default;
    };

    void registerCommands();
    [[nodiscard]] PaneSettings readSettings(const QJsonObject& own) const;
    [[nodiscard]] int historyLimit() const;
    [[nodiscard]] PaneBinding bindPane(TerminalPane* pane, window_system::PaneId paneId) const;
    [[nodiscard]] std::pair<CommandCompletion*, CommandCompletion::SessionId> acquireSession(
        TerminalPane* pane, window_system::PaneId paneId);
    void releaseSession(CommandCompletion::SessionId id);
    void releaseIfIdle();
    [[nodiscard]] TerminalAutocompletePane* activeFor(const window_system::CommandContext& context) const;
    void clearHistory(const QString& host, window_system::WindowId window);

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    QQmlEngine& engine_;
    const QString historyDirectory_;
    bool destroying_ = false;
    int loadedHistoryLimit_ = 0;
    QHash<QString, Provider> providers_;
    std::unique_ptr<CommandCompletion> completion_;
    std::unordered_map<TerminalPane*, std::unique_ptr<TerminalAutocompletePane>> active_;
};

} // namespace muxora
