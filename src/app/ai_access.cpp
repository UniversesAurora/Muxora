#include "ai_access.hpp"

#include "ai_targets.hpp"

#include "mcp/tool_catalog.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QBuffer>
#include <QCoreApplication>
#include <QImage>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QQuickWindow>
#include <QTimer>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto accessSetting = u"ai.access"_s;
const auto off = u"off"_s;
const auto limited = u"limited"_s; // To the permissions.
const auto full = u"full"_s;
const auto forbidden = u"never"_s;
const auto askFirst = u"ask"_s;
const auto allowed = u"always"_s;
const auto pausedStatus = u"ai.paused"_s;
const auto offText = u"The user no longer lets AI programs in."_s;
const auto lockedText = u"Muxora is locked. The user has to unlock it."_s;
const auto pausedText = u"The user has paused AI programs. Ask them before you go on."_s;
constexpr auto allowedProperty = "allowed"; // Of a connection: what the user is not asked about again.

struct Permission {
    QString setting;
    QString title;
    QString description;
    QString usual;
};

// In the order of AiPermission.
QList<Permission> permissions()
{
    return {
        {u"ai.readTerminals"_s, QCoreApplication::translate("Muxora", "Read terminals"),
         QCoreApplication::translate("Muxora", "The screen, the history and what commands write. When it asks, you can allow a single terminal."), allowed},
        {u"ai.readFiles"_s, QCoreApplication::translate("Muxora", "Read files"),
         QCoreApplication::translate("Muxora", "Files and folders, on this computer and on servers."), allowed},
        {u"ai.seeWindows"_s, QCoreApplication::translate("Muxora", "See windows"),
         QCoreApplication::translate("Muxora", "Pictures and controls of windows, with what the terminals in them show."), allowed},
        {u"ai.useTerminals"_s, QCoreApplication::translate("Muxora", "Run commands and type in terminals"),
         QCoreApplication::translate("Muxora", "With commands it can do all that you can do there, such as delete files, and it sees what they write. When it asks, you can allow a single terminal."), askFirst},
        {u"ai.open"_s, QCoreApplication::translate("Muxora", "Open terminals and connect to servers"), {}, askFirst},
        {u"ai.changeFiles"_s, QCoreApplication::translate("Muxora", "Change and transfer files"),
         QCoreApplication::translate("Muxora", "Write, move, delete, upload and download."), askFirst},
        {u"ai.changeSessions"_s, QCoreApplication::translate("Muxora", "Change sessions"),
         QCoreApplication::translate("Muxora", "Create, change and delete saved sessions."), askFirst},
        {u"ai.changeSettings"_s, QCoreApplication::translate("Muxora", "Change settings"),
         QCoreApplication::translate("Muxora", "All settings together. To change what AI programs may do, it always has to ask."), askFirst},
        {u"ai.control"_s, QCoreApplication::translate("Muxora", "Control all of Muxora"),
         QCoreApplication::translate("Muxora", "Run the commands of Muxora and Lua scripts, and use any control in a window. In this way it can do everything above, whatever you have chosen there."), askFirst},
    };
}

QString settingOf(AiPermission permission)
{
    return permissions()[int(permission)].setting;
}

bool isOwnSetting(const QString& id)
{
    return id.startsWith("ai."_L1);
}

// The permission to change settings is none to take all the others.
bool changesAccess(AiPermission permission, const AiCall& call)
{
    return permission == AiPermission::ChangeSettings && std::ranges::any_of(call.arguments["values"_L1].toObject().keys(), isOwnSetting);
}

QJsonObject textContent(const QString& text)
{
    return {{u"type"_s, u"text"_s}, {u"text"_s, text}};
}

} // namespace

QString aiArgumentText(const QJsonValue& value)
{
    if (value.isString())
        return value.toString();
    if (value.isObject())
        return QString::fromUtf8(QJsonDocument(value.toObject()).toJson()).trimmed();
    return value.isArray() ? QString::fromUtf8(QJsonDocument(value.toArray()).toJson()).trimmed() : value.toVariant().toString();
}

void AiAnswer::give(const QJsonObject& facts, const QString& text)
{
    QJsonArray content{textContent(QString::fromUtf8(QJsonDocument(facts).toJson(QJsonDocument::Compact)))};
    if (!text.isEmpty())
        content.append(textContent(text));
    finish(content, false);
}

void AiAnswer::give(const QString& text)
{
    finish({textContent(text)}, false);
}

void AiAnswer::give(const QImage& picture)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    picture.save(&buffer, "PNG");
    finish({QJsonObject{{u"type"_s, u"image"_s}, {u"mimeType"_s, u"image/png"_s}, {u"data"_s, QString::fromLatin1(bytes.toBase64())}}}, false);
}

