#pragma once

#include "terminal/terminal_session.hpp"

#include <QElapsedTimer>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>

namespace muxora {

class TerminalPane;

// A terminal connects when it is first shown. This does not wait for that.
void startTerminal(TerminalPane& pane);

// Each of them starts the terminal, and is false when what is typed would not
// reach a program now.
bool typeText(TerminalPane& pane, const QString& text);
bool typeKeys(TerminalPane& pane, const QList<terminal_core::KeyInput>& keys);
bool pasteText(TerminalPane& pane, const QString& text);

enum class MouseResult : quint8 {
    Sent,
    NotConnected,
    NotWanted,
    OutOfScreen,
};
MouseResult clickTerminal(TerminalPane& pane, qint64 row, int column, terminal_core::MouseInput::Button button,
                          int count = 1, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
MouseResult scrollTerminal(TerminalPane& pane, qint64 row, int column, int lines);

// Each text is a character that stands for itself, or keys as for shortcuts.
[[nodiscard]] std::optional<QList<terminal_core::KeyInput>> keysFrom(const QStringList& texts);

enum class CommandStart : quint8 {
    Begun,
    NotConnected,
    Busy,         // Another command runs, or is about to.
    HalfTyped,    // The user has begun to type one.
    SeveralLines, // The shell would run each by itself.
};
// Types a command and Enter at the prompt. Whether the first ones of its
// reasons apply is only known of shells with integration.
CommandStart runCommand(TerminalPane& pane, const QString& command);

// Waits for the first of several things in a terminal. Deletes itself when it
// is over, and who deletes it earlier ends it.
class TerminalWait final : public QObject {
    Q_OBJECT

public:
    struct For {
        // A line in what the program writes from the last input on.
        std::optional<QRegularExpression> text = {};
        // The one that runs, or that runCommand() has begun, when this is what
        // the shell had told before.
        std::optional<ShellState> command = {};
        // No output for so long; when quietBehindText is true, only with the
        // cursor behind some text, as at prompts and questions.
        std::optional<std::chrono::milliseconds> quiet = {};
        bool quietBehindText = true;
        bool disconnected = false; // Or connected again.
        bool connected = false; // No longer connecting.
        // What its login asks the user now, if anything.
        std::function<QString()> question = {};
        std::chrono::milliseconds time{};
    };
    enum class End : quint8 { Text, Command, Quiet, Disconnected, Connected, Question, Closed, Time };
    struct Result {
        End end = End::Time;
        terminal_core::UnreadMatch match = {};
    };

    // Calls back once, and not before this returns.
    TerminalWait(TerminalPane& pane, const For& wanted, std::function<void(const Result&)> over, QObject* parent);
    ~TerminalWait() override;

private:
    void look();
    void finish(const Result& result);

    QPointer<TerminalPane> pane_;
    For wanted_;
    std::function<void(const Result&)> over_;
    quint64 watcher_ = 0;
    QTimer timer_;
    QTimer looks_;
    int output_ = 0;
    QElapsedTimer sinceOutput_;
};

} // namespace muxora
