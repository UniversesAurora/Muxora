#pragma once

#include <terminal_core/terminal.hpp>

#include <QList>
#include <QString>
#include <chrono>
#include <optional>

namespace muxora {

// What goes on in a terminal, for a user who looks elsewhere: put together
// from what its programs and its shell report.
class TerminalActivity {
public:
    using Time = std::chrono::steady_clock::time_point;
    // The more it needs the user, the later.
    enum class State { Idle, Done, Working, Error, Waiting };

    struct Options {
        // Commands that ran at least that long are worth a notice.
        std::optional<std::chrono::seconds> longCommand;
        // Whether programs may tell their state and send notices.
        bool programsReport = true;
    };
    void setOptions(const Options& options) { options_ = options; }

    void programStatus(const terminal_core::ProgramStatus& status);
    void progressChanged(const terminal_core::Progress& progress) { progress_ = progress; }
    void commandMark(const terminal_core::CommandMark& mark, Time now);
    void notified(const QString& title, const QString& body);
    void rang();
    // The connection has left (ending or entering retry): running progress and
    // active program state end, while unread Done/Error notices stay.
    void disconnected();
    // The connection has ended, with it all that ran there.
    void ended(const QString& text, bool failed);
    // The user has seen it: what is over does not count any more.
    void seen();

    // How often something has happened that the user is waiting for or that
    // waits for them. A bell may mean anything, so it does not count.
    [[nodiscard]] int calls() const { return calls_; }
    [[nodiscard]] const QString& reason() const { return reason_; } // For the latest call.
    // Of the program that needs the user most.
    [[nodiscard]] State state() const;
    [[nodiscard]] QString message() const;
    [[nodiscard]] terminal_core::Progress progress() const;
    [[nodiscard]] int unread() const { return unread_; }
    [[nodiscard]] const QString& notice() const { return notice_; } // The latest.

private:
    struct Record {
        QString id;
        State state = State::Idle;
        QString message;
        int percent = -1;
    };
    [[nodiscard]] const Record* foremost() const;
    void addNotice(const QString& text);
    void call(const QString& reason);
    void programsEnded();

    Options options_;
    QList<Record> records_; // The latest last.
    terminal_core::Progress progress_;
    std::optional<Time> commandStarted_;
    QString command_;
    int unread_ = 0;
    int calls_ = 0;
    QString reason_;
    QString notice_;
};

} // namespace muxora
