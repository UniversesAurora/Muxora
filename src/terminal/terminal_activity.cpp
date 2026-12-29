#include "terminal_activity.hpp"

#include <QCoreApplication>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {

using terminal_core::CommandMark;
using terminal_core::ProgramStatus;
using terminal_core::Progress;

namespace {

constexpr qsizetype longestText = 200;   // Enough for a line in a list.
constexpr qsizetype mostRecords = 64;    // The least that the protocol asks for.

// Any program can have written it, also one on a server: one line, without
// what would reorder or hide the text around it.
QString plain(QString text)
{
    text.truncate(longestText * 4);
    text.removeIf([](QChar c) { return c.category() == QChar::Other_Format; });
    text = text.simplified();
    return text.size() > longestText ? text.first(longestText - 1) + u'…' : text;
}

QString duration(std::chrono::seconds time)
{
    const auto seconds = time.count();
    if (seconds < 60)
        return QCoreApplication::translate("Muxora", "%1 s").arg(seconds);
    if (seconds < 3600)
        return QCoreApplication::translate("Muxora", "%1 min %2 s").arg(seconds / 60).arg(seconds % 60);
    return QCoreApplication::translate("Muxora", "%1 h %2 min").arg(seconds / 3600).arg(seconds / 60 % 60);
}

QString need(ProgramStatus::Need need)
{
    switch (need) {
    case ProgramStatus::Need::Permission: return QCoreApplication::translate("Muxora", "Waits for your permission");
    case ProgramStatus::Need::Answer: return QCoreApplication::translate("Muxora", "Waits for your answer");
    case ProgramStatus::Need::Login: return QCoreApplication::translate("Muxora", "Waits for you to log in");
    case ProgramStatus::Need::Unknown: break;
    }
    return QCoreApplication::translate("Muxora", "Waits for you");
}

} // namespace

void TerminalActivity::programStatus(const ProgramStatus& status)
{
    records_.removeIf([&](const Record& record) {
        return record.id == status.id
            || (status.state == ProgramStatus::State::Clear && (status.id.isEmpty() || record.id.startsWith(status.id + u'/')));
    });
    if (status.state == ProgramStatus::State::Clear || !options_.programsReport)
        return;
    Record record{status.id, State::Idle, plain(status.message), status.percent};
    switch (status.state) {
    case ProgramStatus::State::Working: record.state = State::Working; break;
    case ProgramStatus::State::Done: record.state = State::Done; break;
    case ProgramStatus::State::Error: record.state = State::Error; break;
    case ProgramStatus::State::Blocked:
        record.state = State::Waiting;
        if (record.message.isEmpty())
            record.message = need(status.need);
        break;
    default: break;
    }
    if (const QString title = plain(status.title); !title.isEmpty())
        record.message = record.message.isEmpty() ? title : title + u": "_s + record.message;
    if (records_.size() == mostRecords)
        records_.removeFirst();
    records_.append(record);
    if (record.state == State::Waiting || record.state == State::Done || record.state == State::Error)
        call(!record.message.isEmpty()        ? record.message
             : record.state == State::Done ? QCoreApplication::translate("Muxora", "Done")
                                           : QCoreApplication::translate("Muxora", "Failed"));
}

void TerminalActivity::commandMark(const CommandMark& mark, Time now)
{
    if (mark.kind == CommandMark::Kind::OutputStart) {
        commandStarted_ = now;
        command_ = plain(mark.commandLine);
        return;
    }
    if (mark.kind == CommandMark::Kind::InputStart)
        return;
    // A shell may show its next prompt without saying that the command ended.
    programsEnded();
    if (!commandStarted_)
        return;
    const auto time = std::chrono::duration_cast<std::chrono::seconds>(now - *commandStarted_);
    commandStarted_.reset();
    if (!options_.longCommand || time < *options_.longCommand)
        return;
    const int code = mark.exitCode.value_or(0);
    const QString text = code == 0
        ? QCoreApplication::translate("Muxora", "Finished after %1").arg(duration(time))
        : QCoreApplication::translate("Muxora", "Failed with exit code %1 after %2").arg(code).arg(duration(time));
    addNotice(command_.isEmpty() ? text : text + u": "_s + command_);
}

void TerminalActivity::notified(const QString& title, const QString& body)
{
    if (!options_.programsReport)
        return;
    const QString first = plain(title), second = plain(body);
    addNotice(first.isEmpty() || second.isEmpty() ? first + second : first + u": "_s + second);
}

void TerminalActivity::rang()
{
    ++unread_;
    notice_ = QCoreApplication::translate("Muxora", "The bell rang");
}

void TerminalActivity::disconnected()
{
    programsEnded();
    commandStarted_.reset();
}

void TerminalActivity::ended(const QString& text, bool failed)
{
    disconnected();
    // As the program itself: what its parts have reported is still true.
    records_.removeIf([](const Record& record) { return record.id.isEmpty(); });
    records_.append({QString(), failed ? State::Error : State::Done, plain(text)});
    call(plain(text));
}

void TerminalActivity::seen()
{
    records_.removeIf([](const Record& record) { return record.state == State::Done || record.state == State::Error; });
    unread_ = 0;
    notice_.clear();
}

void TerminalActivity::addNotice(const QString& text)
{
    ++unread_;
    notice_ = text;
    call(text);
}

void TerminalActivity::call(const QString& reason)
{
    ++calls_;
    reason_ = reason;
}

void TerminalActivity::programsEnded()
{
    progress_ = {};
    records_.removeIf([](const Record& record) { return record.state != State::Done && record.state != State::Error; });
}

const TerminalActivity::Record* TerminalActivity::foremost() const
{
    // Of several that work, the one that tells how far it is.
    const auto weight = [](const Record& record) { return std::pair(record.state, record.percent >= 0); };
    const auto record = std::max_element(records_.crbegin(), records_.crend(),
                                         [&](const Record& a, const Record& b) { return weight(a) < weight(b); });
    return record == records_.crend() ? nullptr : &*record;
}

TerminalActivity::State TerminalActivity::state() const
{
    const Record* record = foremost();
    return record ? record->state : State::Idle;
}

QString TerminalActivity::message() const
{
    const Record* record = foremost();
    return record ? record->message : QString();
}

Progress TerminalActivity::progress() const
{
    const Record* record = foremost();
    if (progress_.state == Progress::State::None && record && record->percent >= 0)
        return {Progress::State::Normal, record->percent};
    return progress_;
}

} // namespace muxora
