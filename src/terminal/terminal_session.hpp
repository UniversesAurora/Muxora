#pragma once

#include "terminal/terminal_transport.hpp"

#include <terminal_core/shared_terminal.hpp>

#include "common/retry_waits.hpp"
#include "terminal/file_transfer.hpp"
#include "terminal/output_rules.hpp"
#include "terminal/session_log.hpp"
#include "terminal/terminal_activity.hpp"
#include "terminal/text_conversion.hpp"
#include "terminal/trzsz.hpp"
#include "terminal/zmodem.hpp"
#include <QDateTime>
#include <QObject>
#include <QTimer>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>

namespace muxora {

// Recognizes prompts asking for a password, passphrase or PIN.
// Shared by popup suppression and history recording so both agree.
[[nodiscard]] bool looksLikePasswordPrompt(QStringView text) noexcept;

struct FinishedCommand {
    QString command;             // Empty when the shell does not tell.
    QString directory;           // Where it began, as far as reported.
    std::optional<int> exitCode; // When reported.
    qint64 durationMs = 0;
    std::optional<terminal_core::CommandMark::LineRange> output; // See Terminal::rowsNow().
    bool broadcast = false; // Typed into several terminals at once.
    bool sensitive = false; // Entered at a password prompt or while echo was off.
    int number = 0;         // In this connection, from 1.
    QDateTime startedAt;

    friend bool operator==(const FinishedCommand&, const FinishedCommand&) = default;
};

// What a shell with integration (OSC 133) has told in this connection.
struct ShellState {
    int prompts = 0; // None while it tells nothing.
    int begun = 0;   // Commands.
    int ended = 0;
    FinishedCommand command; // That runs, or the last one.

    [[nodiscard]] bool running() const { return begun > ended; }
};

// A terminal together with what is at its other end. It outlives connections:
// when one ends, the terminal keeps its content and can be connected again.
class TerminalSession final : public QObject {
    Q_OBJECT

public:
    // Returns null and fills error when there is no connection to be had.
    using Connect = std::function<std::unique_ptr<TerminalTransport>(
        const terminal_core::Size& size, TerminalTransport::Callbacks callbacks, QString* error)>;

    TerminalSession(const terminal_core::Options& options, Connect connect, QObject* parent = nullptr);
    ~TerminalSession() override;

    [[nodiscard]] const std::shared_ptr<terminal_core::SharedTerminal>& terminal() const { return terminal_; }

    // Connects, the first time or again after ended(), or without waiting for
    // its turn or the next retry.
    void start(const terminal_core::Size& size);
    [[nodiscard]] bool running() const { return running_; }
    // Whether input reaches the program now (not disconnected, reconnecting or transferring files).
    [[nodiscard]] bool acceptsInput() const;
    // Whether a remote transport is still establishing its connection.
    [[nodiscard]] bool connecting() const { return connecting_; }
    // Actual protocol of the current or last transport; nullopt before the first connection.
    [[nodiscard]] std::optional<TerminalTransport::Protocol> protocol() const { return protocol_; }

    // Asked when the network has failed whether to connect again, for the
    // n-th time in a row. Without it that is up to the user.
    void setRetry(std::function<bool(int attempt)> retry) { retry_ = std::move(retry); }
    // From the failure until there is a program again. What is typed
    // meanwhile was meant for the old one, so the new one does not get it.
    [[nodiscard]] bool retrying() const { return retrying_; }
    void giveUp();
    // Somebody starts it once it is its turn.
    void setWaiting() { waiting_ = true; }
    [[nodiscard]] bool waiting() const { return waiting_; }
    // There was a connection when the application ended last. So a network that
    // is not there yet counts as one that has failed.
    void setMissed() { missed_ = true; }
    // As the user wants, so nothing connects by itself any more.
    void hangUp();
    // Also while a program is running, which that ends.
    void restart(const terminal_core::Size& size);

    // Until stopLog() or the end of this, also over several connections.
    bool startLog(const SessionLog::Options& options, QString* error);
    void stopLog();
    [[nodiscard]] QString logPath() const; // Empty without a log.
    void setTriggers(const QList<Trigger>& triggers);
    void setTextOptions(const TextOptions& options);
    // Sends this whenever nothing has been typed for so long, or never for
    // zero. Only to other computers: nothing ends an idle shell of this one,
    // and cmd and PowerShell take a null character for a key. Neither to
    // full-screen programs nor into a password.
    void setKeepAlive(std::chrono::milliseconds idle, const QByteArray& bytes);
    // Whether to show what the program sends as bytes, to find out what a
    // device does.
    void setShowsBytes(bool shows);
    [[nodiscard]] bool showsBytes() const { return showsBytes_; }
    // Another number for each. What the user chooses for one is not for the next.
    [[nodiscard]] int connection() const { return connection_; }
    // For each connection from the next on.
    void setLoginScript(const LoginScript& script) { loginScript_ = script; }

