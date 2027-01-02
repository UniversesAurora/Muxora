#include "ai_terminal_tools.hpp"

#include "ai_targets.hpp"
#include "control/terminal_control.hpp"
#include "control/terminal_info.hpp"
#include "control/terminal_text.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMap>
#include <algorithm>
#include <functional>
#include <memory>

using namespace std::chrono_literals;
using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

using terminal_core::MouseInput;
using terminal_core::Terminal;
using LineRange = terminal_core::CommandMark::LineRange;
using End = TerminalWait::End;

constexpr qsizetype usualMostFound = 20;
constexpr qsizetype mostFound = 100;
constexpr int usualHistoryRows = 200;
constexpr qsizetype mostShownOfCommand = 200; // In the list of them.
// What is waited for before the AI gets to see what there is.
constexpr int usualSeconds = 30;
constexpr auto readyTime = 10s;
constexpr auto settleTime = 3s;
// Without output for so long, it probably waits for somebody. Commands that
// their shell tells about can take their time.
constexpr auto quietAfterKeys = 300ms;
constexpr auto quietWithoutShell = 1s;
constexpr auto quietInCommand = 5s;

const auto noInputText = u"The terminal takes no input now: it is not connected, or transfers a file. state_read shows its status."_s;

struct Target {
    PaneId id;
    TerminalPane* pane;
};

using LoginQuestion = std::function<QString(PaneId)>;

// Everything that a call goes on with after it has waited.
struct Work {
    QPointer<TerminalPane> pane;
    PaneId id;
    const WindowManager& windows;
    AiAnswer& answer;
    LoginQuestion loginQuestion;
    std::optional<qint64> firstRow = {}; // By its number, where what it has done begins.
};

Target terminalAt(const AiCall& call, const QString& wantedTarget, const WindowManager& windows, const QuickWorkspace& workspace)
{
    AiCall each = call;
    if (!wantedTarget.isEmpty())
        each.arguments.insert("target"_L1, wantedTarget);
    const PaneId id = targetOf(each, windows).pane;
    auto* pane = qobject_cast<TerminalPane*>(workspace.content(id));
    if (!pane)
        throw AiError{u"This is no terminal. state_read lists what is open; terminals have a \"type\"."_s};
    return {id, pane};
}

Target terminalOf(const AiCall& call, const WindowManager& windows, const QuickWorkspace& workspace)
{
    return terminalAt(call, {}, windows, workspace);
}

// Where something is typed or waited for. Without a target that would be the
// terminal of the AI program itself, which only ends when it does.
Target otherTerminalOf(const AiCall& call, const WindowManager& windows, const QuickWorkspace& workspace)
{
    const Target target = terminalOf(call, windows, workspace);
    if (target.id == call.terminal && call.arguments["target"_L1].toString().isEmpty())
        throw AiError{u"You run in this terminal yourself. Give another one as \"target\": state_read lists them, session_open opens one."_s};
    return target;
}

