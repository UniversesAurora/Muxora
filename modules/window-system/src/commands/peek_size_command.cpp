// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "peek_size_command.hpp"
#include "size_limits.hpp"
#include <window_system/window_manager.hpp>

#include <QMetaType>
#include <QPointer>
#include <cmath>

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

bool dimension(const QVariant& value, int minimum, int& result)
{
    const auto type = value.metaType().id();
    switch (type) {
    case QMetaType::Int: case QMetaType::UInt: case QMetaType::LongLong: case QMetaType::ULongLong:
    case QMetaType::Double: case QMetaType::Float: break;
    default: return false;
    }
    bool valid = false;
    const double number = value.toDouble(&valid);
    if (!valid || !std::isfinite(number) || (number != 0 && number < minimum) || number > maximumSize
        || std::floor(number) != number) return false;
    result = int(number);
    return true;
}

// Width and height of zero mean the default or filling the side.
bool acceptableSize(int width, int height) { return (width == 0 || width >= 140) && (height == 0 || height >= 100); }

bool chooseSize(WindowManager* manager, const CommandContext& context, TabId tab)
{
    const QPointer<WindowManager> owner(manager);
    const auto edge = targetEdge(manager, tab);
    const bool vertical = edge == Edge::Left || edge == Edge::Right;
    const auto current = manager->peekSizePolicy(tab, edge);
    DialogRequest request;
    request.name = QStringLiteral("PeekSizeDialog");
    request.title = QCoreApplication::translate("WindowSystem", "Auto-hide panel size");
    const auto suffix = QCoreApplication::translate("WindowSystem", " px");
    request.fields = {
        {QStringLiteral("PeekWidthInput"), QCoreApplication::translate("WindowSystem", "&Width"), DialogField::Kind::Integer,
         current.width.value_or(0), 0, maximumSize, suffix,
         vertical ? QCoreApplication::translate("WindowSystem", "Default width") : QCoreApplication::translate("WindowSystem", "Fill width")},
        {QStringLiteral("PeekHeightInput"), QCoreApplication::translate("WindowSystem", "&Height"), DialogField::Kind::Integer,
         current.height.value_or(0), 0, maximumSize, suffix,
         vertical ? QCoreApplication::translate("WindowSystem", "Fill height") : QCoreApplication::translate("WindowSystem", "Default height")}};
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
    int width = 0, height = 0;
    if (!dimension(context.args.value("width"), 140, width)
        || !dimension(context.args.value("height"), 100, height)) return false;
    return manager->setPeekSizePolicy(tab, targetEdge(manager, tab),
        {width == 0 ? std::optional<int>{} : std::optional<int>{width},
         height == 0 ? std::optional<int>{} : std::optional<int>{height}});
}

} // namespace

void registerPeekSizeCommands(WindowManager* manager)
{
    const auto enabled = [manager](const CommandContext& context) { return isAutoHideTab(manager, targetTab(context)); };
    manager->commands().add({"tab.peek.setSize", QCoreApplication::translate("WindowSystem", "Set auto-hide panel size…"), "layout", {}, enabled,
        [manager](const CommandContext& context) { return setSize(manager, context); }});
    manager->commands().add({"tab.peek.resetSize", QCoreApplication::translate("WindowSystem", "Reset auto-hide panel size"), "layout", {}, enabled,
        [manager](const CommandContext& context) {
            const auto tab = targetTab(context);
            return manager->resetPeekSize(tab, targetEdge(manager, tab));
        }});
}

} // namespace window_system