    // What the user has chosen after filesOffered() and filesRequested(); none
    // cancels. Nothing happens when that transfer is over. Until then the
    // program gets no other input, and Ctrl+C cancels as well.
    void receiveFiles(int transfer, const QString& folder);
    void sendFiles(int transfer, const QStringList& files);
    // Starts an XMODEM or YMODEM transfer when none is under way and the user
    // has chosen something. For XMODEM, `target` is the file to write and
    // `files` has one file; for YMODEM, `target` is the folder.
    void receiveFiles(TransferProtocol protocol, const QString& target);
    void sendFiles(TransferProtocol protocol, const QStringList& files);

    // What the user types and pastes from here on.
    struct RecordedInput {
        QList<terminal_core::TypedInput> typed;
        bool leftOut = false; // What was typed when asked for a password.
    };
    void startRecording();
    RecordedInput stopRecording(); // Empty when nothing was being recorded.

    void setActivityOptions(const TerminalActivity::Options& options);
    [[nodiscard]] TerminalActivity activity() const;
    void activitySeen(); // By the user.

    // What the last terminal in this place showed, from contentToKeep(). Before
    // anything else.
    void showEarlier(const QByteArray& content, const QString& remark);
    // The last rows of the normal screen, no more than fit in the bytes.
    // None without new output since the last time, and while a program has
    // the other screen, except at the end, when it is too late to wait.
    [[nodiscard]] std::optional<QByteArray> contentToKeep(int rows, qsizetype bytes, bool atEnd);

    void resize(const terminal_core::Size& size);
    // See Terminal::clear().
    void clear();
    [[nodiscard]] QStringList runningPrograms() const;
    void setBroadcasting(bool broadcasting);
    [[nodiscard]] bool broadcasting() const { return broadcasting_; }
    // Writes a secret directly to the transport without broadcasting, local echo or logging.
    bool sendSecret(QByteArrayView bytes);
    [[nodiscard]] QString reportedDirectory() const;
    [[nodiscard]] ShellState shell() const;
    [[nodiscard]] QList<FinishedCommand> commands() const;
    void noteCommandSubmitted(const QString& command);
    [[nodiscard]] std::optional<ShellState> submittedCommand() const;
    // Another number once there is more output.
    [[nodiscard]] int outputCount() const { return outputCount_; }

    // Calls back with each line that the program finishes, and that matches if
    // there is a pattern. That is on whichever thread the output arrives, with
    // the terminal locked. Returns what to give to stopWatching().
    quint64 watchLines(const QRegularExpression& pattern, std::function<void(const QString& line)> callback);
    // The same, but once and with the first line in what the program writes
    // from the last input on, also when that line is not finished, such as a
    // question. That may be before this returns.
    quint64 awaitOutput(const QRegularExpression& pattern, std::function<void(const terminal_core::UnreadMatch&)> callback);
    void stopWatching(quint64 id); // Nothing is called any more once this returns.

signals:
    void started();
    // The program is there.
    void opened();
    void ended(const muxora::TransportEnd& end);
    // Instead of ended().
    void retryScheduled(const muxora::TransportEnd& end, int attempt, int seconds);
    // The program wants to replace the clipboard (OSC 52).
    void clipboardRequested(const QString& text);
    // The program says that it is in another directory: a file URL or a path.
    void directoryReported(const QString& location);
    // The program calls the terminal something (OSC 0 and 2).
    void titleReported(const QString& title);
    // See terminal_core::Events.
    void unknownCommand(const QString& content);
    // Only of shells that report command start and end (OSC 133).
    void commandFinished(const muxora::FinishedCommand& command);
    // Once for many changes.
    void activityChanged();
    void bellRang();
    // The log could not be written and has ended.
    void logFailed(const QString& error);
    // What it is to send is sent already.
    void triggered(const muxora::Trigger& trigger, const QStringList& captured);
    // What was typed or pasted was not sent, as the program has long stopped
    // reading. On whichever thread sent it.
    void inputRefused();
    // The program wants to send files (sz), or to get some (rz), with ZMODEM.
    void filesOffered(int transfer);
    void filesRequested(int transfer, bool directory); // A folder with all that is in it, or files.
    // A file transfer started or ended, changing whether normal input is accepted.
    void transferChanged();

private:
    enum class ActiveTransfer { None, Zmodem, Trzsz, Xmodem, Ymodem };