QRegularExpression expressionOf(const QString& pattern, bool caseSensitive = true)
{
    const QRegularExpression expression(
        pattern, caseSensitive ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
    if (!expression.isValid())
        throw AiError{u"\"%1\" is not a valid regular expression: %2"_s.arg(pattern, expression.errorString())};
    return expression;
}

QString hexColor(terminal_core::Rgb rgb)
{
    return u"#%1"_s.arg(rgb & 0xffffff, 6, 16, QLatin1Char('0'));
}

QJsonObject segmentJson(const TextSegment& segment)
{
    QJsonObject shown{{u"column"_s, segment.column}, {u"text"_s, segment.text}};
    if (segment.foreground)
        shown.insert("foreground"_L1, hexColor(segment.foreground));
    if (segment.background)
        shown.insert("background"_L1, hexColor(segment.background));
    if (segment.bold)
        shown.insert("bold"_L1, true);
    if (segment.italic)
        shown.insert("italic"_L1, true);
    if (segment.underline != terminal_core::Underline::None)
        shown.insert("underline"_L1, true);
    if (segment.inverse)
        shown.insert("inverse"_L1, true);
    if (segment.faint)
        shown.insert("faint"_L1, true);
    if (segment.strikeOut)
        shown.insert("strikeout"_L1, true);
    if (!segment.link.isEmpty())
        shown.insert("link"_L1, segment.link);
    return shown;
}

QJsonObject styledRowJson(const StyledRow& row)
{
    QJsonArray segments;
    for (const TextSegment& segment : row.segments)
        segments.append(segmentJson(segment));
    return {{u"row"_s, row.row}, {u"segments"_s, segments}};
}

void insertTerminalGeometry(Terminal& terminal, QJsonObject& facts)
{
    const qint64 top = rowNumberTop(terminal);
    const auto cursor = terminal.cursor();
    const auto size = terminal.bufferSize();
    if (terminal.alternateScreen())
        facts.insert("full_screen"_L1, true);
    facts.insert("cursor"_L1, QJsonObject{{u"row"_s, top + cursor.row}, {u"column"_s, cursor.column}});
    facts.insert("size"_L1, QJsonObject{{u"columns"_s, size.columns}, {u"rows"_s, size.rows}});
}

void insertReadFacts(Terminal& terminal, const ReadResult& result, QJsonObject& facts)
{
    if (result.rows) {
        const qint64 top = rowNumberTop(terminal);
        facts.insert("rows"_L1, QJsonArray{result.rows->from, result.rows->to});
        if (result.nextColumn) {
            facts.insert("next"_L1, result.rows->to);
            facts.insert("next_column"_L1, *result.nextColumn);
        } else { // The program may go on with the row of the cursor.
            facts.insert("next"_L1, std::min(result.rows->to + 1, top + terminal.cursor().row));
        }
    }
    if (result.leftOut) {
        facts.insert("left_out"_L1,
                     u"Rows %1 to %2 were too much. terminal_read with what \"history\" and from %1 gives them."_s
                         .arg(result.leftOut->from)
                         .arg(result.leftOut->to));
    }
}

QString readRows(Terminal& terminal, qint64 first, qint64 last, QJsonObject& facts)
{
    const ReadResult result = readTerminalText(terminal, {.slice = {.baseFirst = first, .baseLast = last}, .maxText = mostAiText});
    insertReadFacts(terminal, result, facts);
    return result.text;
}

// The screen, without the empty rows below the cursor.
QString readScreen(Terminal& terminal, QJsonObject& facts)
{
    insertTerminalGeometry(terminal, facts);
    const LineRange screen = screenRowRange(terminal);
    return readRows(terminal, screen.from, screen.to, facts);
}

QJsonObject factsOf(const Work& work, const ShellState& shell)
{
    const TerminalInfo info = terminalInfo(*work.pane, work.windows.paneOptions(work.id));
    QJsonObject facts{{u"terminal"_s, shortId(work.id)}, {u"status"_s, info.status}};
    if (const QString question = work.loginQuestion(work.id); !question.isEmpty())
        facts.insert("asks_user"_L1, loginDialogText(question));
    if (!info.directory.isEmpty())
        facts.insert("directory"_L1, info.directory);
    if (shell.running()) {
        facts.insert("running"_L1, shell.command.command);
        if (shell.command.number > 0)
            facts.insert("command_number"_L1, shell.command.number);
    }
    return facts;
}

void addCommand(const FinishedCommand& command, QJsonObject& facts)
{
    if (command.number > 0)
        facts.insert("command_number"_L1, command.number);
    facts.insert("command"_L1, command.command);
    if (command.exitCode)
        facts.insert("exit_code"_L1, *command.exitCode);
    facts.insert("seconds"_L1, double(command.durationMs) / 1000);
}

// The number and the text of each row of the screen.
QMap<qint64, QString> rowsOf(Terminal& terminal)
{
    QMap<qint64, QString> rows;
    if (terminal.alternateScreen())
        return rows;
    const QStringList texts = terminal.rowTexts(0, screenRowRange(terminal).to);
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
    insertTerminalGeometry(terminal, facts);
    const qint64 last = screenRowRange(terminal).to;
    const qint64 top = terminal.numberOfRow(0);
    qint64 first = 0;
    while (first < std::min<qint64>(last, terminal.cursor().row) && before.value(top + first) == terminal.rowTexts(first, first).join(QString()))
        ++first;
    return readRows(terminal, first, last, facts);
}

// What has come of waiting, with the output.
void tell(const Work& work, const TerminalWait::Result& result, const ShellState& before)
{
    if (!work.pane || result.end == End::Closed)
        return work.answer.fail(u"The terminal was closed."_s);
    TerminalSession& session = work.pane->session();
    const ShellState shell = session.shell();
    // The one that was waited for. The user may have run others since.
    std::optional<FinishedCommand> command;
    if (shell.ended > before.ended) {
        const QList<FinishedCommand> commands = session.commands();
        const auto it = std::ranges::find(commands, before.ended + 1, &FinishedCommand::number);
        command = it != commands.cend() ? *it : commands.constLast();
    }
    QJsonObject facts = factsOf(work, shell);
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
    case End::Question: facts.insert("result"_L1, u"waiting for the login"_s); break;
    case End::Connected:
    case End::Closed: break;
    }
    if (command)
        addCommand(*command, facts);
    const QString text = session.terminal()->access([&](Terminal& terminal) {
        insertTerminalGeometry(terminal, facts);
        if (terminal.alternateScreen()) {
            const LineRange screen = screenRowRange(terminal);
            return readRows(terminal, screen.from, screen.to, facts);
        }
        const auto output = command ? command->output : shell.running() ? terminal.outputSoFar() : std::nullopt;
        if (const auto rows = output ? terminal.rowsNow(*output) : std::nullopt)
            return readRows(terminal, rows->from, rows->to, facts);
        if (command)
            return QString(); // It has written nothing.
        const auto rows = work.firstRow ? terminal.rowsNow({*work.firstRow, *work.firstRow}) : std::nullopt;
        if (rows)
            return readRows(terminal, rows->from, screenRowRange(terminal).to, facts);
        const LineRange screen = screenRowRange(terminal);
        return readRows(terminal, screen.from, screen.to, facts);
    });
    work.answer.give(facts, text);
}

