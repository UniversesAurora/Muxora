#include "ai_terminal_tools.hpp"

#include "ai_targets.hpp"
#include "control/terminal_control.hpp"
#include "control/terminal_info.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QMap>

using namespace std::chrono_literals;
using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

using terminal_core::Terminal;
using LineRange = terminal_core::CommandMark::LineRange;
using End = TerminalWait::End;

constexpr qint64 mostRows = 2'000;
constexpr qsizetype mostFound = 100;
constexpr int usualHistoryRows = 200;
// What is waited for before the AI gets to see what there is.
constexpr int usualSeconds = 30;
constexpr auto readyTime = 10s;
constexpr auto settleTime = 3s;
// Without output for so long, it probably waits for somebody. Commands that
// their shell tells about can take their time.
constexpr auto quietAfterKeys = 300ms;
constexpr auto quietWithoutShell = 1s;
constexpr auto quietInCommand = 5s;

struct Target {
    PaneId id;
    TerminalPane* pane;
};

// Everything that a call goes on with after it has waited.
struct Work {
    QPointer<TerminalPane> pane;
    PaneId id;
    const WindowManager& windows;
    AiAnswer& answer;
    std::optional<qint64> firstRow = {}; // By its number, where what it has done begins.
};

Target terminalOf(const AiCall& call, const WindowManager& windows, const QuickWorkspace& workspace)
{
    const PaneId id = targetOf(call, windows).pane;
    auto* pane = qobject_cast<TerminalPane*>(workspace.content(id));
    if (!pane)
        throw AiError{u"This is no terminal. state_read lists what is open; terminals have a \"type\"."_s};
    return {id, pane};
}

QRegularExpression expressionOf(const QString& pattern)
{
    const QRegularExpression expression(pattern);
    if (!expression.isValid())
        throw AiError{u"\"%1\" is not a valid regular expression: %2"_s.arg(pattern, expression.errorString())};
    return expression;
}

// The end of these rows, as far as it is not too much. Says which it gives.
QString read(const Terminal& terminal, qint64 first, qint64 last, qint64 top, QJsonObject& facts)
{
    const qint64 wanted = first;
    first = std::max(first, last - mostRows + 1);
    QString text = terminal.textOfRows(first, last);
    while (text.size() > mostAiText && first < last) {
        first += std::max<qint64>(1, (last - first + 1) * (text.size() - mostAiText) / text.size());
        text = terminal.textOfRows(first, last);
    }
    facts.insert("rows"_L1, QJsonArray{top + first, top + last});
    if (first > wanted)
        facts.insert("left_out"_L1, u"Rows %1 to %2 were too much. terminal_read with what \"history\" and from gives them."_s.arg(top + wanted).arg(top + first - 1));
    return text;
}

// The screen, without the empty rows below the cursor.
QString readScreen(Terminal& terminal, QJsonObject& facts)
{
    const auto cursor = terminal.cursor();
    int last = terminal.bufferSize().rows - 1;
    while (last > cursor.row && terminal.rowTexts(last, last).join(QString()).isEmpty())
        --last;
    if (terminal.alternateScreen()) {
        facts.insert("full_screen"_L1, true);
        facts.insert("cursor"_L1, QJsonObject{{u"row"_s, cursor.row}, {u"column"_s, cursor.column}});
        return terminal.textOfRows(0, last);
    }
    return read(terminal, 0, last, terminal.numberOfRow(0), facts);
}

// Of the command that runs or the last one. None without the shell's integration.
std::optional<QString> readOutput(Terminal& terminal, const ShellState& shell, QJsonObject& facts)
{
    const auto output = shell.running() ? terminal.outputSoFar() : shell.command.output;
    const auto rows = output ? terminal.rowsNow(*output) : std::nullopt;
    return rows ? std::optional(read(terminal, rows->from, rows->to, output->from - rows->from, facts)) : std::nullopt;
}