    void send(QByteArrayView bytes); // By the user.
    void report(QByteArrayView bytes); // By the terminal itself.
    [[nodiscard]] bool pass(QByteArrayView bytes); // To the program, of the terminal.
    void take(QByteArrayView bytes); // From the program. With transferMutex_.
    void beginTransfer(ActiveTransfer kind, const std::optional<TrzszTrigger>& trzsz = {}); // With transferMutex_.
    void startTransfer(TransferProtocol protocol, const std::function<void()>& start);
    // Passes on, on the thread of this object, the last of many.
    void post(std::optional<QString>& value, const QString& text, void (TerminalSession::*signal)(const QString&));
    void changeActivity(const std::function<void(TerminalActivity&)>& change);
    void finish(int connection, const TransportEnd& end);
    void cancelTransfer();
    // Leaves the program, and the terminal as programs expect it.
    void leave();
    void beginLogin(const LoginScript& script);
    // Has the terminal report its output if somebody needs it.
    void follow(terminal_core::Terminal& terminal);
    void lineFinished(terminal_core::Terminal& terminal, const QString& text);
    void record(const terminal_core::TypedInput& input);
    void outputTaken(terminal_core::Terminal& terminal, QByteArrayView bytes);
    void type(const QString& text);
    void keepAlive();

    // For awaitOutput(). again: also what was looked at already.
    void lookForAwaited(terminal_core::Terminal& terminal, bool again = false);

    template <typename Found>
    struct Watcher {
        quint64 id = 0;
        QRegularExpression pattern;
        std::function<void(const Found&)> callback;
    };

    Connect connect_;
    LoginScript loginScript_;
    // Used while the terminal is locked.
    std::unique_ptr<SessionLog> log_;
    QList<Trigger> triggers_;
    QList<Watcher<QString>> lineWatchers_;
    QList<Watcher<terminal_core::UnreadMatch>> awaited_;
    quint64 lastWatcher_ = 0;
    LoginScript login_; // Of this connection.
    std::optional<RecordedInput> recorded_;
    bool passwordAsked_ = false; // Kept up to date while recording.
    bool echoing_ = false; // Or triggers would answer what they have sent.
    std::function<bool(int)> retry_;
    QTimer retryTimer_;
    QTimer keepAliveTimer_;
    std::chrono::milliseconds keepAliveIdle_{};
    QByteArray keepAliveBytes_;
    std::atomic<std::chrono::steady_clock::time_point> typedAt_{};
    std::atomic<bool> retrying_ = false;
    std::atomic<bool> connecting_ = false;
    std::atomic<bool> broadcasting_ = false;
    std::atomic<bool> typedPrintable_ = false;
    std::atomic<bool> hasNewOutput_ = false;
    std::atomic<int> outputCount_ = 0;
    bool showsEarlier_ = false;
    bool showsBytes_ = false;
    bool missed_ = false;
    bool waiting_ = false;
    RetryWaits waits_;
    TransportEnd lastEnd_;
    terminal_core::Size size_;
    std::shared_ptr<terminal_core::SharedTerminal> terminal_;
    // Held while the transport is created, so that an answer to its very
    // first output waits until there is something to send it with.
    std::mutex transportMutex_;
    std::unique_ptr<TerminalTransport> transport_;
    TextConversion input_; // Also with this mutex.
    // What the terminal calls must not take it, as it is held while bytes are
    // written to the terminal.
    std::mutex transferMutex_;
    TextConversion output_;
    ZmodemStart transferStart_;
    TrzszStart trzszStart_;
    std::unique_ptr<FileTransfer> transfer_;
    int transferNumber_ = 0; // Of this one, or the last.
    std::atomic<ActiveTransfer> transferring_ = ActiveTransfer::None;
    mutable std::mutex postedMutex_;
    std::optional<QString> clipboardText_; // Not passed on yet, as the next.
    std::optional<QString> directory_;
    std::optional<QString> title_;
    QString reportedHost_;
    QString currentDirectory_;
    ShellState shell_;
    QList<FinishedCommand> commands_;
    std::optional<ShellState> submitted_;
    std::chrono::steady_clock::time_point commandStart_;
    TerminalActivity activity_;
    bool activityPosted_ = false;
    std::atomic<int> connection_ = 0;
    std::atomic<bool> running_ = false;
    std::optional<TerminalTransport::Protocol> protocol_;
};

} // namespace muxora
