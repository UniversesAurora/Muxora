#include "ai_window_tools.hpp"

#include "ai_search.hpp"
#include "ai_targets.hpp"
#include "control/terminal_info.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QPointer>
#include <QQuickWindow>
#include <QTimer>
#include <algorithm>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

constexpr qsizetype mostCommands = 50;
constexpr int mostPixels = 1568; // Of a side. Many models make what is larger smaller.

QString placeOf(const GroupRecord& group)
{
    if (group.location == GroupLocation::Central)
        return u"center"_s;
    const QString edge = group.edge == Edge::Left ? u"left"_s : group.edge == Edge::Right ? u"right"_s
        : group.edge == Edge::Top                 ? u"top"_s
                                                  : u"bottom"_s;
    return group.location == GroupLocation::AutoHide ? edge + u" edge, hidden until used"_s : edge + u" edge"_s;
}

QJsonObject describe(PaneId id, const WindowManager& windows, const QuickWorkspace& workspace)
{
    const TabOptions options = windows.paneOptions(id);
    QJsonObject pane{{u"id"_s, shortId(id)}, {u"title"_s, options.title}, {u"content"_s, options.contentType}};
    if (const auto* terminal = qobject_cast<const TerminalPane*>(workspace.content(id))) {
        const TerminalInfo info = terminalInfo(*terminal, options);
        pane.insert("type"_L1, info.type);
        pane.insert("status"_L1, info.status);
        pane.insert("columns"_L1, info.columns);
        pane.insert("rows"_L1, info.rows);
        if (!info.directory.isEmpty())
            pane.insert("directory"_L1, info.directory);
        if (const ShellState shell = terminal->session().shell(); shell.running())
            pane.insert("running"_L1, shell.command.sensitive || shell.command.command.isEmpty() ? QJsonValue(true) : shell.command.command);
    }
    return pane;
}

// How JSON calls it.
QString typeOf(const CommandArgument& argument)
{
    switch (argument.type) {
    case CommandArgument::Type::Integer: return u"integer"_s;
    case CommandArgument::Type::Number: return u"number"_s;
    case CommandArgument::Type::Boolean: return u"boolean"_s;
    case CommandArgument::Type::List: return u"array"_s;
    case CommandArgument::Type::Text:
    case CommandArgument::Type::Id: break;
    }
    return u"string"_s;
}

QJsonObject describe(const CommandArgument& argument)
{
    QJsonObject shown{{u"name"_s, argument.name}, {u"type"_s, typeOf(argument)}, {u"description"_s, argument.description}};
    if (!argument.values.isEmpty())
        shown.insert("values"_L1, QJsonArray::fromStringList(argument.values));
    if (argument.required)
        shown.insert("required"_L1, true);
    return shown;
}

QJsonObject readState(const WindowManager& windows, const QuickWorkspace& workspace)
{
    const LayoutModel& model = windows.model();
    // Only said where it is so, as most are not.
    const auto mark = [](QJsonObject& object, bool active) {
        if (active)
            object.insert("active"_L1, true);
    };
    QJsonArray windowList;
    for (const WindowId& windowId : model.windowOrder()) {
        const WindowRecord& window = *model.window(windowId);
        QJsonArray groups;
        for (const GroupId& groupId : model.centralGroups(windowId) + window.edgeGroups) {
            const GroupRecord& group = *model.group(groupId);
            QJsonArray tabs;
            for (const TabId& tabId : group.tabs) {
                const TabRecord& record = *model.tab(tabId);
                QJsonArray panes;
                for (const PaneId& paneId : model.panes(tabId)) {
                    QJsonObject pane = describe(paneId, windows, workspace);
                    mark(pane, paneId == record.activePane);
                    panes.append(pane);
                }
                QJsonObject tab{{u"id"_s, shortId(tabId)}, {u"title"_s, record.title}, {u"panes"_s, panes}};
                mark(tab, tabId == group.activeTab);
                if (!record.folder.isNull())
                    tab.insert("folder"_L1, shortId(record.folder));
                tabs.append(tab);
            }
            QJsonObject shown{{u"id"_s, shortId(groupId)}, {u"place"_s, placeOf(group)}, {u"tabs"_s, tabs}};
            if (!group.name.isEmpty())
                shown.insert("name"_L1, group.name);
            QJsonArray folders;
            for (const TabFolderRecord& folder : group.folders)
                folders.append(QJsonObject{{u"id"_s, shortId(folder.id)}, {u"name"_s, folder.name}});
            if (!folders.isEmpty())
                shown.insert("folders"_L1, folders);
            mark(shown, groupId == window.activeGroup);
            groups.append(shown);
        }
        QJsonObject shown{{u"id"_s, shortId(windowId)}, {u"title"_s, windows.windowCaption(windowId)}, {u"groups"_s, groups}};
        mark(shown, windowId == windows.context().window);
        windowList.append(shown);
    }
    return {{u"windows"_s, windowList}};
}

