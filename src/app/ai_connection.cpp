#include "ai_connection.hpp"

#include "ai_network.hpp"

#include "common/secret_store.hpp"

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
namespace {

QString configuration(const QJsonObject& server)
{
    const QJsonObject servers{{u"mcpServers"_s, QJsonObject{{u"muxora"_s, server}}}};
    return QString::fromUtf8(QJsonDocument(servers).toJson()).trimmed();
}

// A row with a text that can be copied. What it shows can be less than that.
void addRow(WindowManager& windows, SettingAction row, const std::function<QString()>& text)
{
    row.button = QCoreApplication::translate("Muxora", "Copy");
    if (!row.description)
        row.description = text;
    row.run = [&windows, text] {
        QGuiApplication::clipboard()->setText(text());
        windows.setStatus(windows.context().window, QCoreApplication::translate("Muxora", "Copied."));
    };
    windows.settings().addAction(row);
}

void askForKey(WindowManager& windows, AiNetwork& network)
{
    const auto key = u"key"_s;
    const auto dialog = std::make_shared<quint64>(0);
    const auto typed = [key](const QVariantMap& values) { return values.value(key).toString().trimmed(); };
    *dialog = windows.openDialog(windows.context().window, {
        .name = u"AiNetworkKey"_s,
        .title = QCoreApplication::translate("Muxora", "Change the key"),
        .text = QCoreApplication::translate("Muxora", "AI programs that have the old one can no longer connect."),
        .fields = {{.id = key,
                    .label = QCoreApplication::translate("Muxora", "Key"),
                    .value = network.key(),
                    .actionText = QCoreApplication::translate("Muxora", "Generate"),
                    .action = [&windows, dialog, key](const QVariantMap&) { windows.setDialogField(*dialog, key, newSecret()); }}},
        .acceptText = QCoreApplication::translate("Muxora", "Change"),
        .acceptable = [typed](const QVariantMap& values) { return !typed(values).isEmpty(); },
        .problem = [typed](const QVariantMap& values) {
            const QString text = typed(values);
            return text.isEmpty() || AiNetwork::isKey(text) ? QString()
                                                            : QCoreApplication::translate("Muxora", "Only letters, digits and - . _ ~ + / are possible, and = at the end.");
        },
        .note = [](const QVariantMap&) { return QCoreApplication::translate("Muxora", "Whoever guesses it can do what AI programs may do. Long and random is best."); },
        .accepted = [&network, typed](const QVariantMap& values) {
            if (const QString text = typed(values); text != network.key())
                network.setKey(text);
        },
    });
}

} // namespace

void addAiConnections(WindowManager& windows, const QStringList& command)
{
    const auto category = u"ai/connect"_s;
    windows.settings().addCategory({.id = category,
                                    .title = QCoreApplication::translate("Muxora", "Connect an AI program on this computer"),
                                    .description = QCoreApplication::translate("Muxora", "Run the command once in a terminal. An AI program in WSL needs the path as WSL has it: /mnt/c/…")});
    const auto add = [&](const QString& id, const QString& title, const QString& text) {
        addRow(windows, {.category = category, .id = id, .title = title}, [text] { return text; });
    };
    // Quoted as cmd, PowerShell and Bash all understand it. PowerShell keeps a
    // plain -- from programs that npm has installed.
    const QString start = u" \"--\" \""_s + command.join(u"\" \""_s) + u'"';
    add(u"ai.connect.claude"_s, u"Claude Code"_s, u"claude mcp add --scope user muxora"_s + start);
    add(u"ai.connect.codex"_s, u"Codex"_s, u"codex mcp add muxora"_s + start);
    QJsonObject server{{u"command"_s, command.first()}};
    if (command.size() > 1)
        server.insert(u"args"_s, QJsonArray::fromStringList(command.mid(1)));
    add(u"ai.connect.other"_s, QCoreApplication::translate("Muxora", "Others, in their configuration"), configuration(server));
}

void addAiConnections(WindowManager& windows, AiNetwork& network)
{
    const auto category = u"ai/network"_s;
    const auto open = [&network] { return network.isOpen(); };
    const auto reachable = [&network] { return network.isOpen() && !network.addresses().isEmpty(); };
    const auto address = [&network] { return network.addresses().value(0, u"…"_s); };
    addRow(windows, {.category = category,
                     .id = u"ai.network.address"_s,
                     .title = QCoreApplication::translate("Muxora", "Address"),
                     .description = [&network, address] {
                         if (!network.error().isEmpty())
                             return QCoreApplication::translate("Muxora", "It cannot be opened: %1").arg(network.error());
                         if (!network.isOpen())
                             return QCoreApplication::translate("Muxora", "Not open.");
                         if (network.addresses().isEmpty())
                             return QCoreApplication::translate("Muxora", "This computer is not connected to a network.");
                         const QStringList others = network.addresses().mid(1);
                         return others.isEmpty() ? address()
                                                 : address() + u'\n' + QCoreApplication::translate("Muxora", "In other networks of this computer: %1").arg(others.join(u", "_s));
                     },
                     .enabled = reachable}, address);
    addRow(windows, {.category = category,
                     .id = u"ai.network.key"_s,
                     .title = QCoreApplication::translate("Muxora", "Key"),
                     .description = [] { return QCoreApplication::translate("Muxora", "Every AI program has to send it: Authorization: Bearer …"); },
                     .enabled = open}, [&network] { return network.key(); });
    windows.settings().addAction({.category = category,
                                  .id = u"ai.network.changeKey"_s,
                                  .title = QCoreApplication::translate("Muxora", "Change the key"),
                                  .description = [] { return QCoreApplication::translate("Muxora", "Type one of your own, or have a new one generated."); },
                                  .button = QCoreApplication::translate("Muxora", "Change…"),
                                  .run = [&windows, &network] { askForKey(windows, network); },
                                  .enabled = open});
    // They show that there is a key, but not which.
    const auto add = [&](const QString& id, const QString& title, const std::function<QString(const QString& key)>& text) {
        addRow(windows, {.category = category, .id = id, .title = title, .description = [text] { return text(u"…"_s); }, .enabled = reachable},
               [&network, text] { return text(network.key()); });
    };
    add(u"ai.network.claude"_s, u"Claude Code"_s, [address](const QString& key) {
        return u"claude mcp add --scope user --transport http muxora %1 --header \"Authorization: Bearer %2\""_s.arg(address(), key);
    });
    add(u"ai.network.codex"_s, QCoreApplication::translate("Muxora", "Codex, in config.toml"), [address](const QString& key) {
        return u"[mcp_servers.muxora]\nurl = \"%1\"\nhttp_headers = { Authorization = \"Bearer %2\" }"_s.arg(address(), key);
    });
    add(u"ai.network.other"_s, QCoreApplication::translate("Muxora", "Others, in their configuration"), [address](const QString& key) {
        return configuration({{u"type"_s, u"http"_s}, {u"url"_s, address()}, {u"headers"_s, QJsonObject{{u"Authorization"_s, u"Bearer "_s + key}}}});
    });
    QObject::connect(&network, &AiNetwork::changed, &windows.settings(), &SettingsRegistry::refreshActions);
}

} // namespace muxora
