#pragma once

#include <terminal_core/terminal.hpp>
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
    Q_PROPERTY(bool matchCase READ matchCase NOTIFY optionsChanged)
    Q_PROPERTY(bool wholeWord READ wholeWord NOTIFY optionsChanged)
    Q_PROPERTY(bool regularExpression READ regularExpression NOTIFY optionsChanged)

public:
    // For every terminal of the workspace.
    static void addCommands(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, QQmlEngine& engine);

    TerminalFind(TerminalPane& pane, window_system::WindowManager& windows, QQmlEngine& engine);

    [[nodiscard]] QString result() const;
    [[nodiscard]] bool matchCase() const { return pattern_.caseSensitive; }
    [[nodiscard]] bool wholeWord() const { return pattern_.wholeWord; }
    [[nodiscard]] bool regularExpression() const { return pattern_.regularExpression; }
    // Starts with what is selected in the terminal, or goes on.
    void edit();
    Q_INVOKABLE void search(const QString& text);
    Q_INVOKABLE void toggleMatchCase();
    Q_INVOKABLE void toggleWholeWord();
    Q_INVOKABLE void toggleRegularExpression();
    Q_INVOKABLE void go(bool newer);
    Q_INVOKABLE void close();

signals:
    void resultChanged();
    void optionsChanged();

private:
    void toggle(bool terminal_core::SearchPattern::*option);

    TerminalPane& pane_;
    QQuickItem* bar_ = nullptr;
    terminal_core::SearchPattern pattern_;
};

} // namespace muxora
