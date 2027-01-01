#include "control/terminal_control.hpp"

#include "terminal/terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/key_sequence.hpp>

using namespace std::chrono_literals;

namespace muxora {

using terminal_core::KeyInput;
using terminal_core::Terminal;

namespace {

constexpr auto lookInterval = 100ms;
// Shells draw their prompt in several steps.
constexpr auto promptTime = 300ms;

bool type(TerminalPane& pane, const std::function<void(Terminal&)>& input)
{
    startTerminal(pane);
    if (!pane.session().acceptsInput())
        return false;
    pane.view().stopMarking();
    pane.session().terminal()->access([&](Terminal& terminal) {
        terminal.scrollToBottom();
        input(terminal);
    });
    pane.session().terminal()->notifyChanged();
    return pane.session().acceptsInput();
}

void press(Terminal& terminal, KeyInput key)
{
    terminal.sendKey(key);
    key.action = KeyInput::Action::Release;
    terminal.sendKey(key);
}

} // namespace

void startTerminal(TerminalPane& pane)
{
    if (!pane.started())
        pane.setSize(TerminalPane::unseenSize);
}

bool typeText(TerminalPane& pane, const QString& text)
{
    return type(pane, [&](Terminal& terminal) { terminal.sendText(text); });
}

bool typeKeys(TerminalPane& pane, const QList<KeyInput>& keys)
{
    return type(pane, [&](Terminal& terminal) {
        for (const KeyInput& key : keys)
            press(terminal, key);
    });
}

bool pasteText(TerminalPane& pane, const QString& text)
{
    return type(pane, [&](Terminal& terminal) { (void)terminal.paste(text, true); });
}

std::optional<QList<KeyInput>> keysFrom(const QStringList& texts)
{
    QList<KeyInput> keys;
    for (const QString& text : texts) {
        if (text.size() == 1) {
            const QChar character = text.front();
            keys.append({.key = Qt::Key(character.toUpper().unicode()),
                         .modifiers = character.isUpper() ? Qt::ShiftModifier : Qt::NoModifier,
                         .text = text});
            continue;
        }
        const QKeySequence sequence = window_system::parseKeySequence(text);
        if (sequence.isEmpty())
            return std::nullopt;
        for (int i = 0; i < sequence.count(); ++i) {
            const Qt::Key key = sequence[i].key();
            const Qt::KeyboardModifiers modifiers = sequence[i].keyboardModifiers();
            const bool types = key < Qt::Key_Escape && !(modifiers & ~Qt::ShiftModifier);
            const QChar character(types ? ushort(key) : ushort(0));
            keys.append({.key = key,
                         .modifiers = modifiers,
                         .text = types ? QString(modifiers & Qt::ShiftModifier ? character : character.toLower()) : QString()});
        }
    }
    return keys.isEmpty() ? std::nullopt : std::optional(keys);
}

CommandStart runCommand(TerminalPane& pane, const QString& command)
{
    if (pane.session().acceptsInput() && pane.session().shell().running())
        return CommandStart::Busy;
    CommandStart start = CommandStart::Begun;
    const bool typed = type(pane, [&](Terminal& terminal) {
        terminal.clearSelection(); // It would hide what is typed already.
        const auto line = terminal.commandLine();
        if (line && !(line->text + terminal.commandLineAfterCursor()).trimmed().isEmpty())
            start = CommandStart::HalfTyped;
        else if (terminal.paste(command) == terminal_core::PasteResult::NeedsConfirmation)
            start = CommandStart::SeveralLines;
        else
            press(terminal, {.key = Qt::Key_Return, .text = QStringLiteral("\r")});
    });
    return typed ? start : CommandStart::NotConnected;
}

TerminalWait::TerminalWait(TerminalPane& pane, const For& wanted, std::function<void(const Result&)> over, QObject* parent)
    : QObject(parent), pane_(&pane), wanted_(wanted), over_(std::move(over))
{
    // What ends it may come while the terminal is locked, maybe on another
    // thread, or before this returns.
    const auto later = [this](const Result& result) {
        QMetaObject::invokeMethod(this, [this, result] { finish(result); }, Qt::QueuedConnection);
    };
    TerminalSession& session = pane.session();
    connect(&pane, &QObject::destroyed, this, [later] { later({End::Closed}); });
    if (wanted.disconnected) {
        connect(&session, &TerminalSession::ended, this, [later] { later({End::Disconnected}); });
        connect(&session, &TerminalSession::retryScheduled, this, [later] { later({End::Disconnected}); });
    }
    if (wanted.text) {
        watcher_ = session.awaitOutput(*wanted.text, [later](const terminal_core::UnreadMatch& match) {
            later({End::Text, match});
        });
    }
    if (wanted.command || wanted.quiet) {
        output_ = session.outputCount();
        sinceOutput_.start();
        looks_.callOnTimeout(this, &TerminalWait::look);
        looks_.start(lookInterval);
    }
    timer_.setSingleShot(true);
    timer_.callOnTimeout(this, [this, later] {
        if (watcher_ && pane_)
            pane_->session().stopWatching(watcher_);
        later({End::Time}); // After what may have come just now.
    });
    timer_.start(wanted.time);
}

TerminalWait::~TerminalWait()
{
    if (watcher_ && pane_)
        pane_->session().stopWatching(watcher_);
}

void TerminalWait::look()
{
    if (!pane_)
        return;
    TerminalSession& session = pane_->session();
    if (const int output = session.outputCount(); output != std::exchange(output_, output))
        sinceOutput_.restart();
    const auto silence = sinceOutput_.durationElapsed();
    if (wanted_.command) {
        const ShellState now = session.shell();
        if (now.ended > wanted_.command->ended)
            return finish({End::Command});
        // Not all that one can enter is a command: some shells say nothing of
        // it, as of a mistake in its syntax, and only show their prompt again.
        const auto isEmptyPrompt = [](const Terminal& terminal) {
            const auto line = terminal.commandLine();
            return line && line->text.trimmed().isEmpty();
        };
        if (!now.running() && now.prompts > wanted_.command->prompts && silence >= promptTime
            && session.terminal()->access(isEmptyPrompt))
            return finish({End::Command});
    }
    const auto isBehindText = [](const Terminal& terminal) {
        const auto cursor = terminal.cursor();
        return !terminal.rowTexts(cursor.row, cursor.row, 0, cursor.column).join(QString()).isEmpty();
    };
    if (wanted_.quiet && silence >= *wanted_.quiet && session.terminal()->access(isBehindText))
        finish({End::Quiet});
}

void TerminalWait::finish(const Result& result)
{
    if (const auto over = std::exchange(over_, nullptr)) {
        looks_.stop();
        over(result);
        deleteLater();
    }
}

} // namespace muxora