QJsonObject listCommands(const AiCall& call, WindowManager& windows)
{
    const QVector<Command> commands = windows.commands().commands();
    const QStringList words = searchWords(call.arguments["query"_L1].toString());
    if (words.isEmpty()) {
        QMap<QString, int> categories;
        for (const Command& command : commands)
            ++categories[command.category];
        QJsonObject counts;
        for (const auto& [category, count] : categories.asKeyValueRange())
            counts.insert(category, count);
        return {{u"categories"_s, counts}};
    }
    const auto matches = bestMatches(commands, words, [](const Command& command) {
        QString text = command.id + u' ' + command.title + u' ' + command.category;
        for (const CommandArgument& argument : command.arguments)
            text += u' ' + argument.name + u' ' + argument.values.join(u' ');
        return text;
    });
    const CommandContext target = targetOf(call, windows);
    QJsonArray found;
    for (const Command& command : matches.items.first(std::min(matches.items.size(), mostCommands))) {
        QJsonObject shown{{u"id"_s, command.id}, {u"title"_s, command.title}, {u"category"_s, command.category},
                          {u"available"_s, !command.enabled || command.enabled(target)}};
        if (const auto on = windows.commandChecked(command.id, target))
            shown.insert("on"_L1, *on);
        if (!command.shortcut.isEmpty())
            shown.insert("keys"_L1, command.shortcut.toString(QKeySequence::PortableText));
        QJsonArray arguments;
        for (const CommandArgument& argument : command.arguments)
            arguments.append(describe(argument));
        if (!arguments.isEmpty())
            shown.insert("arguments"_L1, arguments);
        found.append(shown);
    }
    QJsonObject result{{u"commands"_s, found}};
    if (!matches.all)
        result.insert("note"_L1, notAllWords);
    if (matches.items.size() > mostCommands)
        result.insert("more"_L1, u"%1 others match. Use more words."_s.arg(matches.items.size() - mostCommands));
    return result;
}

QVariantMap withFullIds(const Command& command, QVariantMap args, WindowManager& windows);

QVariant withFullIds(const QVariant& value, WindowManager& windows)
{
    if (value.metaType().id() == QMetaType::QString)
        return fullId(value.toString(), windows);
    if (value.metaType().id() == QMetaType::QVariantList) {
        QVariantList list = value.toList();
        for (QVariant& item : list)
            item = withFullIds(item, windows);
        return list;
    }
    QVariantMap step = value.toMap(); // Of a sequence of commands.
    const Command* command = windows.commands().find(step.value(u"command"_s).toString());
    if (!command || !step.contains(u"args"_s))
        return value;
    step[u"args"_s] = withFullIds(*command, step[u"args"_s].toMap(), windows);
    return step;
}

// Commands take whole ids, AI programs have short ones.
QVariantMap withFullIds(const Command& command, QVariantMap args, WindowManager& windows)
{
    for (const CommandArgument& argument : command.arguments) {
        if ((argument.type == CommandArgument::Type::Id || argument.type == CommandArgument::Type::List) && args.contains(argument.name))
            args[argument.name] = withFullIds(args[argument.name], windows);
    }
    return args;
}