QJsonObject factsOf(const Work& work)
{
    const TerminalInfo info = terminalInfo(*work.pane, work.windows.paneOptions(work.id));
    const ShellState shell = work.pane->session().shell();
    QJsonObject facts{{u"terminal"_s, shortId(work.id)}, {u"status"_s, info.status}};
    if (!info.directory.isEmpty())
        facts.insert("directory"_L1, info.directory);
    if (shell.running())
        facts.insert("running"_L1, shell.command.command);
    return facts;
}

void addCommand(const ShellState& shell, QJsonObject& facts)
{
    facts.insert("command"_L1, shell.command.command);
    if (shell.command.exitCode)
        facts.insert("exit_code"_L1, *shell.command.exitCode);
    facts.insert("seconds"_L1, double(shell.command.durationMs) / 1000);
}

// The number and the text of each row of the screen.
QMap<qint64, QString> rowsOf(Terminal& terminal)
{
    QMap<qint64, QString> rows;
    const QStringList texts = terminal.rowTexts(0, terminal.cursor().row);
    for (qsizetype row = 0; row < texts.size(); ++row)
        rows.insert(terminal.numberOfRow(row), texts[row]);
    return rows;
}

// The screen from the first row on that is different now: programs also write
// above the cursor, as when they move through a list.
QString readChanged(Terminal& terminal, const QMap<qint64, QString>& before, QJsonObject& facts)
{
    if (terminal.alternateScreen())
        return readScreen(terminal, facts);
    const qint64 last = terminal.cursor().row;
    const qint64 top = terminal.numberOfRow(0);
    qint64 first = 0;
    while (first < last && before.value(top + first) == terminal.rowTexts(first, first).join(QString()))
        ++first;
    return read(terminal, first, last, top, facts);
}

// What has come of waiting, with the output.
void tell(const Work& work, const TerminalWait::Result& result, const ShellState& before)
{
    if (!work.pane || result.end == End::Closed)
        return work.answer.fail(u"The terminal was closed."_s);
    TerminalSession& session = work.pane->session();
    const ShellState shell = session.shell();
    const bool ended = shell.ended > before.ended;
    QJsonObject facts = factsOf(work);
    switch (result.end) {
    case End::Text:
        facts.insert("result"_L1, u"text appeared"_s);
        facts.insert("line"_L1, result.match.line);
        break;
    case End::Command: facts.insert("result"_L1, u"command ended"_s); break;
    case End::Quiet: facts.insert("result"_L1, shell.running()
        ? u"still running, but quiet; it may wait for input"_s
        : u"quiet; it has ended or waits for input"_s); break;
    case End::Disconnected: facts.insert("result"_L1, u"terminal disconnected"_s); break;
    case End::Time: facts.insert("result"_L1, u"still running; terminal_wait waits on"_s); break;
    case End::Closed: break;
    }
    if (ended)
        addCommand(shell, facts);
    const QString text = session.terminal()->access([&](Terminal& terminal) {
        if (terminal.alternateScreen())
            return readScreen(terminal, facts);
        if (shell.running() || ended) {
            if (const auto output = readOutput(terminal, shell, facts))
                return *output;
            if (ended)
                return QString(); // It has written nothing.
        }
        const auto rows = work.firstRow ? terminal.rowsNow({*work.firstRow, *work.firstRow}) : std::nullopt;
        return rows ? read(terminal, rows->from, terminal.cursor().row, *work.firstRow - rows->from, facts)
                    : readScreen(terminal, facts);
    });
    work.answer.give(facts, text);
}

std::chrono::seconds timeOf(const AiCall& call)
{
    return std::chrono::seconds(std::clamp(call.arguments["seconds"_L1].toInt(usualSeconds), 1, int(mostAiTime.count())));
}