void AiAnswer::fail(const QString& text)
{
    finish({textContent(text)}, true);
}

void AiAnswer::finish(const QJsonArray& content, bool isError)
{
    std::exchange(send_, [](const auto&, bool) { Q_ASSERT_X(false, "AiAnswer", "given twice"); })(content, isError);
    setParent(nullptr); // Of those that wait.
    deleteLater();
}

void AiAccess::declareSettings(SettingsRegistry& settings)
{
    const auto category = u"ai"_s;
    settings.addCategory({.id = category, .title = QCoreApplication::translate("Muxora", "AI"), .symbol = u"sparkle"_s, .color = QColor(0xaf52de)});
    settings.add({.category = category,
                  .id = accessSetting,
                  .title = QCoreApplication::translate("Muxora", "AI programs may"),
                  .description = QCoreApplication::translate("Muxora", "For AI programs that are connected with Muxora, such as Claude Code or Codex. What they read goes to the AI service they use. With control of everything they can do all that you can, without asking: run commands in your terminals, also on servers, answer every window, type passwords and change any setting."),
                  .kind = SettingDefinition::Kind::Choice,
                  .defaultValue = off,
                  .choices = {{QCoreApplication::translate("Muxora", "Do nothing"), off, {}},
                              {QCoreApplication::translate("Muxora", "Do what is allowed below"), limited, {}},
                              {QCoreApplication::translate("Muxora", "Control everything"), full, {}}}});

    const auto section = u"ai/permissions"_s;
    settings.addCategory({.id = section,
                          .title = QCoreApplication::translate("Muxora", "Permissions"),
                          .description = QCoreApplication::translate("Muxora", "They always know which windows, terminals, sessions, commands and settings there are.")});
    for (const Permission& permission : permissions()) {
        settings.add({.category = section,
                      .id = permission.setting,
                      .title = permission.title,
                      .description = permission.description,
                      .kind = SettingDefinition::Kind::Choice,
                      .defaultValue = permission.usual,
                      .choices = {{QCoreApplication::translate("Muxora", "Don't allow"), forbidden, {}},
                                  {QCoreApplication::translate("Muxora", "Ask first"), askFirst, {}},
                                  {QCoreApplication::translate("Muxora", "Allow"), allowed, {}}},
                      .enabled = [&settings] { return settings.value(accessSetting) == limited; }});
    }
}

bool AiAccess::isOn(const SettingsRegistry& settings)
{
    return settings.value(accessSetting) != off;
}

AiAccess::AiAccess(WindowManager& windows, const QuickWorkspace& workspace, QObject* parent)
    : QObject(parent), windows_(windows), workspace_(workspace), settings_(windows.settings())
{
    const QPointer<AiAccess> self(this);
    windows_.registerStatusItem({pausedStatus, {}, QCoreApplication::translate("Muxora", "Click to let AI programs go on"), u"ai.pause"_s});
    windows_.commands().add({.id = u"ai.pause"_s,
                             .title = QCoreApplication::translate("Muxora", "Pause AI programs, or let them go on"),
                             .category = u"tools"_s,
                             .enabled = [self](const CommandContext&) { return self && self->server_.isListening(); },
                             .execute = [self](const CommandContext&) {
                                 if (!self)
                                     return false;
                                 self->pause(!self->paused_);
                                 return true;
                             }});
    server_.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&server_, &QLocalServer::newConnection, this, &AiAccess::accept);
    connect(&settings_, &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        // What was allowed while connected was under the rules until now.
        if (std::ranges::any_of(ids, isOwnSetting)) {
            for (QLocalSocket* socket : server_.findChildren<QLocalSocket*>())
                socket->setProperty(allowedProperty, {});
        }
        if (!ids.contains(accessSetting))
            return;
        if (!isOn(settings_)) // An AI program can do that, and its call has to end first.
            QMetaObject::invokeMethod(this, &AiAccess::apply, Qt::QueuedConnection);
        else
            apply();
    });
    apply();
}

void AiAccess::addTool(const QString& name, AiTool tool)
{
    Q_ASSERT(onlyReads(mcpTool(name)) && !tools_.contains(name));
    tools_.insert(name, {{}, {}, std::move(tool), {}});
}

void AiAccess::addTool(const QString& name, AiPermission permission, const QString& action, AiTool tool, std::function<void(const AiCall&, QJsonObject&)> describe)
{
    Q_ASSERT(!mcpTool(name).isEmpty() && !tools_.contains(name));
    tools_.insert(name, {permission, action, std::move(tool), std::move(describe)});
}

