// SPDX-License-Identifier: MIT
#include "terminal_macros.hpp"

#include "terminal/snippets.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal_commands.hpp"
#include "terminal_snippets.hpp"

#include <QCoreApplication>
#include <QTimer>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto recordCommand = u"terminal.macro.record"_s;
const auto timesArgument = u"times"_s;
constexpr int mostTimes = 1000;

// Each time by itself, so that what is sent can go out and the user can still
// do something. No further in a terminal that no longer takes it.
void playIn(TerminalPane& pane, const QList<terminal_core::TypedInput>& macro, int times)
{
    bool refused = false;
    const auto watching = QObject::connect(&pane.session(), &TerminalSession::inputRefused, &pane, [&] { refused = true; }, Qt::DirectConnection);
    pane.session().terminal()->access([&](terminal_core::Terminal& shown) {
        for (const terminal_core::TypedInput& typed : macro) {
            if (!refused)
                shown.type(typed);
        }
        shown.scrollToBottom();
    });
    QObject::disconnect(watching);
    pane.session().terminal()->notifyChanged();
    if (refused || times == 1)
        return;
    QTimer::singleShot(0, &pane, [&pane, macro, times, connection = pane.session().connection()] {
        if (pane.takesText() && pane.session().connection() == connection)
            playIn(pane, macro, times - 1);
    });
}

} // namespace

TerminalMacros::TerminalMacros(WindowManager& windows, QuickWorkspace& workspace, TerminalSnippets& snippets, QObject* parent)
    : QObject(parent)
    , windows_(windows)
    , workspace_(workspace)
    , snippets_(snippets)
{
    CommandRegistry& commands = windows_.commands();
    const QStringList menu{u"terminal"_s, u"macro"_s};
    commands.addMenu({menu, QCoreApplication::translate("Muxora", "Record keys"), 47});
    const auto canPlay = [this](const CommandContext& context) { return !macro_.isEmpty() && terminalAt(workspace_, context.pane); };
    commands.add({.id = recordCommand, .title = QCoreApplication::translate("Muxora", "Start or stop recording keys"), .category = u"terminal"_s,
                  .enabled = [this](const CommandContext& context) { return recording_ || terminalAt(workspace_, context.pane); },
                  .execute = [this](const CommandContext& context) {
                      if (recording_)
                          stop(context.window);
                      else
                          start(terminalAt(workspace_, context.pane));
                      return true;
                  },
                  .menuPath = menu, .menuOrder = 10});
    commands.add({.id = u"terminal.macro.play"_s, .title = QCoreApplication::translate("Muxora", "Play recorded keys"), .category = u"terminal"_s,
                  .enabled = canPlay,
                  .execute = [this](const CommandContext& context) { return play(context.pane, context.args.value(timesArgument, 1).toInt()); },
                  .menuPath = menu, .menuOrder = 20,
                  .arguments = {{timesArgument, CommandArgument::Type::Integer, QCoreApplication::translate("Muxora", "How many times; once when omitted.")}}});
    commands.add({.id = u"terminal.macro.playTimes"_s, .title = QCoreApplication::translate("Muxora", "Play recorded keys several times…"),
                  .category = u"terminal"_s,
                  .enabled = canPlay,
                  .execute = [this](const CommandContext& context) {
                      DialogRequest request;
                      request.name = u"PlayMacroDialog"_s;
                      request.title = QCoreApplication::translate("Muxora", "Play recorded keys");
                      request.fields = {{.id = timesArgument, .label = QCoreApplication::translate("Muxora", "Times"), .kind = DialogField::Kind::Integer,
                                         .value = 2, .minimum = 1, .maximum = mostTimes}};
                      request.acceptText = QCoreApplication::translate("Muxora", "Play");
                      request.applies = [this, pane = context.pane] { return !windows_.model().tabForPane(pane).isNull(); };
                      request.accepted = [guard = QPointer(this), pane = context.pane](const QVariantMap& values) {
                          if (guard)
                              guard->play(pane, values.value(timesArgument).toInt());
                      };
                      return windows_.openDialog(context.window, std::move(request)) != 0;
                  },
                  .menuPath = menu, .menuOrder = 30});
    commands.add({.id = u"terminal.macro.save"_s, .title = QCoreApplication::translate("Muxora", "Save recorded keys as a snippet…"),
                  .category = u"terminal"_s,
                  .enabled = [this](const CommandContext&) { return !macro_.isEmpty(); },
                  .execute = [this](const CommandContext& context) { return save(context.window); },
                  .menuPath = menu, .menuOrder = 40});
    windows_.registerStatusItem({recordCommand, {}, QCoreApplication::translate("Muxora", "Click to stop recording"), recordCommand});
    // Or the keys would be recorded as well.
    windows_.addCommandsToSkipContent({recordCommand, u"terminal.macro.play"_s});
}

void TerminalMacros::start(TerminalPane* terminal)
{
    recording_ = terminal;
    terminal->session().startRecording();
    connect(terminal, &QObject::destroyed, this, [this] { showState(); });
    showState();
}

void TerminalMacros::stop(WindowId window)
{
    disconnect(recording_, &QObject::destroyed, this, nullptr);
    const TerminalSession::RecordedInput recorded = std::exchange(recording_, nullptr)->session().stopRecording();
    showState();
    QString message;
    if (recorded.typed.isEmpty()) {
        message = QCoreApplication::translate("Muxora", "Nothing was recorded");
    } else {
        macro_ = recorded.typed;
        message = QCoreApplication::translate("Muxora", "The keys are recorded");
    }
    if (recorded.leftOut)
        message += u" — "_s + QCoreApplication::translate("Muxora", "what was typed when asked for a password is left out");
    windows_.setStatus(window, message);
}

bool TerminalMacros::play(PaneId pane, int times)
{
    TerminalPane* terminal = terminalAt(workspace_, pane);
    QList<TerminalPane*> panes = QList{terminal} + terminal->companions();
    panes.removeIf([](const TerminalPane* each) { return !each->takesText(); });
    for (TerminalPane* each : std::as_const(panes))
        playIn(*each, macro_, qBound(1, times, mostTimes));
    return !panes.isEmpty();
}

bool TerminalMacros::save(WindowId window)
{
    const auto snippet = snippetOfInput(macro_);
    if (snippet)
        snippets_.edit(window, *snippet);
    else
        windows_.setStatus(window, QCoreApplication::translate("Muxora", "Only text can be a snippet, and keys such as arrows or Tab were recorded"));
    return snippet.has_value();
}

void TerminalMacros::showState()
{
    windows_.setStatusItemText(recordCommand, recording_ ? QCoreApplication::translate("Muxora", "Recording keys") : QString(),
                               QCoreApplication::translate("Muxora", "Click to stop recording"));
}

} // namespace muxora