QJsonObject runCommand(const AiCall& call, WindowManager& windows)
{
    const QString id = call.arguments["command"_L1].toString();
    const Command* command = windows.commands().find(id);
    if (!command)
        throw AiError{u"There is no command \"%1\". command_list finds them."_s.arg(id)};
    CommandContext target = targetOf(call, windows);
    target.args = withFullIds(*command, call.arguments["arguments"_L1].toObject().toVariantMap(), windows);
    for (const QString& name : target.args.keys()) {
        if (std::ranges::find(command->arguments, name, &CommandArgument::name) == command->arguments.end())
            throw AiError{u"\"%1\" has no argument \"%2\"."_s.arg(id, name)};
    }
    if (const CommandArgument* unfit = command->unfitArgument(target.args)) {
        throw AiError{u"The argument \"%1\" is missing or not what it has to be: %2"_s
                          .arg(unfit->name, QString::fromUtf8(QJsonDocument(describe(*unfit)).toJson(QJsonDocument::Compact)))};
    }
    if (command->enabled && !command->enabled(target))
        throw AiError{u"\"%1\" is not available for this target now, or not with these arguments."_s.arg(id)};
    QString question;
    const auto asked = QObject::connect(&windows, &WindowManager::userAsked, &windows, [&question](const QString& title) { question = title; });
    const bool done = windows.executeInContext(id, target);
    QObject::disconnect(asked);
    if (!done && question.isNull())
        throw AiError{u"\"%1\" did nothing with this target and these arguments."_s.arg(id)};
    const CommandContext now = windows.context();
    QJsonObject active;
    if (!now.window.isNull())
        active.insert("window"_L1, shortId(now.window));
    if (!now.tab.isNull())
        active.insert("tab"_L1, shortId(now.tab));
    if (!now.pane.isNull())
        active.insert("pane"_L1, shortId(now.pane));
    QJsonObject result{{u"ran"_s, id}, {u"active"_s, active}};
    if (!question.isNull())
        result.insert("asks_user"_L1, openDialogText(question));
    return result;
}

void takePicture(const AiCall& call, const WindowManager& windows, const QuickWorkspace& workspace, AiAnswer& answer)
{
    const CommandContext target = targetOf(call, windows);
    QQuickWindow* window = workspace.window(target.window);
    if (!window)
        throw AiError{u"No window is open."_s};
    const QQuickItem* part = call.arguments["part"_L1].toString() == "pane"_L1 ? workspace.content(target.pane) : window->contentItem();
    if (!part || !part->isVisible())
        throw AiError{u"This pane cannot be seen now: another tab of its group is in front."_s};
    // What was done just before may still move. What never rests, such as the
    // output of a program, is taken as it is after a second.
    auto* timer = new QTimer(&answer);
    timer->callOnTimeout(&answer, [&answer, timer, window = QPointer(window), part = QPointer(part), last = window->grabWindow(), tries = 0]() mutable {
        if (!window || !part) {
            timer->stop();
            answer.fail(u"It has been closed."_s);
            return;
        }
        QImage picture = window->grabWindow();
        if (picture != last && ++tries < 10) {
            last = std::move(picture);
            return;
        }
        timer->stop();
        const qreal ratio = picture.devicePixelRatio();
        const QRectF place = part->mapRectToScene(part->boundingRect());
        picture = picture.copy(QRectF(place.topLeft() * ratio, place.size() * ratio).toRect());
        if (std::max(picture.width(), picture.height()) > mostPixels)
            picture = picture.scaled(mostPixels, mostPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        answer.give(picture);
    });
    timer->start(100);
}

} // namespace

void addWindowTools(AiAccess& access, WindowManager& windows, const QuickWorkspace& workspace)
{
    access.addTool(u"state_read"_s, [&windows, &workspace](const AiCall& call, AiAnswer& answer) {
        QJsonObject state = readState(windows, workspace);
        if (!windows.model().tabForPane(call.terminal).isNull())
            state.insert("here"_L1, shortId(call.terminal));
        answer.give(state);
    });
    access.addTool(u"command_list"_s, [&windows](const AiCall& call, AiAnswer& answer) { answer.give(listCommands(call, windows)); });
    access.addTool(u"command_run"_s, AiPermission::Control, QCoreApplication::translate("Muxora", "run a command of Muxora"), [&windows](const AiCall& call, AiAnswer& answer) { answer.give(runCommand(call, windows)); });
    access.addTool(u"screenshot"_s, AiPermission::SeeWindows, QCoreApplication::translate("Muxora", "take a picture of a window"), [&windows, &workspace](const AiCall& call, AiAnswer& answer) { takePicture(call, windows, workspace, answer); });
}

} // namespace muxora