std::chrono::seconds secondsOf(const QJsonValue& given)
{
    return std::min<std::chrono::seconds>(std::chrono::seconds(given.toInteger(usualSeconds)), mostAiTime);
}

// Nothing is typed before: it would get lost, or reach the wrong program.
void whenConnected(const Work& work, std::function<void()> go)
{
    startTerminal(*work.pane);
    if (!work.pane->session().connecting())
        return go();
    new TerminalWait(*work.pane, {.disconnected = true, .connected = true, .question = std::bind_front(work.loginQuestion, work.id), .time = readyTime}, [work, go = std::move(go)](const TerminalWait::Result& result) {
        if (result.end == End::Connected)
            return go();
        const QString question = work.loginQuestion(work.id);
        work.answer.fail(question.isEmpty() ? noInputText : u"Nothing was typed: "_s + loginDialogText(question)); }, &work.answer);
}

// Until its shell shows a prompt. Without integration: until it looks like that.
void whenReady(const Work& work, std::function<void()> go)
{
    const ShellState shell = work.pane->session().shell();
    if (shell.prompts > 0)
        return go();
    new TerminalWait(*work.pane, {.command = shell, .quiet = quietWithoutShell, .disconnected = true, .time = readyTime}, [work, go = std::move(go)](const TerminalWait::Result& result) {
        if (result.end == End::Closed || result.end == End::Disconnected)
            return work.answer.fail(u"The terminal is not connected. state_read shows its status."_s);
        go(); }, &work.answer);
}

void run(Work work, const AiCall& call)
{
    const auto limit = secondsOf(call.arguments["seconds"_L1]);
    TerminalSession& session = work.pane->session();
    const ShellState before = session.shell();
    const QString command = call.arguments["command"_L1].toString();
    work.firstRow = session.terminal()->access([](Terminal& terminal) { return rowNumberTop(terminal) + terminal.cursor().row; });
    switch (runCommand(*work.pane, command)) {
    case CommandStart::Begun: break;
    case CommandStart::NotConnected:
        return work.answer.fail(noInputText);
    case CommandStart::Busy:
        return work.answer.fail(u"\"%1\" is running there. Wait for it with terminal_wait, answer it with terminal_input, or use another terminal."_s
                                    .arg(session.submittedCommand().value_or(before).command.command));
    case CommandStart::HalfTyped:
        return work.answer.fail(u"The user has begun to type something at this prompt, so nothing was typed. Use another terminal or ask them."_s);
    case CommandStart::SeveralLines:
        return work.answer.fail(u"This shell would run each line by itself. Give one line."_s);
    }

    if (limit == 0s) {
        QJsonObject facts = factsOf(work, session.shell());
        facts.insert("result"_L1, u"started"_s);
        facts.insert("running"_L1, command);
        if (before.prompts > 0)
            facts.insert("command_number"_L1, before.begun + 1);
        return work.answer.give(facts);
    }

    new TerminalWait(*work.pane, {.command = before, .quiet = before.prompts > 0 ? quietInCommand : quietWithoutShell, .disconnected = true, .time = limit}, [work, before](const TerminalWait::Result& result) { tell(work, result, before); }, &work.answer);
}

