#pragma once

#include <window_system/quick_workspace.hpp>

#include <QObject>
#include <QPointer>
#include <QSet>
#include <functional>

namespace window_system {
class SettingsRegistry;
}

namespace muxora {

class TerminalPane;

// Connects many terminals, some at a time: those of a layout that is restored,
// and on a command those that have ended. What the user sees comes first, then
// what was seen last.
class SessionRestore final : public QObject {
    Q_OBJECT

public:
    static void declareSettings(window_system::SettingsRegistry& settings);

    SessionRestore(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, QObject* parent = nullptr);

    // Whether the user wants the windows of the last time at all.
    [[nodiscard]] bool wanted() const;
    // Terminals that are created meanwhile are those of the last time.
    void during(const std::function<void()>& restoreLayout);
    // This one was just opened, together with others: they connect some at a
    // time as well, whatever the user wants after a restart.
    void takeInTurn(window_system::PaneId pane) { opened_.insert(pane); }
    void follow(TerminalPane* terminal, window_system::PaneId pane);
    // Its login does not go on before the user has answered something, or
    // somebody else has logged in.
    void loginWaits(window_system::PaneId pane) { settled(pane); }

private:
    struct Entry {
        window_system::PaneId pane;
        QPointer<TerminalPane> terminal;
        bool starting = false;
    };
    [[nodiscard]] bool hasEndedTerminals() const;
    bool restartEnded();
    void enqueue(window_system::PaneId pane, TerminalPane* terminal);
    void begin();
    void startNext();
    // It needs no turn, or none any more.
    void settled(window_system::PaneId pane);
    [[nodiscard]] QList<Entry>::iterator find(window_system::PaneId pane);
    // As large as what is shown in its place now.
    [[nodiscard]] QSizeF sizeFor(window_system::PaneId pane) const;
    void showProgress();

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    bool restoring_ = false;
    QSet<window_system::PaneId> opened_; // Their terminals are created later.
    QList<Entry> queue_; // The next one first.
    qsizetype count_ = 0; // With those that are done.
};

} // namespace muxora