void AiAccess::apply()
{
    if (!isOn(settings_)) {
        server_.close();
        for (QLocalSocket* socket : server_.findChildren<QLocalSocket*>()) {
            disconnect(socket, &QLocalSocket::readyRead, this, nullptr);
            qDeleteAll(socket->findChildren<AiAnswer*>());
            socket->disconnectFromServer(); // Once what was answered is written.
        }
        pause(false);
    } else if (!server_.isListening()) {
        server_.listen(aiPipeName(QCoreApplication::applicationPid()));
    }
}

void AiAccess::pause(bool paused)
{
    paused_ = paused;
    windows_.setStatusItemText(pausedStatus, paused ? QCoreApplication::translate("Muxora", "AI paused") : QString());
    if (!paused)
        return;
    endCalls(pausedText);
}

void AiAccess::setLocked(bool locked)
{
    locked_ = locked;
    if (locked)
        endCalls(lockedText);
}

// An AI program can be what caused that, and its call has to end first.
void AiAccess::endCalls(const QString& reason)
{
    QMetaObject::invokeMethod(this, [this, reason] {
        for (AiAnswer* answer : paused_ || locked_ ? server_.findChildren<AiAnswer*>() : QList<AiAnswer*>()) {
            answer->fail(reason);
            delete answer; // So that what it waited for cannot give another.
        }
    }, Qt::QueuedConnection);
}

// Empty if the tool may be used. Calls may still come in after the setting has
// changed, and what the user was asked about may have to end.
QString AiAccess::whyNot(const QString& name) const
{
    const QString access = settings_.value(accessSetting).toString();
    if (access == off)
        return offText;
    if (locked_)
        return lockedText;
    if (paused_ && !onlyReads(mcpTool(name)))
        return pausedText;
    if (const auto permission = tools_[name].permission; access == limited && permission && settings_.value(settingOf(*permission)) == forbidden)
        return u"The user does not allow this. They can change that in the settings of Muxora, on the page \"AI\": \"%1\"."_s.arg(permissions()[int(*permission)].title);
    return {};
}

void AiAccess::accept()
{
    while (QLocalSocket* socket = server_.nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { receive(socket); });
        receive(socket);
    }
}

void AiAccess::receive(QLocalSocket* socket)
{
    while (socket->canReadLine()) {
        const QJsonObject message = QJsonDocument::fromJson(socket->readLine()).object();
        if (message.contains("cancel"_L1))
            delete socket->findChild<AiAnswer*>(QString::number(message["cancel"_L1].toInteger()), Qt::FindDirectChildrenOnly);
        else
            call(socket, message);
    }
}

void AiAccess::call(QLocalSocket* socket, const QJsonObject& message)
{
    const qint64 id = message["id"_L1].toInteger();
    auto* answer = new AiAnswer([socket, id](const QJsonArray& content, bool isError) {
        const QJsonObject result{{u"id"_s, id}, {u"content"_s, content}, {u"isError"_s, isError}};
        socket->write(QJsonDocument(result).toJson(QJsonDocument::Compact) + '\n');
    }, socket);
    answer->setObjectName(QString::number(id));

    const QString name = message["tool"_L1].toString();
    const QJsonObject tool = mcpTool(name);
    const auto run = tools_.constFind(name);
    if (run == tools_.cend())
        return answer->fail(u"This version of Muxora has no tool \"%1\"."_s.arg(name));
    if (const QString reason = whyNot(name); !reason.isEmpty())
        return answer->fail(reason);
    const AiCall call{message["arguments"_L1].toObject(), message["client"_L1].toString(), PaneId(message["terminal"_L1].toString()),
                      windows_.context().pane, message["network"_L1].toBool()};
    if (const QString wrong = wrongArguments(tool, call.arguments); !wrong.isEmpty())
        return answer->fail(wrong);
    if (settings_.value(accessSetting) == limited && run->permission
        && (settings_.value(settingOf(*run->permission)) == askFirst || changesAccess(*run->permission, call)))
        this->run([this, socket, name](const AiCall& call, AiAnswer& answer) { ask(socket, name, call, answer); }, call, *answer);
    else
        this->run(run->run, call, *answer);
}

void AiAccess::run(const AiTool& tool, const AiCall& call, AiAnswer& answer)
{
    try {
        tool(call, answer);
    } catch (const AiError& error) {
        answer.fail(error.text);
    }
}