void waitTerminals(const AiCall& call, AiAnswer& answer, const WindowManager& windows, const QuickWorkspace& workspace,
                   const LoginQuestion& loginQuestion)
{
    if (call.arguments.contains("target"_L1) && call.arguments.contains("targets"_L1))
        throw AiError{u"Give either \"target\" or \"targets\", not both."_s};

    QList<Target> targets;
    if (call.arguments.contains("targets"_L1)) {
        for (const QJsonValue& item : call.arguments["targets"_L1].toArray()) {
            const Target target = terminalAt(call, item.toString(), windows, workspace);
            if (std::ranges::none_of(targets, [&](const Target& t) { return t.id == target.id; }))
                targets.append(target);
        }
    } else {
        targets.append(otherTerminalOf(call, windows, workspace));
    }

    const QString pattern = call.arguments["text"_L1].toString();
    const std::optional<QRegularExpression> expression = pattern.isEmpty() ? std::nullopt : std::optional(expressionOf(pattern));
    std::optional<std::chrono::milliseconds> explicitQuiet;
    if (const QJsonValue given = call.arguments["quiet_ms"_L1]; !given.isUndefined())
        explicitQuiet = std::chrono::milliseconds(given.toInteger());
    const auto limit = secondsOf(call.arguments["seconds"_L1]);

    QList<ShellState> beforeShells;
    QList<TerminalWait::For> wanteds;
    beforeShells.reserve(targets.size());
    wanteds.reserve(targets.size());

    for (const Target& target : targets) {
        TerminalSession& session = target.pane->session();
        const ShellState shell = session.shell();
        if (!session.running() && !session.retrying() && !session.waiting()) // Nothing comes by itself.
            return tell(Work{target.pane, target.id, windows, answer, loginQuestion}, {End::Disconnected}, shell);
        const auto submitted = session.submittedCommand();
        TerminalWait::For wanted{.text = expression, .disconnected = true, .question = std::bind_front(loginQuestion, target.id), .time = limit};
        if (explicitQuiet) {
            wanted.quiet = *explicitQuiet;
            wanted.quietBehindText = false;
        }
        if (shell.running()) {
            wanted.command = shell;
            beforeShells.append(shell);
        } else if (submitted) {
            wanted.command = *submitted;
            beforeShells.append(*submitted);
        } else if (!expression && !explicitQuiet && shell.prompts > 0) {
            ShellState before = shell;
            before.ended = std::max(0, shell.ended - 1);
            return tell(Work{target.pane, target.id, windows, answer, loginQuestion}, {End::Command}, before); // It has ended already.
        } else {
            if (!expression && !explicitQuiet)
                wanted.quiet = quietWithoutShell;
            beforeShells.append(shell);
        }
        wanteds.append(std::move(wanted));
    }

    auto* group = new QObject(&answer);
    const auto done = std::make_shared<bool>(false);
    for (qsizetype i = 0; i < targets.size(); ++i) {
        const Work work{targets[i].pane, targets[i].id, windows, answer, loginQuestion};
        const ShellState& before = beforeShells[i];
        new TerminalWait(*work.pane, wanteds[i], [group, done, work, before](const TerminalWait::Result& result) {
            if (std::exchange(*done, true))
                return;
            delete group; // Stops all other waits immediately.
            tell(work, result, before); }, group);
    }
}

struct InputStep {
    enum class Kind : quint8 { Text, Keys, Paste, Click, Scroll, Wait, Quiet };

    Kind kind = Kind::Text;
    qsizetype step = 0; // Of those given: one can have a text and keys.
    QString text;
    QList<terminal_core::KeyInput> keys;
    qint64 row = 0;
    int column = 0;
    MouseInput::Button button = MouseInput::Button::Left;
    int count = 1;
    Qt::KeyboardModifiers modifiers = Qt::NoModifier;
    int lines = 0;
    QRegularExpression pattern;
    std::chrono::milliseconds time{}; // To wait at most, or to be quiet.
};

QList<terminal_core::KeyInput> parseKeys(const QJsonValue& value)
{
    const QStringList names = value.toVariant().toStringList();
    if (names.isEmpty())
        throw AiError{u"\"keys\" cannot be empty."_s};
    const auto keys = keysFrom(names);
    if (!keys)
        throw AiError{u"Unknown keys: %1. Examples: \"Enter\", \"Ctrl+C\", \"Up\", \"Esc\", \"F5\", \"y\"."_s.arg(names.join(u", "_s))};
    return *keys;
}

Qt::KeyboardModifiers modifiersFrom(const QJsonArray& names)
{
    Qt::KeyboardModifiers modifiers = Qt::NoModifier;
    modifiers.setFlag(Qt::ControlModifier, names.contains("Ctrl"_L1));
    modifiers.setFlag(Qt::AltModifier, names.contains("Alt"_L1));
    modifiers.setFlag(Qt::ShiftModifier, names.contains("Shift"_L1));
    modifiers.setFlag(Qt::MetaModifier, names.contains("Meta"_L1));
    return modifiers;
}

// A text, lines to paste and keys go together, in this order.
QList<InputStep> typedIn(const QJsonObject& object)
{
    QList<InputStep> typed;
    if (const QString text = object["text"_L1].toString(); !text.isEmpty())
        typed.append({.kind = InputStep::Kind::Text, .text = text});
    if (const QString lines = object["paste"_L1].toString(); !lines.isEmpty())
        typed.append({.kind = InputStep::Kind::Paste, .text = lines});
    if (object.contains("keys"_L1))
        typed.append({.kind = InputStep::Kind::Keys, .keys = parseKeys(object["keys"_L1])});
    return typed;
}

