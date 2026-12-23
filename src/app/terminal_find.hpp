#pragma once

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QObject>

class QQmlEngine;

namespace muxora {

class TerminalPane;

// Looking for a text in one terminal, with a bar over its corner. It lasts
// until the bar is closed.
class TerminalFind final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString result READ result NOTIFY resultChanged)

public:
    // For every terminal of the workspace.
    static void addCommands(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, QQmlEngine& engine);

    TerminalFind(TerminalPane& pane, window_system::WindowManager& windows, QQmlEngine& engine);

    [[nodiscard]] QString result() const;
    // Starts with what is selected in the terminal, or goes on.
    void edit();
    Q_INVOKABLE void search(const QString& text);
    Q_INVOKABLE void go(bool newer);
    Q_INVOKABLE void close();

signals:
    void resultChanged();

private:
    TerminalPane& pane_;
    QQuickItem* bar_ = nullptr;
    bool empty_ = true;
};

} // namespace muxora
