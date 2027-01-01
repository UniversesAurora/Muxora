#include "ai_connection.hpp"

#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {

void addAiConnections(WindowManager& windows, const QStringList& command)
{
    const auto category = u"ai/connect"_s;
    windows.settings().addCategory({.id = category,
                                    .title = QCoreApplication::translate("Muxora", "Connect an AI program"),
                                    .description = QCoreApplication::translate("Muxora", "Run the command once in a terminal. An AI program in WSL needs the path as WSL has it: /mnt/c/…")});
    const auto add = [&](const QString& id, const QString& title, const QString& text) {
        windows.settings().addAction({.category = category,
                                      .id = id,
                                      .title = title,
                                      .description = [text] { return text; },
                                      .button = QCoreApplication::translate("Muxora", "Copy"),
                                      .run = [&windows, text] {
                                          QGuiApplication::clipboard()->setText(text);
                                          windows.setStatus(windows.context().window, QCoreApplication::translate("Muxora", "Copied."));
                                      }});
    };
    // Quoted as cmd, PowerShell and Bash all understand it. PowerShell keeps a
    // plain -- from programs that npm has installed.
    const QString start = u" \"--\" \""_s + command.join(u"\" \""_s) + u'"';
    add(u"ai.connect.claude"_s, u"Claude Code"_s, u"claude mcp add --scope user muxora"_s + start);
    add(u"ai.connect.codex"_s, u"Codex"_s, u"codex mcp add muxora"_s + start);
    QJsonObject server{{u"command"_s, command.first()}};
    if (command.size() > 1)
        server.insert(u"args"_s, QJsonArray::fromStringList(command.mid(1)));
    const QJsonObject configuration{{u"mcpServers"_s, QJsonObject{{u"muxora"_s, server}}}};
    add(u"ai.connect.other"_s, QCoreApplication::translate("Muxora", "Others, in their configuration"), QString::fromUtf8(QJsonDocument(configuration).toJson()).trimmed());
}

} // namespace muxora