InputStep otherStep(const QJsonObject& object, const QString& action)
{
    if (action == "click"_L1) {
        const QJsonValue click = object["click"_L1];
        const QString button = click["button"_L1].toString();
        return {.kind = InputStep::Kind::Click,
                .row = click["row"_L1].toInteger(),
                .column = click["column"_L1].toInt(),
                .button = button == "middle"_L1  ? MouseInput::Button::Middle
                          : button == "right"_L1 ? MouseInput::Button::Right
                                                 : MouseInput::Button::Left,
                .count = click["count"_L1].toInt(1),
                .modifiers = modifiersFrom(click["modifiers"_L1].toArray())};
    }
    if (action == "scroll"_L1) {
        const QJsonValue scroll = object["scroll"_L1];
        return {.kind = InputStep::Kind::Scroll, .row = scroll["row"_L1].toInteger(), .column = scroll["column"_L1].toInt(), .lines = scroll["lines"_L1].toInt()};
    }
    if (action == "wait"_L1)
        return {.kind = InputStep::Kind::Wait, .pattern = expressionOf(object["wait"_L1].toString()), .time = secondsOf(object["seconds"_L1])};
    return {.kind = InputStep::Kind::Quiet, .time = std::chrono::milliseconds(object["quiet_ms"_L1].toInteger())};
}

QList<InputStep> stepsOf(const QJsonObject& object)
{
    const QList<InputStep> typed = typedIn(object);
    QStringList others;
    for (const QString& key : {u"click"_s, u"scroll"_s, u"wait"_s, u"quiet_ms"_s}) {
        if (object.contains(key))
            others.append(key);
    }
    if (others.size() > 1 || (!others.isEmpty() && !typed.isEmpty()))
        throw AiError{u"What comes first? Give click, scroll, wait and quiet_ms each as a step of its own; only text, paste and keys go together."_s};
    if (object.contains("seconds"_L1) && !object.contains("wait"_L1))
        throw AiError{u"\"seconds\" in a step belongs only with \"wait\"."_s};
    if (others.isEmpty()) {
        if (typed.isEmpty())
            throw AiError{u"A step does nothing. Give it one of: text, paste, keys, click, scroll, wait, quiet_ms."_s};
        return typed;
    }
    return {otherStep(object, others.first())};
}

struct StepRun {
    Work work;
    QList<InputStep> steps;
    bool explicitSteps = false;
    ShellState beforeShell;
    QMap<qint64, QString> beforeRows;
    QElapsedTimer elapsed;
    int connection = 0; // What is meant for one program is not for the next.
    qsizetype index = 0;

    [[nodiscard]] qsizetype done() const { return index < steps.size() ? steps[index].step : steps.constLast().step + 1; }
};

QString priorText(const StepRun& state)
{
    return state.explicitSteps ? u" (%1 steps were done)"_s.arg(state.done()) : QString();
}

void addLastEnded(const StepRun& state, QJsonObject& facts)
{
    const TerminalSession& session = state.work.pane->session();
    if (const auto commands = session.commands(); session.shell().ended > state.beforeShell.ended && !commands.isEmpty())
        addCommand(commands.constLast(), facts);
}

void finishStopped(const StepRun& state, const QString& reason)
{
    if (!state.work.pane)
        return state.work.answer.fail(u"The terminal was closed."_s + priorText(state));
    QJsonObject facts = factsOf(state.work, state.work.pane->session().shell());
    facts.insert("done"_L1, state.done());
    facts.insert("result"_L1, u"stopped after %1 steps: %2"_s.arg(state.done()).arg(reason));
    addLastEnded(state, facts);
    const QString screen = state.work.pane->session().terminal()->access([&](Terminal& terminal) {
        return readScreen(terminal, facts);
    });
    state.work.answer.give(facts, screen);
}

void finishInputDone(const StepRun& state)
{
    if (!state.work.pane)
        return state.work.answer.fail(u"The terminal was closed."_s + priorText(state));
    QJsonObject facts = factsOf(state.work, state.work.pane->session().shell());
    if (state.explicitSteps)
        facts.insert("done"_L1, state.done());
    addLastEnded(state, facts);
    const QString changed = state.work.pane->session().terminal()->access([&](Terminal& terminal) {
        return readChanged(terminal, state.beforeRows, facts);
    });
    state.work.answer.give(facts, changed);
}