void AiAccess::ask(QLocalSocket* socket, const QString& name, const AiCall& call, AiAnswer& answer)
{
    const Tool& tool = tools_[name];
    const Permission permission = permissions()[int(*tool.permission)];
    const bool inTerminal = tool.permission == AiPermission::ReadTerminals || tool.permission == AiPermission::UseTerminals;
    const bool somewhere = mcpTool(name)["inputSchema"_L1]["properties"_L1].toObject().contains("target"_L1);
    const CommandContext target = somewhere ? targetOf(call, windows_) : windows_.context();
    QList<PaneId> places{target.pane};
    if (const QJsonArray targets = call.arguments["targets"_L1].toArray(); !targets.isEmpty()) {
        places.clear();
        for (const QJsonValue& one : targets)
            places << targetOf({{{u"target"_s, one}}, call.client, call.terminal, call.shown}, windows_).pane;
    }
    QStringList asked{permission.setting};
    if (inTerminal) {
        asked.clear();
        for (const PaneId& place : places)
            asked << permission.setting + place.toString();
    }
    const bool everyTime = changesAccess(*tool.permission, call);
    const QStringList before = socket->property(allowedProperty).toStringList();
    if (!everyTime && std::ranges::all_of(asked, [&](const QString& one) { return before.contains(one); }))
        return run(tool.run, call, answer);
    // What the user allows is for this one, whatever is in front by then.
    AiCall confirmed = call;
    if (!call.arguments["target"_L1].toString().isEmpty() && !target.pane.isNull())
        confirmed.arguments.insert("target"_L1, target.pane.toString(QUuid::WithoutBraces));

    QJsonObject arguments = call.arguments;
    if (tool.describe)
        tool.describe(call, arguments);
    QStringList given;
    for (const QString& argument : arguments.keys()) {
        if (argument != "target"_L1 && argument != "targets"_L1)
            given << argument + u": "_s + aiArgumentText(arguments[argument]);
    }
    DialogRequest request;
    request.name = u"AiRequest"_s;
    request.title = QCoreApplication::translate("Muxora", "Let “%1” %2?").arg(call.client, tool.action);
    if (somewhere) {
        QStringList titles;
        for (const PaneId& place : places)
            titles << windows_.paneOptions(place).title;
        request.fields << DialogField{.id = u"target"_s, .label = QCoreApplication::translate("Muxora", "Where"), .kind = DialogField::Kind::Info, .value = titles.join(u", "_s)};
    }
    if (!given.isEmpty())
        request.fields << DialogField{.id = u"arguments"_s, .label = QCoreApplication::translate("Muxora", "Details"), .kind = DialogField::Kind::Lines, .value = given.join(u'\n'), .readOnly = true};
    if (everyTime) {
        request.text = QCoreApplication::translate("Muxora", "This changes what AI programs may do.");
    } else {
        const QString what = !inTerminal ? QCoreApplication::translate("Muxora", "“Always allow” is for all of “%1”.")
            : places.size() == 1         ? QCoreApplication::translate("Muxora", "“Always allow” is for “%1” in this terminal.")
                                         : QCoreApplication::translate("Muxora", "“Always allow” is for “%1” in these terminals.");
        request.text = what.arg(permission.title) + u'\n'
            + (call.network ? QCoreApplication::translate("Muxora", "It is also for other programs with this name at the same address, and ends when Muxora or its network access is closed.")
                            : QCoreApplication::translate("Muxora", "It ends when the program disconnects."));
    }
    request.unexpected = true;
    request.acceptText = QCoreApplication::translate("Muxora", "Allow once");
    if (!everyTime)
        request.discardText = QCoreApplication::translate("Muxora", "Always allow");
    request.cancelText = QCoreApplication::translate("Muxora", "Don't allow");
    const auto undecided = std::make_shared<bool>(true);
    const auto allow = [this, undecided, answer = QPointer(&answer), name, run = tool.run, confirmed] {
        if (!std::exchange(*undecided, false) || !answer)
            return;
        if (const QString reason = whyNot(name); !reason.isEmpty())
            return answer->fail(reason);
        this->run(run, confirmed, *answer);
    };
    request.accepted = [allow](const QVariantMap&) { allow(); };
    request.discarded = [allow, asked, socket = QPointer(socket)] {
        if (socket)
            socket->setProperty(allowedProperty, socket->property(allowedProperty).toStringList() << asked);
        allow();
    };
    const auto refuse = [undecided, answer = QPointer(&answer)](const QString& why) {
        if (std::exchange(*undecided, false) && answer)
            answer->fail(why);
    };
    request.finished = [refuse] { refuse(u"The user does not allow this. Ask them what to do instead."_s); };
    const quint64 dialog = windows_.openDialog(target.window, std::move(request));
    if (dialog == 0)
        return refuse(u"The user cannot be asked now: no window of Muxora is open."_s);
    connect(&answer, &QObject::destroyed, this, [this, dialog] { windows_.closeDialog(dialog); });
    QTimer::singleShot(mostAiTime, &answer, [refuse] { refuse(u"The user was asked to allow this, but has not answered. Tell them, and try again when they are there."_s); });
    workspace_.window(target.window)->alert(0); // Nothing if it is the active one.
}

} // namespace muxora
