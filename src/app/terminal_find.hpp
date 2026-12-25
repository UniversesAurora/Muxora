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

    // Of a terminal; null while nothing is looked for there.
    static TerminalFind* of(const TerminalPane& pane);
    static TerminalFind& open(TerminalPane& pane, QQmlEngine& engine);

    TerminalFind(TerminalPane& pane, QQmlEngine& engine);
    ~TerminalFind() override;

    [[nodiscard]] QString result() const;
    [[nodiscard]] bool matchCase() const { return pattern_.caseSensitive; }
    [[nodiscard]] bool wholeWord() const { return pattern_.wholeWord; }
    [[nodiscard]] bool regularExpression() const { return pattern_.regularExpression; }
    // Starts with what is selected in the terminal, or goes on. While marking,
    // it goes from the user's place to the next one below or above, and back
    // there when the bar is closed before a place was accepted.
    void edit(bool below = false);
    // The same for a whole word, which has been accepted already.
    void findWord(const QString& word, bool below);
    // To the next place in that direction, or in the other one.
    void goOn(bool reverse) { go(below_ != reverse); }
    Q_INVOKABLE void search(const QString& text);
    Q_INVOKABLE void toggleMatchCase();
    Q_INVOKABLE void toggleWholeWord();
    Q_INVOKABLE void toggleRegularExpression();
    Q_INVOKABLE void go(bool newer);
    Q_INVOKABLE void accept(bool newer);
    Q_INVOKABLE void close();

signals:
    void resultChanged();
    void optionsChanged();

private:
    void look();
    void toggle(bool terminal_core::SearchPattern::*option);

    TerminalPane& pane_;
    QQuickItem* bar_ = nullptr;
    terminal_core::SearchPattern pattern_;
    bool below_ = false;
    bool looked_ = false; // Since the last edit().
};

} // namespace muxora