void runSteps(const std::shared_ptr<StepRun>& state)
{
    while (state->index < state->steps.size()) {
        if (!state->work.pane)
            return finishStopped(*state, {});
        if (state->work.pane->session().connection() != state->connection)
            return finishStopped(*state, u"terminal disconnected"_s);
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(mostAiTime - state->elapsed.durationElapsed());
        if (remaining <= 0ms)
            return finishStopped(*state, u"time limit reached"_s);

        const InputStep& step = state->steps[state->index];
        const QString prior = priorText(*state);

        switch (step.kind) {
        case InputStep::Kind::Text:
            if (!typeText(*state->work.pane, step.text))
                return state->work.answer.fail(noInputText + prior);
            ++state->index;
            break;
        case InputStep::Kind::Keys:
            if (!typeKeys(*state->work.pane, step.keys))
                return state->work.answer.fail(noInputText + prior);
            ++state->index;
            break;
        case InputStep::Kind::Paste:
            if (!pasteText(*state->work.pane, step.text))
                return state->work.answer.fail(noInputText + prior);
            ++state->index;
            break;
        case InputStep::Kind::Click:
        case InputStep::Kind::Scroll: {
            const MouseResult result = step.kind == InputStep::Kind::Click
                                           ? clickTerminal(*state->work.pane, step.row, step.column, step.button, step.count, step.modifiers)
                                           : scrollTerminal(*state->work.pane, step.row, step.column, step.lines);
            switch (result) {
            case MouseResult::Sent:
                ++state->index;
                break;
            case MouseResult::NotConnected:
                return state->work.answer.fail(noInputText + prior);
            case MouseResult::NotWanted:
                return state->work.answer.fail(u"The program in this terminal has not requested mouse input.%1"_s.arg(prior));
            case MouseResult::OutOfScreen:
                return state->work.answer.fail(u"Row %1, column %2 is outside the screen.%3"_s.arg(step.row).arg(step.column).arg(prior));
            }
            break;
        }
        case InputStep::Kind::Wait: {
            const auto limit = std::min(remaining, step.time);
            new TerminalWait(*state->work.pane, {.text = step.pattern, .disconnected = true, .time = limit}, [state](const TerminalWait::Result& result) {
                if (result.end == End::Text) {
                    ++state->index;
                    return runSteps(state);
                }
                const QString why = result.end == End::Disconnected
                    ? u"terminal disconnected"_s
                    : u"timed out waiting for \"%1\""_s.arg(state->steps[state->index].pattern.pattern());
                finishStopped(*state, why); }, &state->work.answer);
            return;
        }
        case InputStep::Kind::Quiet: {
            new TerminalWait(*state->work.pane, {.quiet = step.time, .quietBehindText = false, .disconnected = true, .time = remaining}, [state](const TerminalWait::Result& result) {
                if (result.end == End::Quiet) {
                    ++state->index;
                    return runSteps(state);
                }
                const QString why = result.end == End::Disconnected
                    ? u"terminal disconnected"_s
                    : u"time limit reached before output became quiet"_s;
                finishStopped(*state, why); }, &state->work.answer);
            return;
        }
        }
    }

    const auto last = state->steps.constLast().kind;
    if (last == InputStep::Kind::Wait || last == InputStep::Kind::Quiet)
        return finishInputDone(*state);
    const auto remaining = std::max<std::chrono::milliseconds>(
        1ms, std::chrono::duration_cast<std::chrono::milliseconds>(mostAiTime - state->elapsed.durationElapsed()));
    new TerminalWait(*state->work.pane, {.quiet = quietAfterKeys, .time = std::min<std::chrono::milliseconds>(settleTime, remaining)}, [state](const TerminalWait::Result&) { finishInputDone(*state); }, &state->work.answer);
}

QList<InputStep> givenSteps(const AiCall& call)
{
    const bool hasSteps = call.arguments.contains("steps"_L1);
    QList<InputStep> steps = typedIn(call.arguments);
    if (hasSteps == !steps.isEmpty())
        throw AiError{u"Give either text, paste and keys, or steps."_s};
    const QJsonArray given = call.arguments["steps"_L1].toArray();
    for (qsizetype i = 0; i < given.size(); ++i) {
        for (InputStep& step : stepsOf(given[i].toObject())) {
            step.step = i;
            steps.append(std::move(step));
        }
    }
    return steps;
}

void type(const Work& work, const QList<InputStep>& steps, bool explicitSteps)
{
    TerminalSession& session = work.pane->session();
    auto state = std::make_shared<StepRun>(StepRun{
        .work = work,
        .steps = steps,
        .explicitSteps = explicitSteps,
        .beforeShell = session.shell(),
        .beforeRows = session.terminal()->access([](Terminal& terminal) { return rowsOf(terminal); }),
        .elapsed = {},
        .connection = session.connection(),
    });
    state->elapsed.start();
    runSteps(state);
}

