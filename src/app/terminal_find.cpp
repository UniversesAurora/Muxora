#include "terminal_find.hpp"

#include "terminal/terminal_pane.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <terminal_view/terminal_view.hpp>

#include <QCoreApplication>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {

void TerminalFind::addCommands(WindowManager& windows, QuickWorkspace& workspace, QQmlEngine& engine)
{
    const auto paneAt = [&workspace](const CommandContext& context) {
        return qobject_cast<TerminalPane*>(workspace.content(context.pane));
    };
    const auto findOf = [](TerminalPane* pane) {
        return pane ? pane->findChild<TerminalFind*>(Qt::FindDirectChildrenOnly) : nullptr;
    };
    CommandRegistry& commands = windows.commands();
    commands.add({.id = u"terminal.find"_s, .title = QCoreApplication::translate("Muxora", "Find in the terminal"), .category = u"terminal"_s,
                  .enabled = [paneAt](const CommandContext& context) { return paneAt(context) != nullptr; },
                  .execute = [paneAt, findOf, &windows, &engine](const CommandContext& context) {
                      TerminalPane* pane = paneAt(context);
                      TerminalFind* find = findOf(pane);
                      (find ? find : new TerminalFind(*pane, windows, engine))->edit();
                      return true;
                  },
                  .contextMenus = {{ContextMenuTarget::Pane, {}, u"terminal.local"_s, 3},
                                   {ContextMenuTarget::Pane, {}, u"terminal.ssh"_s, 3}}});
    // The newest place comes first, and from there it goes up.
    for (const bool newer : {false, true}) {
        commands.add({.id = newer ? u"terminal.findNewer"_s : u"terminal.findOlder"_s,
                      .title = newer ? QCoreApplication::translate("Muxora", "Go to the next place found below")
                                     : QCoreApplication::translate("Muxora", "Go to the next place found above"),
                      .category = u"terminal"_s,
                      .enabled = [paneAt, findOf](const CommandContext& context) { return findOf(paneAt(context)) != nullptr; },
                      .execute = [paneAt, findOf, newer](const CommandContext& context) {
                          findOf(paneAt(context))->go(newer);
                          return true;
                      }});
    }
    const auto addToggle = [&](const QString& id, const QString& title, const QString& keys, void (TerminalFind::*toggle)()) {
        commands.add({.id = id, .title = title, .category = u"terminal"_s,
                      .enabled = [paneAt, findOf](const CommandContext& context) { return findOf(paneAt(context)) != nullptr; },
                      .execute = [paneAt, findOf, toggle](const CommandContext& context) {
                          (findOf(paneAt(context))->*toggle)();
                          return true;
                      }});
        commands.setBindings(id, {{QKeySequence(keys), {}, u"terminalFind"_s}});
    };
    addToggle(u"terminal.findMatchCase"_s, QCoreApplication::translate("Muxora", "Find in the terminal: match case"), u"Alt+C"_s,
              &TerminalFind::toggleMatchCase);
    addToggle(u"terminal.findWholeWord"_s, QCoreApplication::translate("Muxora", "Find in the terminal: whole words only"), u"Alt+W"_s,
              &TerminalFind::toggleWholeWord);
    addToggle(u"terminal.findRegularExpression"_s, QCoreApplication::translate("Muxora", "Find in the terminal: regular expression"),
              u"Alt+R"_s, &TerminalFind::toggleRegularExpression);
    const QKeySequence find(u"Ctrl+Shift+F"_s);
    commands.setBindings(u"terminal.find"_s, {{find, {}, u"terminalFocus"_s}, {find, {}, u"terminalFind"_s}});
    commands.setBindings(u"terminal.findOlder"_s, {{QKeySequence(u"F3"_s), {}, u"terminalFind"_s}});
    commands.setBindings(u"terminal.findNewer"_s, {{QKeySequence(u"Shift+F3"_s), {}, u"terminalFind"_s}});
    windows.setCommandsToSkipContent(windows.commandsToSkipContent()
                                     << u"terminal.find"_s << u"terminal.findOlder"_s << u"terminal.findNewer"_s);
}

TerminalFind::TerminalFind(TerminalPane& pane, WindowManager& windows, QQmlEngine& engine)
    : QObject(&pane)
    , pane_(pane)
{
    connect(&pane.view(), &terminal_view::TerminalView::searchChanged, this, &TerminalFind::resultChanged);
    const QVariantMap texts{{u"find"_s, QCoreApplication::translate("Muxora", "Find")},
                            {u"matchCase"_s, QCoreApplication::translate("Muxora", "Match case")},
                            {u"wholeWord"_s, QCoreApplication::translate("Muxora", "Whole words only")},
                            {u"regularExpression"_s, QCoreApplication::translate("Muxora", "Regular expression")},
                            {u"older"_s, QCoreApplication::translate("Muxora", "Go to the next place found above")},
                            {u"newer"_s, QCoreApplication::translate("Muxora", "Go to the next place found below")},
                            {u"close"_s, QCoreApplication::translate("Muxora", "Close")}};
    bar_ = createStyledPage(engine, windows, u"TerminalFindBar"_s, {{u"find"_s, QVariant::fromValue<QObject*>(this)}, {u"texts"_s, texts}});
    bar_->setParent(this);
    bar_->setParentItem(&pane);
    pane.setFinding(true);
}

QString TerminalFind::result() const
{
    const terminal_core::SearchProgress& progress = pane_.view().searchProgress();
    if (pattern_.text.isEmpty())
        return {};
    if (!pattern_.expression().isValid())
        return QCoreApplication::translate("Muxora", "Not a regular expression");
    if (progress.found == 0)
        return progress.complete ? QCoreApplication::translate("Muxora", "Nothing found") : QString();
    return QCoreApplication::translate("Muxora", "%1 of %2").arg(progress.current + 1).arg(progress.found);
}

void TerminalFind::edit()
{
    const QString selected = pane_.session().terminal()->access([](terminal_core::Terminal& terminal) { return terminal.selectedText(); });
    QMetaObject::invokeMethod(bar_, "edit", Q_ARG(QString, selected.contains(u'\n') ? QString() : selected));
}

void TerminalFind::search(const QString& text)
{
    pattern_.text = text;
    pane_.view().search(pattern_);
}

void TerminalFind::toggleMatchCase()
{
    toggle(&terminal_core::SearchPattern::caseSensitive);
}

void TerminalFind::toggleWholeWord()
{
    toggle(&terminal_core::SearchPattern::wholeWord);
}

void TerminalFind::toggleRegularExpression()
{
    toggle(&terminal_core::SearchPattern::regularExpression);
}

void TerminalFind::toggle(bool terminal_core::SearchPattern::*option)
{
    pattern_.*option = !(pattern_.*option);
    emit optionsChanged();
    pane_.view().search(pattern_);
}

void TerminalFind::go(bool newer)
{
    pane_.view().selectMatch(newer);
}

void TerminalFind::close()
{
    search({});
    pane_.setFinding(false);
    pane_.view().forceActiveFocus();
    setParent(nullptr); // No command finds it from here on.
    deleteLater();
}

} // namespace muxora
