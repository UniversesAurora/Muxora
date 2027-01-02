#include "ai_script_tools.hpp"

#include "ai_search.hpp"
#include "ai_targets.hpp"

#include <window_system_lua/script_host.hpp>

#include <QCoreApplication>
#include <QJsonDocument>
#include <QTimer>

using namespace Qt::StringLiterals;
using lua_runtime::ScriptResult;
using lua_runtime::ScriptRuntime;

namespace muxora {
namespace {

// The functions of the API with these words, as declarations of LuaLS. Without
// words the lines of all.
QString help(const QString& query)
{
    const QStringList words = searchWords(query);
    QStringList functions;
    for (const QString& part : QString::fromUtf8(window_system_lua::luaTypeDeclarations()).split(u"\n\n"_s)) {
        if (part.contains("\nfunction "_L1))
            functions << part.trimmed();
    }
    if (words.isEmpty()) {
        for (QString& function : functions)
            function = function.section(u"\nfunction "_s, 1).remove(u" end"_s);
        return functions.join(u'\n');
    }
    const auto found = bestMatches(functions, words, [](const QString& function) { return function; });
    return found.items.isEmpty() ? u"No function has these words. All there are:\n"_s + help({}) : found.items.join(u"\n\n"_s).left(mostAiText);
}

void tell(AiAnswer& answer, const ScriptResult& result, const QStringList& printed)
{
    const QString log = printed.join(u'\n').right(mostAiText);
    if (!result.ok)
        return answer.fail(log.isEmpty() ? result.error : result.error + u"\nIt had printed:\n"_s + log);
    const QJsonObject facts{{u"returned"_s, QJsonArray::fromVariantList(result.values)}};
    if (QJsonDocument(facts).toJson(QJsonDocument::Compact).size() > mostAiText)
        return answer.fail(u"The script has run, but returned too much. Return only what you need."_s);
    answer.give(facts, log);
}

void run(const AiCall& call, AiAnswer& answer, const window_system::WindowManager& windows, window_system_lua::ScriptHost& scripts)
{
    if (call.arguments.contains("help"_L1))
        return answer.give(help(call.arguments["help"_L1].toString()));
    if (!call.arguments.contains("code"_L1))
        throw AiError{u"Give code to run, or help to look something up."_s};
    ScriptRuntime& runtime = *scripts.runtime();
    const quint64 job = scripts.run(call.arguments["code"_L1].toString(), u"=script"_s, targetOf(call, windows));
    if (job == 0)
        throw AiError{u"Scripts cannot run now: the configuration is being loaded, or too many run already. Try again."_s};
    const auto printed = std::make_shared<QStringList>();
    QObject::connect(&runtime, &ScriptRuntime::logMessage, &answer, [job, printed](quint64 from, const QString& message) {
        if (from == job)
            *printed << message;
    });
    QObject::connect(&runtime, &ScriptRuntime::finished, &answer, [job, printed, &answer](quint64 ended, const ScriptResult& result) {
        if (ended == job)
            tell(answer, result, *printed);
    });
    QTimer::singleShot(mostAiTime, &answer, [&answer] {
        answer.fail(u"The script still runs, and its result will be lost. The command lua.stop stops it. It may wait for an answer of the user."_s);
    });
}

} // namespace

void addScriptTools(AiAccess& access, const window_system::WindowManager& windows, window_system_lua::ScriptHost& scripts)
{
    access.addTool(u"lua_run"_s, AiPermission::Control, QCoreApplication::translate("Muxora", "run a Lua script"), [&](const AiCall& call, AiAnswer& answer) { run(call, answer, windows, scripts); });
}

} // namespace muxora