void readTerminal(const Work& work, const AiCall& call)
{
    const bool hasWhat = call.arguments.contains("what"_L1);
    const QString what = call.arguments["what"_L1].toString(u"screen"_s);
    const bool hasCommand = call.arguments.contains("command"_L1);
    const bool hasFrom = call.arguments.contains("from"_L1);
    const bool hasRows = call.arguments.contains("rows"_L1);
    const bool hasColumn = call.arguments.contains("column"_L1);
    const bool hasColumns = call.arguments.contains("columns"_L1);
    const bool hasCharacters = call.arguments.contains("characters"_L1);
    const bool hasFind = call.arguments.contains("find"_L1);
    const bool hasForm = call.arguments.contains("form"_L1);
    const QString formText = call.arguments["form"_L1].toString(u"text"_s);

    if (hasColumns && hasCharacters)
        throw AiError{u"Give either \"columns\" or \"characters\", not both."_s};
    if (hasCharacters && hasForm && formText != "text"_L1)
        throw AiError{u"\"characters\" gives plain text; omit \"form\" or use \"text\"."_s};
    if (hasCommand && hasWhat && what != "output"_L1)
        throw AiError{u"\"command\" is only for what \"output\"."_s};

    const QString effectiveWhat = !hasWhat && hasCommand ? u"output"_s
                                  : !hasWhat && hasFind  ? u"all"_s
                                                         : what;

    FindOptions find;
    if (hasFind) {
        if (effectiveWhat == "commands"_L1 || effectiveWhat == "selection"_L1)
            throw AiError{u"\"find\" searches rows (\"screen\", \"history\" or \"output\"), not \"%1\"."_s.arg(effectiveWhat)};
        const bool caseSensitive = call.arguments["case_sensitive"_L1].toBool(false);
        find = {.pattern = expressionOf(call.arguments["find"_L1].toString(), caseSensitive),
                .before = call.arguments["before"_L1].toInt(),
                .after = call.arguments["after"_L1].toInt(),
                .newestFirst = call.arguments["newest_first"_L1].toBool(false),
                .most = std::min<qsizetype>(call.arguments["most"_L1].toInteger(usualMostFound), mostFound),
                .maxText = mostAiText};
        if (call.arguments.contains("until"_L1))
            find.until = expressionOf(call.arguments["until"_L1].toString(), caseSensitive);
    }

    TerminalSession& session = work.pane->session();
    QJsonObject facts = factsOf(work, session.shell());
    const QString text = session.terminal()->access([&](Terminal& terminal) {
        insertTerminalGeometry(terminal, facts);
        const qint64 top = rowNumberTop(terminal);
        const auto buffer = terminal.bufferSize();

        if (effectiveWhat == "commands"_L1) {
            QJsonArray array;
            for (const ListedCommand& command : listCommands(session, terminal)) {
                QJsonObject item{{u"number"_s, command.number},
                                 {u"command"_s, command.command.left(mostShownOfCommand)},
                                 {u"seconds"_s, double(command.durationMs) / 1000},
                                 {u"directory"_s, command.directory},
                                 {u"started_at"_s, command.startedAt.toString(Qt::ISODate)}};
                if (command.exitCode)
                    item.insert("exit_code"_L1, *command.exitCode);
                if (command.rows)
                    item.insert("rows"_L1, QJsonArray{command.rows->from, command.rows->to});
                array.append(item);
            }
            facts.insert("commands"_L1, array);
            return QString();
        }

        if (effectiveWhat == "selection"_L1) {
            facts.insert("selected"_L1, terminal.hasSelection());
            QString selected = terminal.selectedText();
            if (selected.size() > mostAiText) {
                selected = selected.right(mostAiText);
                facts.insert("left_out"_L1, u"The selection exceeded the size limit; showing its end."_s);
            }
            return selected;
        }

        RowSlice slice;
        if (effectiveWhat == "screen"_L1) {
            const LineRange screen = screenRowRange(terminal);
            slice = {.baseFirst = screen.from, .baseLast = screen.to, .allowScreenBlankRows = true};
        } else if (effectiveWhat == "history"_L1) {
            if (terminal.alternateScreen())
                throw AiError{u"A program fills the screen now, which has no history. Read the screen."_s};
            const qint64 oldest = -buffer.historyRows;
            const qint64 newest = std::max<qint64>(terminal.cursor().row, screenRowRange(terminal).to);
            facts.insert("oldest_row"_L1, top + oldest);
            facts.insert("newest_row"_L1, top + newest);
            slice = {.baseFirst = oldest,
                     .baseLast = newest,
                     .defaultRows = hasFind ? std::nullopt : std::optional<qint64>(usualHistoryRows),
                     .tailByDefault = true};
        } else if (effectiveWhat == "all"_L1) {
            const qint64 oldest = terminal.alternateScreen() ? 0 : -buffer.historyRows;
            const qint64 newest = screenRowRange(terminal).to;
            slice = {.baseFirst = oldest, .baseLast = newest, .tailByDefault = true};
        } else {
            const std::optional<qint64> wantedCommand = hasCommand
                                                            ? std::optional(call.arguments["command"_L1].toInteger())
                                                            : std::nullopt;
            const CommandOutput out = findCommandOutput(session, terminal, wantedCommand);
            switch (out.status) {
            case CommandOutput::Status::FullScreen:
                throw AiError{u"A program fills the screen now, hiding command output. Read the screen."_s};
            case CommandOutput::Status::NoIntegration:
                throw AiError{u"The shell there does not tell where output begins, or has run no command yet. Read the screen or the history."_s};
            case CommandOutput::Status::NotFound:
                throw AiError{u"There is no command %1 (available: %2 to %3)."_s
                                  .arg(wantedCommand.value_or(0))
                                  .arg(out.firstKeptNumber)
                                  .arg(out.lastNumber)};
            case CommandOutput::Status::OutputGone:
                throw AiError{u"The output of command %1 (rows %2 to %3) is no longer in the history."_s
                                  .arg(out.command.number)
                                  .arg(out.command.output->from)
                                  .arg(out.command.output->to)};
            case CommandOutput::Status::Found:
                break;
            }
            if (!out.running)
                addCommand(out.command, facts);
            else if (out.command.number > 0)
                facts.insert("command_number"_L1, out.command.number);
            slice = out.rows ? RowSlice{.baseFirst = out.rows->from, .baseLast = out.rows->to}
                             : RowSlice{.baseFirst = 0, .baseLast = -1};
        }

        if (hasFrom)
            slice.from = call.arguments["from"_L1].toInteger();
        if (hasRows)
            slice.rows = call.arguments["rows"_L1].toInteger();
        if (const qint64 oldest = top + slice.baseFirst; slice.from && *slice.from >= 0 && *slice.from < oldest) {
            if (effectiveWhat == "screen"_L1)
                facts.insert("left_out"_L1, u"The screen begins with row %1. What \"history\" gives those before."_s.arg(oldest));
            else if (effectiveWhat != "output"_L1)
                facts.insert("gone"_L1, u"Rows before %1 are no longer in the history."_s.arg(oldest));
        }

        if (hasFind) {
            const auto range = resolveRowRange(terminal, slice);
            FindResult found;
            if (range) {
                find.firstRow = range->from;
                find.lastRow = range->to;
                found = findTerminalText(terminal, find);
            }
            QJsonArray items;
            for (const FoundMatch& match : found.matches) {
                QJsonObject item{{u"row"_s, match.row},
                                 {u"column"_s, match.column},
                                 {u"end_row"_s, match.endRow},
                                 {u"end_column"_s, match.endColumn},
                                 {u"text"_s, match.text}};
                if (!match.groups.isEmpty())
                    item.insert("groups"_L1, QJsonArray::fromStringList(match.groups));
                items.append(item);
            }
            facts.insert("found"_L1, items);
            if (found.more) {
                facts.insert("more"_L1, find.newestFirst
                                            ? u"There are older matches. Narrow \"rows\" or increase \"most\"."_s
                                            : u"There may be more. Give a later row as \"from\" or increase \"most\"."_s);
            }
            return QString();
        }

        const ReadForm form = formText == "rows"_L1     ? ReadForm::Rows
                              : formText == "styled"_L1 ? ReadForm::Styled
                                                        : ReadForm::Text;
        ReadRequest request{.slice = slice, .column = call.arguments["column"_L1].toInt(), .hasColumn = hasColumn, .form = form, .maxText = mostAiText};
        if (hasColumns)
            request.columns = call.arguments["columns"_L1].toInt();
        if (hasCharacters)
            request.characters = call.arguments["characters"_L1].toInteger();
        const ReadResult result = readTerminalText(terminal, request);
        if (form == ReadForm::Styled) {
            QJsonArray styled;
            for (const StyledRow& row : result.styled)
                styled.append(styledRowJson(row));
            facts.insert("styled"_L1, styled);
        }
        insertReadFacts(terminal, result, facts);
        return result.text;
    });
    work.answer.give(facts, text);
}

} // namespace