// Until its shell shows a prompt. Without integration: until it looks like that.
void whenReady(const Work& work, std::function<void()> go)
{
    startTerminal(*work.pane);
    const ShellState shell = work.pane->session().shell();
    if (shell.prompts > 0)
        return go();
    new TerminalWait(*work.pane, {.command = shell, .quiet = quietWithoutShell, .disconnected = true, .time = readyTime},
                     [work, go](const TerminalWait::Result& result) {
        if (result.end == End::Closed || result.end == End::Disconnected)
            return work.answer.fail(u"The terminal is not connected. state_read shows its status."_s);
        go();
    }, &work.answer);
}

void run(Work work, const AiCall& call)
{
    TerminalSession& session = work.pane->session();
    const ShellState before = session.shell();
    work.firstRow = session.terminal()->access([](Terminal& terminal) { return terminal.numberOfRow(terminal.cursor().row); });
    switch (runCommand(*work.pane, call.arguments["command"_L1].toString())) {
    case CommandStart::Begun: break;
    case CommandStart::NotConnected:
        return work.answer.fail(u"The terminal takes no input now: it is not connected, or transfers a file. state_read shows its status."_s);
    case CommandStart::Busy:
        return work.answer.fail(u"\"%1\" is running there. Wait for it with terminal_wait, answer it with terminal_input, or use another terminal."_s
                                    .arg(before.command.command));
    case CommandStart::HalfTyped:
        return work.answer.fail(u"The user has begun to type something at this prompt, so nothing was typed. Use another terminal or ask them."_s);
    case CommandStart::SeveralLines:
        return work.answer.fail(u"This shell would run each line by itself. Give one line."_s);
    }
    new TerminalWait(*work.pane, {.command = before, .quiet = before.prompts > 0 ? quietInCommand : quietWithoutShell,
                                  .disconnected = true, .time = timeOf(call)},
                     [work, before](const TerminalWait::Result& result) { tell(work, result, before); }, &work.answer);
}

void wait(const Work& work, const AiCall& call)
{
    const QString pattern = call.arguments["text"_L1].toString();
    const ShellState shell = work.pane->session().shell();
    TerminalWait::For wanted{.disconnected = true, .time = timeOf(call)};
    if (!pattern.isEmpty())
        wanted.text = expressionOf(pattern);
    if (shell.running())
        wanted.command = shell;
    else if (pattern.isEmpty() && shell.prompts > 0)
        return tell(work, {End::Command}, {}); // It has ended already.
    else if (pattern.isEmpty())
        wanted.quiet = quietWithoutShell;
    new TerminalWait(*work.pane, wanted, [work, shell](const TerminalWait::Result& result) { tell(work, result, shell); }, &work.answer);
}

void type(const Work& work, const AiCall& call)
{
    const QString text = call.arguments["text"_L1].toString();
    const QStringList names = call.arguments["keys"_L1].toVariant().toStringList();
    const auto keys = keysFrom(names);
    if (!names.isEmpty() && !keys)
        throw AiError{u"Unknown keys: %1. Examples: \"Enter\", \"Ctrl+C\", \"Up\", \"Esc\", \"F5\", \"y\"."_s.arg(names.join(u", "_s))};
    if (text.isEmpty() && !keys)
        throw AiError{u"Give text, keys or both."_s};
    TerminalSession& session = work.pane->session();
    const ShellState shell = session.shell();
    const auto [asked, rows] = session.terminal()->access([](Terminal& terminal) {
        const auto cursor = terminal.cursor();
        return std::pair(terminal.rowTexts(cursor.row, cursor.row, 0, cursor.column).join(QString()), rowsOf(terminal));
    });
    if (!text.isEmpty() && looksLikePasswordPrompt(asked))
        throw AiError{u"It asks for a password there. Only the user may type that: ask them to."_s};
    if ((!text.isEmpty() && !typeText(*work.pane, text)) || (keys && !typeKeys(*work.pane, *keys)))
        throw AiError{u"The terminal takes no input now: it is not connected, or transfers a file. state_read shows its status."_s};
    new TerminalWait(*work.pane, {.quiet = quietAfterKeys, .time = settleTime}, [work, shell, rows](const TerminalWait::Result& result) {
        if (!work.pane || result.end == End::Closed)
            return work.answer.fail(u"The terminal was closed."_s);
        QJsonObject facts = factsOf(work);
        if (const ShellState now = work.pane->session().shell(); now.ended > shell.ended)
            addCommand(now, facts);
        const QString changed = work.pane->session().terminal()->access([&](Terminal& terminal) { return readChanged(terminal, rows, facts); });
        work.answer.give(facts, changed);
    }, &work.answer);
}

