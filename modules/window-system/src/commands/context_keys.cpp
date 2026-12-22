// SPDX-License-Identifier: MIT
#include "docking/drag_transaction.hpp"
#include "window_manager_p.hpp"
#include <window_system/window_manager.hpp>

#include <QRegularExpression>

namespace window_system {
namespace {
constexpr int maximumKeys = 256;

bool validKey(const QString& key)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z][A-Za-z0-9_.]{0,63}\\z"));
    return pattern.match(key).hasMatch();
}

bool validValue(const QVariant& value)
{
    switch (value.metaType().id()) {
    case QMetaType::Bool: case QMetaType::Int: case QMetaType::UInt: case QMetaType::LongLong: case QMetaType::ULongLong:
    case QMetaType::Double: case QMetaType::Float: case QMetaType::QString: case QMetaType::QStringList: return true;
    default: return false;
    }
}

bool change(QVariantMap& keys, const QString& key, const QVariant& value)
{
    if (!validKey(key)) return false;
    if (!value.isValid()) { keys.remove(key); return true; }
    if (!validValue(value) || (!keys.contains(key) && keys.size() >= maximumKeys)) return false;
    keys.insert(key, value);
    return true;
}

QString modeName(ViewMode mode)
{
    switch (mode) {
    case ViewMode::Normal: return QStringLiteral("normal");
    case ViewMode::WindowFullscreen: return QStringLiteral("windowFullscreen");
    case ViewMode::GroupFullscreen: return QStringLiteral("groupFullscreen");
    case ViewMode::PaneFullscreen: return QStringLiteral("paneFullscreen");
    }
    return {};
}

QString locationName(GroupLocation location)
{
    switch (location) {
    case GroupLocation::Central: return QStringLiteral("central");
    case GroupLocation::Pinned: return QStringLiteral("pinned");
    case GroupLocation::AutoHide: return QStringLiteral("autoHide");
    }
    return {};
}
} // namespace

bool WindowManager::setContextKey(const QString& key, const QVariant& value) { return change(d->contextKeys, key, value); }

bool WindowManager::setPaneContextKey(PaneId pane, const QString& key, const QVariant& value)
{
    return d->descriptors.contains(pane) && change(d->paneContextKeys[pane], key, value);
}

QVariantMap WindowManager::contextKeys(const CommandContext& target) const
{
    QVariantMap keys{{QStringLiteral("keybindingSequencePending"), !d->pendingKeys.isEmpty()},
                     {QStringLiteral("dragActive"), d->drag->isActive()},
#ifdef Q_OS_WIN
                     {QStringLiteral("isWindows"), true},
#endif
    };
    if (const auto* window = d->model.window(target.window)) {
        const auto state = windowViewState(target.window);
        keys.insert(QStringLiteral("windowKind"), window->kind == WindowKind::Floating ? QStringLiteral("floating") : QStringLiteral("workbench"));
        keys.insert(QStringLiteral("groupCount"), int(d->model.centralGroups(target.window).size()));
        keys.insert(QStringLiteral("viewMode"), modeName(state.mode));
        keys.insert(QStringLiteral("zenMode"), state.zen);
        keys.insert(QStringLiteral("tabBarsVisible"), state.effective.tabBars);
        keys.insert(QStringLiteral("sideBarsVisible"), state.effective.sideBars);
        keys.insert(QStringLiteral("toolbarsVisible"), state.effective.toolbars);
        keys.insert(QStringLiteral("statusBarVisible"), state.effective.statusBar);
    }
    if (const auto* group = d->model.group(target.group)) {
        keys.insert(QStringLiteral("groupLocation"), locationName(group->location));
        keys.insert(QStringLiteral("tabCount"), int(group->tabs.size()));
    }
    if (d->model.tab(target.tab)) keys.insert(QStringLiteral("paneCount"), int(d->model.panes(target.tab).size()));
    if (const auto options = d->descriptors.constFind(target.pane); options != d->descriptors.cend())
        keys.insert(QStringLiteral("contentType"), options->contentType);
    keys.insert(d->contextKeys);
    keys.insert(d->paneContextKeys.value(target.pane));
    if (d->presenter) keys.insert(d->presenter->focusContextKeys(target.window));
    return keys;
}

} // namespace window_system