void addTerminalTools(AiAccess& access, WindowManager& windows, const QuickWorkspace& workspace, const LoginQuestion& loginQuestion)
{
    access.addTool(u"terminal_read"_s, AiPermission::ReadTerminals, QCoreApplication::translate("Muxora", "read a terminal"), [&windows, &workspace, loginQuestion](const AiCall& call, AiAnswer& answer) {
        const Target target = terminalOf(call, windows, workspace);
        readTerminal(Work{target.pane, target.id, windows, answer, loginQuestion}, call);
    });
    access.addTool(u"terminal_wait"_s, AiPermission::ReadTerminals, QCoreApplication::translate("Muxora", "wait for a terminal"), [&windows, &workspace, loginQuestion](const AiCall& call, AiAnswer& answer) {
        waitTerminals(call, answer, windows, workspace, loginQuestion);
    });
    const auto addAction = [&](const QString& name, const QString& action, auto work) {
        access.addTool(name, AiPermission::UseTerminals, action, [&windows, &workspace, loginQuestion, work](const AiCall& call, AiAnswer& answer) {
            const Target target = otherTerminalOf(call, windows, workspace);
            work(Work{target.pane, target.id, windows, answer, loginQuestion}, call);
        });
    };
    addAction(u"terminal_run"_s, QCoreApplication::translate("Muxora", "run a command in a terminal"), [](const Work& work, const AiCall& call) {
        whenConnected(work, [work, call] { whenReady(work, [work, call] { run(work, call); }); });
    });
    addAction(u"terminal_input"_s, QCoreApplication::translate("Muxora", "type in a terminal"), [](const Work& work, const AiCall& call) {
        const QList<InputStep> steps = givenSteps(call);
        whenConnected(work, [work, steps, explicitSteps = call.arguments.contains("steps"_L1)] { type(work, steps, explicitSteps); });
    });
}

} // namespace muxora