void find(const Work& work, const AiCall& call)
{
    const terminal_core::SearchPattern pattern{.text = call.arguments["find"_L1].toString(), .regularExpression = true};
    (void)expressionOf(pattern.text);
    QJsonObject facts = factsOf(work);
    const QJsonArray found = work.pane->session().terminal()->access([&](Terminal& terminal) {
        const qint64 top = terminal.numberOfRow(0);
        const qint64 from = call.arguments.contains("from"_L1) ? call.arguments["from"_L1].toInteger() - top : -terminal.bufferSize().historyRows;
        QJsonArray rows;
        for (const auto& each : terminal.find(pattern, from, mostFound))
            rows.append(QJsonObject{{u"row"_s, top + each.row}, {u"text"_s, terminal.textOfRows(each.row, each.endRow).trimmed()}});
        return rows;
    });
    facts.insert("found"_L1, found);
    if (found.size() == mostFound)
        facts.insert("more"_L1, u"There may be more. Give a later row as from."_s);
    work.answer.give(facts);
}

void readTerminal(const Work& work, const AiCall& call)
{
    if (!call.arguments["find"_L1].toString().isEmpty())
        return find(work, call);
    const QString what = call.arguments["what"_L1].toString(u"screen"_s);
    const ShellState shell = work.pane->session().shell();
    QJsonObject facts = factsOf(work);
    const QString text = work.pane->session().terminal()->access([&](Terminal& terminal) {
        if (what == u"output") {
            if (shell.begun == 0)
                throw AiError{u"The shell there does not tell where output begins, or has run no command yet. Read the screen or the history."_s};
            if (!shell.running())
                addCommand(shell, facts);
            return readOutput(terminal, shell, facts).value_or(QString());
        }
        if (what == u"screen")
            return readScreen(terminal, facts);
        if (terminal.alternateScreen())
            throw AiError{u"A program fills the screen now, which has no history. Read the screen."_s};
        const qint64 top = terminal.numberOfRow(0);
        const qint64 oldest = -terminal.bufferSize().historyRows, newest = terminal.cursor().row;
        const qint64 rows = call.arguments["rows"_L1].toInt(usualHistoryRows);
        const qint64 first = std::clamp(call.arguments.contains("from"_L1) ? call.arguments["from"_L1].toInteger() - top : newest - rows + 1,
                                        oldest, newest);
        facts.insert("oldest_row"_L1, top + oldest);
        facts.insert("newest_row"_L1, top + newest);
        return read(terminal, first, std::min(first + rows - 1, newest), top, facts);
    });
    work.answer.give(facts, text);
}

} // namespace

void addTerminalTools(AiAccess& access, WindowManager& windows, const QuickWorkspace& workspace)
{
    const auto add = [&](const QString& name, const QString& action, auto work) {
        access.addTool(name, action, [&windows, &workspace, work](const AiCall& call, AiAnswer& answer) {
            const Target target = terminalOf(call, windows, workspace);
            work(Work{target.pane, target.id, windows, answer}, call);
        });
    };
    add(u"terminal_read"_s, {}, readTerminal);
    add(u"terminal_wait"_s, {}, wait);
    add(u"terminal_run"_s, QCoreApplication::translate("Muxora", "Run a command in a terminal"), [](const Work& work, const AiCall& call) { whenReady(work, [work, call] { run(work, call); }); });
    add(u"terminal_input"_s, QCoreApplication::translate("Muxora", "Type in a terminal"), type);
}

} // namespace muxora
