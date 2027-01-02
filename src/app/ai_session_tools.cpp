#include "ai_session_tools.hpp"

#include "ai_access.hpp"
#include "ai_search.hpp"
#include "ai_targets.hpp"
#include "control/session_control.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QJsonArray>
#include <algorithm>

using namespace std::chrono_literals;
using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

constexpr qsizetype mostListed = 100;
constexpr int usualSeconds = 30;

QJsonObject listOrReadSession(const AiCall& call, WindowManager& windows, TerminalSetup& terminals, SshSetup& ssh)
{
    SessionCatalog& catalog = ssh.catalog();
    const ProfileCatalog& profiles = terminals.profiles();
    const QString reference = call.arguments["reference"_L1].toString().trimmed();
    if (!reference.isEmpty()) {
        QString error;
        const auto detail = readSessionDetails(catalog, &profiles, windows.settings(), reference, &error);
        if (!detail)
            throw AiError{error};
        return *detail;
    }

    const QList<SessionEntry> all = listSessions(catalog, profiles);
    const QStringList words = searchWords(call.arguments["query"_L1].toString());
    const auto found = words.isEmpty()
        ? AiMatches<SessionEntry>{all, true}
        : bestMatches(all, words, [](const SessionEntry& e) {
              return e.reference + u' ' + e.name + u' ' + e.folder + u' ' + e.kind + u' ' + e.address;
          });

    QJsonArray items;
    for (const SessionEntry& entry : found.items.first(std::min(found.items.size(), mostListed)))
        items.append(sessionEntryToJson(entry));
    QJsonObject result{{u"sessions"_s, items}};
    if (!found.all)
        result.insert("note"_L1, notAllWords);
    if (found.items.size() > mostListed)
        result.insert("more"_L1, u"%1 others match. Use more words."_s.arg(found.items.size() - mostListed));
    return result;
}

void openSession(const AiCall& call, AiAnswer& answer, WindowManager& windows, const QuickWorkspace& workspace,
                 TerminalSetup& terminals, SshSetup& ssh)
{
    const OpenPlace place = parseOpenPlace(call.arguments["place"_L1].toString()).value_or(OpenPlace::Down);
    CommandContext context;
    if (call.arguments.contains("target"_L1) || (place != OpenPlace::Window && !windows.model().windows().isEmpty()))
        context = targetOf(call, windows);

    QString error;
    const OpenedSessionPane opened = openSessionPane(ssh.catalog(), terminals.profiles(), windows,
                                                     call.arguments["reference"_L1].toString(), place, context,
                                                     call.arguments["directory"_L1].toString(), &error);
    if (opened.pane.isNull())
        throw AiError{error};

    const auto waitTime = std::clamp(std::chrono::seconds(call.arguments["seconds"_L1].toInt(usualSeconds)), 1s, mostAiTime);
    auto* wait = new SessionOpenWait(opened.pane, windows, workspace, waitTime,
                                     [&windows, &workspace, &ssh, &answer, paneId = opened.pane](const SessionOpenWait::Result& result) {
        auto facts = sessionOpenFacts(paneId, result, windows, workspace, [](const QUuid& id) { return shortId(id); });
        if (!facts)
            return answer.fail(u"The terminal was closed."_s);
        if (result.end == SessionOpenWait::End::WaitingForLogin) {
            const QString question = ssh.terminalQuestion(paneId);
            facts->insert("note"_L1, question.isEmpty()
                ? u"Another terminal logs in to this server first. terminal_wait tells how it goes on."_s
                : loginDialogText(question) + u" Then terminal_wait tells how it goes on."_s);
        } else if (result.end == SessionOpenWait::End::Time)
            facts->insert("note"_L1, u"Still connecting; state_read shows its status."_s);
        answer.give(*facts);
    }, &answer);

    QObject::connect(&terminals, &TerminalSetup::terminalCreated, wait, [wait, paneId = opened.pane](TerminalPane* terminal, PaneId id) {
        if (id == paneId) wait->attach(*terminal);
    });
    QObject::connect(&ssh, &SshSetup::loginWaits, wait, &SessionOpenWait::loginWaits);
    if (!opened.serverReference.isEmpty())
        ssh.remember(opened.serverReference);
}

QJsonObject saveSessionTool(const AiCall& call, WindowManager& windows, TerminalSetup& terminals, SshSetup& ssh)
{
    QString error;
    const auto saved = createOrUpdateSession(
        ssh.catalog(), &terminals.profiles(), windows,
        call.arguments["reference"_L1].toString(), call.arguments["session"_L1].toObject(),
        [&ssh](const QString& existing, const AppSessionStore::Session& session) { return ssh.configEditor().saveHost(existing, session); },
        &error);
    if (!saved)
        throw AiError{error};
    if (!saved->saved) {
        return {{u"reference"_s, saved->reference}, {u"saved"_s, false}, {u"status"_s, u"waiting_for_confirmation"_s},
                {u"note"_s, u"A window is open that asks to confirm the change."_s}};
    }
    return {{u"reference"_s, saved->reference}, {u"saved"_s, true}};
}

QJsonObject deleteSession(const AiCall& call, WindowManager& windows, TerminalSetup& terminals, SshSetup& ssh)
{
    QString error;
    const auto removed = removeSessionOrHost(
        ssh.catalog(), &terminals.profiles(), windows.settings(),
        call.arguments["reference"_L1].toString(),
        [&ssh](const QString& host) { return ssh.configEditor().removeHost(host); },
        &error);
    if (!removed)
        throw AiError{error};
    if (!removed->deleted) {
        return {{u"reference"_s, removed->reference}, {u"deleted"_s, false}, {u"status"_s, u"waiting_for_confirmation"_s},
                {u"note"_s, u"A window is open that asks to confirm the deletion."_s}};
    }
    if (removed->restorable) {
        return {{u"deleted"_s, removed->reference}, {u"restorable"_s, true},
                {u"note"_s, u"The session was moved to \"Deleted sessions\" and can be restored there."_s}};
    }
    return {{u"deleted"_s, removed->reference}};
}

} // namespace

void addSessionTools(AiAccess& access, WindowManager& windows, const QuickWorkspace& workspace,
                     TerminalSetup& terminals, SshSetup& ssh)
{
    access.addTool(u"session_list"_s, [&windows, &terminals, &ssh](const AiCall& call, AiAnswer& answer) {
        answer.give(listOrReadSession(call, windows, terminals, ssh));
    });
    access.addTool(u"session_open"_s, AiPermission::Open, QCoreApplication::translate("Muxora", "open a terminal or connect to a server"),
                   [&windows, &workspace, &terminals, &ssh](const AiCall& call, AiAnswer& answer) {
        openSession(call, answer, windows, workspace, terminals, ssh);
    });
    access.addTool(u"session_save"_s, AiPermission::ChangeSessions, QCoreApplication::translate("Muxora", "create or change a session"),
                   [&windows, &terminals, &ssh](const AiCall& call, AiAnswer& answer) {
        answer.give(saveSessionTool(call, windows, terminals, ssh));
    });
    access.addTool(u"session_delete"_s, AiPermission::ChangeSessions, QCoreApplication::translate("Muxora", "delete a session"),
                   [&windows, &terminals, &ssh](const AiCall& call, AiAnswer& answer) {
        answer.give(deleteSession(call, windows, terminals, ssh));
    });
}

} // namespace muxora
