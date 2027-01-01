// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "peek_size_command.hpp"
#include "size_limits.hpp"
#include <window_system/window_manager.hpp>

#include <QPointer>

namespace window_system {
namespace {

TabId targetTab(const CommandContext& context)
{
    return context.args.value("tab", context.tab).toUuid();
}

bool isAutoHideTab(const WindowManager* manager, TabId tab)
{
    const auto* group = manager->model().group(manager->model().groupForTab(tab));
    return group && group->location == GroupLocation::AutoHide;
}

Edge targetEdge(const WindowManager* manager, TabId tab)
{
    const auto* group = manager->model().group(manager->model().groupForTab(tab));
    return group ? group->edge : Edge::Left;
}

// Width and height of zero mean the default.
bool acceptableSize(int width, int height) { return (width == 0 || width >= 140) && (height == 0 || height >= 100); }

bool chooseSize(WindowManager* manager, const CommandContext& context, TabId tab)
{
    const QPointer<WindowManager> owner(manager);
    const auto edge = targetEdge(manager, tab);
    const auto current = manager->peekSizePolicy(tab, edge);
    DialogRequest request;
    request.name = QStringLiteral("PeekSizeDialog");
    request.title = QCoreApplication::translate("WindowSystem", "Auto-hide panel size");
    const auto suffix = QCoreApplication::translate("WindowSystem", " px");
    request.fields = {
        {QStringLiteral("PeekWidthInput"), QCoreApplication::translate("WindowSystem", "&Width"), DialogField::Kind::Integer,
         current.width.value_or(0), 0, maximumSize, suffix,
         QCoreApplication::translate("WindowSystem", "Default width")},
        {QStringLiteral("PeekHeightInput"), QCoreApplication::translate("WindowSystem", "&Height"), DialogField::Kind::Integer,
         current.height.value_or(0), 0, maximumSize, suffix,
         QCoreApplication::translate("WindowSystem", "Default height")}};
    request.acceptable = [](const QVariantMap& values) {
        return acceptableSize(values.value("PeekWidthInput").toInt(), values.value("PeekHeightInput").toInt());
    };
    request.applies = [owner, tab] { return owner && isAutoHideTab(owner, tab); };
    request.accepted = [owner, tab, edge](const QVariantMap& values) {
        const auto optional = [](int value) { return value == 0 ? std::optional<int>{} : std::optional<int>{value}; };
        if (owner) owner->setPeekSizePolicy(tab, edge, {optional(values.value("PeekWidthInput").toInt()), optional(values.value("PeekHeightInput").toInt())});
    };
    return manager->openDialog(context.window, std::move(request)) != 0;
}

bool setSize(WindowManager* manager, const CommandContext& context)
{
    const auto tab = targetTab(context);
    const bool explicitWidth = context.args.contains("width"), explicitHeight = context.args.contains("height");
    if (!explicitWidth && !explicitHeight) return chooseSize(manager, context, tab);
    if (!explicitWidth || !explicitHeight) return false;
    const int width = context.args.value("width").toInt(), height = context.args.value("height").toInt();
    if (!acceptableSize(width, height) || width > maximumSize || height > maximumSize) return false;
    return manager->setPeekSizePolicy(tab, targetEdge(manager, tab),
        {width == 0 ? std::optional<int>{} : std::optional<int>{width},
         height == 0 ? std::optional<int>{} : std::optional<int>{height}});
}

} // namespace

void registerPeekSizeCommands(WindowManager* manager)
{
    const auto enabled = [manager](const CommandContext& context) { return isAutoHideTab(manager, targetTab(context)); };
    const CommandArgument argTab{QStringLiteral("tab"), CommandArgument::Type::Id,
        QCoreApplication::translate("WindowSystem", "Tab ID; defaults to the current tab.")};
    manager->commands().add({.id = QStringLiteral("tab.peek.setSize"),
                             .title = QCoreApplication::translate("WindowSystem", "Panel size…"),
                             .category = QStringLiteral("layout"),
                             .enabled = enabled,
                             .execute = [manager](const CommandContext& context) { return setSize(manager, context); },
                             .arguments = {argTab,
                                           {QStringLiteral("width"), CommandArgument::Type::Integer,
                                            QCoreApplication::translate("WindowSystem", "Panel width in logical pixels (0 for default, at least 140); give with height or omit both to ask.")},
                                           {QStringLiteral("height"), CommandArgument::Type::Integer,
                                            QCoreApplication::translate("WindowSystem", "Panel height in logical pixels (0 for default, at least 100); give with width or omit both to ask.")}}});
    manager->commands().add({.id = QStringLiteral("tab.peek.resetSize"),
                             .title = QCoreApplication::translate("WindowSystem", "Reset panel size"),
                             .category = QStringLiteral("layout"),
                             .enabled = enabled,
                             .execute = [manager](const CommandContext& context) {
                                 const auto tab = targetTab(context);
                                 return manager->resetPeekSize(tab, targetEdge(manager, tab));
                             },
                             .arguments = {argTab}});
}

} // namespace window_system
