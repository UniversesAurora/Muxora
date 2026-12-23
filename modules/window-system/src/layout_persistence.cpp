#include <QCoreApplication>
#include "window_manager_p.hpp"
#include <window_system/window_manager.hpp>
#include "commands/command_dialogs.hpp"
#include "platform/window_placement.hpp"
#include "chrome/strip_layout_state.hpp"
#include "size_limits.hpp"
#include "view_state_p.hpp"
#include "style/tab_appearance_p.hpp"
#include <QEvent>
#include <QGuiApplication>
#include <QJsonArray>
#include <QPointer>
#include <QScopeGuard>
#include <QScreen>
#include <QSet>
#include <QTimer>
#include <algorithm>
#include <limits>
#include <optional>

namespace window_system {
namespace {

QJsonObject visibilityToJson(const BarVisibility& bars)
{
    return {{"toolbars", bars.toolbars}, {"statusBar", bars.statusBar}, {"tabBars", bars.tabBars}, {"sideBars", bars.sideBars}};
}
QJsonObject visibilityProfilesToJson(const QHash<WindowKind, BarVisibility>& profiles)
{
    QJsonObject object;
    for (const auto kind : {WindowKind::Workbench, WindowKind::Floating})
        if (profiles.contains(kind)) object.insert(kind == WindowKind::Workbench ? "workbench" : "floating", visibilityToJson(profiles.value(kind)));
    return object;
}
OperationResult parseVisibilityProfiles(const QJsonValue& value, QHash<WindowKind, BarVisibility>& result)
{
    if (value.isUndefined()) return {true, {}};
    if (!value.isObject()) return {false, QCoreApplication::translate("WindowSystem", "Invalid bar visibility profile")};
    const auto object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
        if ((it.key() != "workbench" && it.key() != "floating") || !it.value().isObject())
            return {false, QCoreApplication::translate("WindowSystem", "Invalid bar visibility window type")};
        const auto bars = it.value().toObject();
        if (bars.size() != 4) return {false, QCoreApplication::translate("WindowSystem", "Missing bar visibility fields")};
        for (const auto key : {"toolbars", "statusBar", "tabBars", "sideBars"})
            if (!bars.value(key).isBool()) return {false, QCoreApplication::translate("WindowSystem", "Invalid bar visibility field type")};
        result.insert(it.key() == "workbench" ? WindowKind::Workbench : WindowKind::Floating,
            {bars.value("toolbars").toBool(), bars.value("statusBar").toBool(), bars.value("tabBars").toBool(), bars.value("sideBars").toBool()});
    }
    return {true, {}};
}

QRect savedWindowGeometry(const QJsonObject& object)
{
    // Bound untrusted JSON before QRect arithmetic. Qt's widget size limit is
    // large enough for desktop layouts.
    return {qBound(-maximumSize, object.value("x").toInt(), maximumSize),
            qBound(-maximumSize, object.value("y").toInt(), maximumSize),
            qBound(480, object.value("width").toInt(1000), maximumSize),
            qBound(320, object.value("height").toInt(700), maximumSize)};
}

QList<QRect> availableScreenGeometries()
{
    QList<QRect> available;
    for (const auto* screen : qApp->screens()) available.append(screen->availableGeometry());
    return available;
}

OperationResult validateStripLayout(const QJsonValue& value)
{
    if (value.isUndefined()) return {true, {}};
    if (!value.isObject()) return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar layout")};
    const auto object = value.toObject();
    if (object.isEmpty()) return {true, {}};
    if (object.contains("locked") && !object.value("locked").isBool())
        return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar lock setting")};
    QSet<QString> seen;
    for (const auto* field : {"rows", "bottomRows"}) {
        const auto rows = object.value(field);
        if (rows.isUndefined()) continue;
        if (!rows.isArray()) return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar row layout")};
        for (const auto& row : rows.toArray()) {
            if (!row.isArray()) return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar row layout")};
            for (const auto& entry : row.toArray()) {
                if (!entry.isString() || entry.toString().isEmpty() || seen.contains(entry.toString()))
                    return {false, QCoreApplication::translate("WindowSystem", "Duplicate or invalid toolbar ID")};
                seen.insert(entry.toString());
            }
        }
    }
    const auto settings = object.value("strips");
    if (settings.isUndefined()) return {true, {}};
    if (!settings.isObject()) return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar setting")};
    const auto entries = settings.toObject();
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        if (it.key().isEmpty() || !it->isObject()) return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar setting")};
        const auto strip = it->toObject();
        for (const auto* flag : {"visible", "contentVisible", "naturalWidthPriority"})
            if (strip.contains(flag) && !strip.value(flag).isBool()) return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar visibility setting")};
        const auto width = strip.value("width");
        if (!width.isUndefined() && (!width.isDouble() || width.toDouble() != width.toInt(-2)
            || width.toInt(-2) < -1 || width.toInt(-2) > maximumSize)) return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar width")};
        const bool options = it.key() != "title" && it.key() != "caption-controls";
        if (!width.isUndefined() && width.toInt() != -1
            && width.toInt() < minimumStripSavedWidth(options, object.value("locked").toBool(true)))
            return {false, QCoreApplication::translate("WindowSystem", "Toolbar width is below the recoverable minimum")};
        const auto sizing = strip.value("sizing");
        if (!sizing.isUndefined() && sizing != "elastic" && sizing != "content") return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar sizing setting")};
        const auto excluded = strip.value("excluded");
        if (excluded.isUndefined()) continue;
        if (!excluded.isArray()) return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar button setting")};
        QSet<QString> buttons;
        for (const auto& button : excluded.toArray()) {
            if (!button.isString() || button.toString().isEmpty() || buttons.contains(button.toString()))
                return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar button ID")};
            buttons.insert(button.toString());
        }
    }
    return {true, {}};
}

QString toolbarKindKey(WindowKind kind)
{
    return kind == WindowKind::Workbench ? QStringLiteral("workbench") : QStringLiteral("floating");
}

QString captionButtonOrderKey(CaptionButtonOrder order)
{
    switch (order) {
    case CaptionButtonOrder::Windows: return QStringLiteral("windows");
    case CaptionButtonOrder::Reversed: return QStringLiteral("reversed");
    case CaptionButtonOrder::MacOS: return QStringLiteral("macos");
    }
    return QStringLiteral("windows");
}

std::optional<CaptionButtonOrder> captionButtonOrderFromKey(const QString& key)
{
    for (const auto order : {CaptionButtonOrder::Windows, CaptionButtonOrder::Reversed, CaptionButtonOrder::MacOS})
        if (captionButtonOrderKey(order) == key) return order;
    return std::nullopt;
}

OperationResult validateToolbarKinds(const QJsonValue& value)
{
    if (value.isUndefined()) return {true, {}};
    if (!value.isObject()) return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar layout for window type")};
    const auto layouts = value.toObject();
    for (auto it = layouts.begin(); it != layouts.end(); ++it) {
        if (it.key() != "workbench" && it.key() != "floating")
            return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar window type")};
        const auto parsed = validateStripLayout(it.value());
        if (!parsed) return parsed;
        const auto layout = it->toObject();
        if (!layout.value("rows").isArray()) return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar row layout")};
        const auto settings = layout.value("strips").toObject();
        QSet<QString> ids;
        for (const auto* field : {"rows", "bottomRows"})
            for (const auto& row : layout.value(field).toArray())
                for (const auto& entry : row.toArray()) ids.insert(entry.toString());
        for (auto setting = settings.begin(); setting != settings.end(); ++setting) ids.insert(setting.key());
        const bool mixed = it.key() == "workbench" ? ids.contains("floating-menu")
            : ids.contains("menu") || ids.contains("workspace");
        if (mixed) return {false, QCoreApplication::translate("WindowSystem", "Toolbar layouts for different window types cannot be mixed")};
        const QStringList required = it.key() == "workbench"
            ? QStringList{"menu", "workspace", "title", "caption-controls"}
            : QStringList{"floating-menu", "title", "caption-controls"};
        QSet<QString> positioned;
        for (const auto* field : {"rows", "bottomRows"})
            for (const auto& row : layout.value(field).toArray())
                for (const auto& entry : row.toArray()) positioned.insert(entry.toString());
        for (const auto& id : required)
            if (!positioned.contains(id) || !settings.value(id).isObject())
                return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar layout")};
    }
    return {true, {}};
}

// Every field a saved window record may contain. saveViewLayout() writes
// only these and restoreLayout() rejects any other, so the current format is
// defined once and an obsolete field can never be read back silently.
const QSet<QString>& windowRecordFields()
{
    static const QSet<QString> fields{"id", "title", "x", "y", "width", "height", "maximized", "tabBarsVisible",
        "sideBarsVisible", "toolbarsVisible", "statusBarVisible", "hiddenStatusItems", "strips", "barLayouts", "stripLayouts"};
    return fields;
}

} // namespace

QJsonObject WindowManager::saveLayout() const
{
    // Persist the last committed view during a drag, never its carrier,
    // insertion gaps or transient edge presentation coordinates.
    if (d->drag->hasStableLayout()) return d->drag->stableLayout();
    auto layout = saveViewLayout();
    layout.insert("model", d->model.toJson());
    return layout;
}
QJsonObject WindowManager::saveViewLayout() const
{
    QJsonArray windows, panes;
    for (const auto id : d->model.windowOrder()) {
        // A window no presentation has placed keeps everything but its
        // position, which restoring then chooses.
        const auto placed = d->presenter ? d->presenter->normalGeometry(id) : QRect();
        const auto size = placed.isValid() ? placed.size() : d->options.value(id).size;
        QJsonObject record{{"id", id.toString(QUuid::WithoutBraces)}, {"title", d->options.value(id).title},
            {"width", size.width()}, {"height", size.height()},
            {"maximized", placed.isValid() && d->presenter->isWindowMaximized(id)},
            {"tabBarsVisible", d->options.value(id).tabBarsVisible},
            {"sideBarsVisible", d->options.value(id).sideBarsVisible},
            {"toolbarsVisible", d->options.value(id).toolbarsVisible},
            {"statusBarVisible", d->options.value(id).statusBarVisible},
            {"hiddenStatusItems", QJsonArray::fromStringList(d->options.value(id).hiddenStatusItems)}};
        // A window without a toolbar layout of its own shows the defaults,
        // which restoring rebuilds; an empty layout cannot be restored.
        const auto kind = d->model.window(id)->kind;
        const auto layouts = d->toolbarLayouts.value(id);
        if (!layouts.value(kind).isEmpty()) record.insert("strips", layouts.value(kind));
        record.insert("barLayouts", visibilityProfilesToJson(d->windowVisibility.value(id)));
        QJsonObject inactive;
        for (auto layout = layouts.cbegin(); layout != layouts.cend(); ++layout)
            if (layout.key() != kind && !layout.value().isEmpty()) inactive.insert(toolbarKindKey(layout.key()), layout.value());
        if (!inactive.isEmpty()) record.insert("stripLayouts", inactive);
        if (placed.isValid()) { record.insert("x", placed.x()); record.insert("y", placed.y()); }
#ifndef QT_NO_DEBUG
        for (auto field = record.constBegin(); field != record.constEnd(); ++field)
            Q_ASSERT_X(windowRecordFields().contains(field.key()), "saveViewLayout", "add the field to windowRecordFields()");
#endif
        windows.append(record);
    }
    for (auto it = d->descriptors.cbegin(); it != d->descriptors.cend(); ++it)
        panes.append(QJsonObject{{"id", it.key().toString(QUuid::WithoutBraces)}, {"title", it->title}, {"name", it->name},
            {"type", it->contentType}, {"state", QJsonObject::fromVariantMap(it->state)}, {"showIcon", it->showIcon},
            {"topBarSharing", it->topBarSharing == PaneBarSharing::Shared ? "shared" : "perPane"},
            {"bottomBarSharing", it->bottomBarSharing == PaneBarSharing::Shared ? "shared" : "perPane"}});
    QJsonObject profiles;
    for (const auto kind : {WindowKind::Workbench, WindowKind::Floating})
        if (d->toolbarProfiles.contains(kind)) profiles.insert(toolbarKindKey(kind), d->toolbarProfiles.value(kind));
    return {{"schemaVersion", 1}, {"windows", windows}, {"panes", panes},
        {"toolbarProfiles", profiles},
        {"visibilityProfiles", visibilityProfilesToJson(d->visibilityProfiles)},
        {"tabAppearance", tabAppearanceToJson(d->appearance)},
        {"behavior", QJsonObject{{"inputMethodScope", inputMethodScopeKey(d->behavior.inputMethodScope)},
            {"dragOutsideFloating", d->behavior.dragOutsideKind == WindowKind::Floating},
            {"closeEmptyWorkbench", d->behavior.closeEmptyWorkbench}, {"revealDuringDrag", d->behavior.revealDuringDrag},
            {"revealDelayMs", d->behavior.revealDelayMs}, {"newTabPosition", int(d->behavior.newTabPosition)},
            {"hideSingleTabWorkbench", d->behavior.hideSingleTabWorkbench}, {"hideSingleTabFloating", d->behavior.hideSingleTabFloating},
            {"hideToolbarOptionsWhenLocked", d->behavior.hideToolbarOptionsWhenLocked},
            {"captionButtonOrder", captionButtonOrderKey(d->behavior.captionButtonOrder)},
            {"zenFullscreenMode", int(d->behavior.zenFullscreenMode)}}}};
}
OperationResult WindowManager::restoreLayout(const QJsonObject& snapshot)
{
    const QPointer<WindowManager> self(this);
    if (snapshot.value("schemaVersion").toInt() != 1) return {false, QCoreApplication::translate("WindowSystem", "Invalid layout version")};
    LayoutModel candidate;
    const auto parsed = candidate.fromJson(snapshot.value("model").toObject()); if (!parsed) return parsed;
    TabAppearance restoredAppearance;
    const auto parsedAppearance = parseTabAppearance(snapshot.value("tabAppearance"), restoredAppearance);
    if (!parsedAppearance) return parsedAppearance;
    QHash<WindowKind, BarVisibility> restoredVisibilityProfiles;
    QHash<WindowId, QHash<WindowKind, BarVisibility>> restoredWindowVisibility;
    if (!snapshot.value("visibilityProfiles").isObject() || !snapshot.value("toolbarProfiles").isObject())
        return {false, QCoreApplication::translate("WindowSystem", "Invalid layout version")};
    const auto visibilityParsed = parseVisibilityProfiles(snapshot.value("visibilityProfiles"), restoredVisibilityProfiles);
    if (!visibilityParsed) return visibilityParsed;
    const auto parsedProfiles = validateToolbarKinds(snapshot.value("toolbarProfiles"));
    if (!parsedProfiles) return parsedProfiles;
    QHash<WindowKind, QJsonObject> restoredProfiles;
    const auto profiles = snapshot.value("toolbarProfiles").toObject();
    for (const auto kind : {WindowKind::Workbench, WindowKind::Floating})
        if (profiles.contains(toolbarKindKey(kind))) restoredProfiles.insert(kind, profiles.value(toolbarKindKey(kind)).toObject());
    QHash<WindowId, QJsonObject> restoredCurrentStrips;
    QHash<WindowId, QJsonObject> restoredInactiveStrips;
    WindowBehavior restoredBehavior;
    const auto settings = snapshot.value("behavior").toObject();
    const auto inputScope = settings.value("inputMethodScope");
    if (!inputScope.isUndefined()) {
        const auto parsedScope = inputMethodScopeFromKey(inputScope.toString());
        if (!inputScope.isString() || !parsedScope)
            return {false, QCoreApplication::translate("WindowSystem", "Invalid input method scope")};
        restoredBehavior.inputMethodScope = *parsedScope;
    }
    for (const auto key : {"hideSingleTabWorkbench", "hideSingleTabFloating"})
        if (settings.contains(key) && !settings.value(key).isBool()) return {false, QCoreApplication::translate("WindowSystem", "Invalid single-tab bar visibility setting")};
    restoredBehavior.hideSingleTabWorkbench = settings.value("hideSingleTabWorkbench").toBool(false);
    restoredBehavior.hideSingleTabFloating = settings.value("hideSingleTabFloating").toBool(true);
    if (settings.contains("hideToolbarOptionsWhenLocked") && !settings.value("hideToolbarOptionsWhenLocked").isBool())
        return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbar options visibility setting")};
    restoredBehavior.hideToolbarOptionsWhenLocked = settings.value("hideToolbarOptionsWhenLocked").toBool(false);
    const auto captionOrder = settings.value("captionButtonOrder");
    if (!captionOrder.isUndefined()) {
        const auto parsedOrder = captionButtonOrderFromKey(captionOrder.toString());
        if (!captionOrder.isString() || !parsedOrder)
            return {false, QCoreApplication::translate("WindowSystem", "Invalid window control button order setting")};
        restoredBehavior.captionButtonOrder = *parsedOrder;
    }
    const auto position = settings.value("newTabPosition");
    if (!position.isUndefined() && (!position.isDouble() || position.toDouble() != position.toInt(-1)
        || position.toInt(-1) < int(NewTabPosition::Beginning) || position.toInt(-1) > int(NewTabPosition::End)))
        return {false, QCoreApplication::translate("WindowSystem", "Invalid new tab position")};
    restoredBehavior.newTabPosition = NewTabPosition(position.toInt(int(NewTabPosition::AfterActive)));
    const auto zenMode = settings.value("zenFullscreenMode");
    if (!zenMode.isUndefined() && (!zenMode.isDouble() || zenMode.toDouble() != zenMode.toInt(-1)
        || !validZenFullscreenMode(ViewMode(zenMode.toInt(-1)))))
        return {false, QCoreApplication::translate("WindowSystem", "Invalid Zen fullscreen type")};
    restoredBehavior.zenFullscreenMode = ViewMode(zenMode.toInt(int(ViewMode::WindowFullscreen)));
    restoredBehavior.dragOutsideKind = settings.value("dragOutsideFloating").toBool(true) ? WindowKind::Floating : WindowKind::Workbench;
    restoredBehavior.closeEmptyWorkbench = settings.value("closeEmptyWorkbench").toBool();
    restoredBehavior.revealDuringDrag = settings.value("revealDuringDrag").toBool(true);
    restoredBehavior.revealDelayMs = qBound(200, settings.value("revealDelayMs").toInt(500), 2000);
    for (const auto& entry : snapshot.value("windows").toArray()) {
        const auto object = entry.toObject();
        for (auto field = object.begin(); field != object.end(); ++field)
            if (!windowRecordFields().contains(field.key())) return {false, QCoreApplication::translate("WindowSystem", "Invalid layout version")};
        const WindowId id(object.value("id").toString());
        if (!candidate.window(id)) continue;
        if (object.contains("tabBarsVisible") && !object.value("tabBarsVisible").isBool())
            return {false, QCoreApplication::translate("WindowSystem", "Invalid tab bar visibility setting")};
        if (object.contains("sideBarsVisible") && !object.value("sideBarsVisible").isBool())
            return {false, QCoreApplication::translate("WindowSystem", "Invalid sidebar visibility setting")};
        if (object.contains("toolbarsVisible") && !object.value("toolbarsVisible").isBool())
            return {false, QCoreApplication::translate("WindowSystem", "Invalid toolbars visibility setting")};
        if (object.contains("statusBarVisible") && !object.value("statusBarVisible").isBool())
            return {false, QCoreApplication::translate("WindowSystem", "Invalid status bar visibility setting")};
        const auto hiddenItems = object.value("hiddenStatusItems");
        QHash<WindowKind, BarVisibility> windowBars;
        const auto windowBarsParsed = parseVisibilityProfiles(object.value("barLayouts"), windowBars);
        if (!windowBarsParsed) return windowBarsParsed;
        restoredWindowVisibility.insert(id, windowBars);
        if (!hiddenItems.isUndefined()) {
            if (!hiddenItems.isArray() || hiddenItems.toArray().size() > 130)
                return {false, QCoreApplication::translate("WindowSystem", "Invalid status item visibility setting")};
            QSet<QString> seen;
            for (const auto& item : hiddenItems.toArray()) {
                // Script/provider definitions can be absent during startup.
                // Keep bounded dormant preferences without rejecting the
                // entire workspace or manufacturing a live status control.
                if (!item.isString() || item.toString().isEmpty() || item.toString().size() > 256
                    || item.toString().trimmed() != item.toString() || seen.contains(item.toString()))
                    return {false, QCoreApplication::translate("WindowSystem", "Invalid status item ID")};
                seen.insert(item.toString());
            }
        }
        const auto parsedStrips = validateStripLayout(object.value("strips"));
        if (!parsedStrips) return parsedStrips;
        const auto parsedInactive = validateToolbarKinds(object.value("stripLayouts"));
        if (!parsedInactive) return parsedInactive;
        const auto kind = candidate.window(id)->kind;
        const auto current = object.value("strips");
        const auto parsedCurrent = validateToolbarKinds(QJsonObject{{toolbarKindKey(kind), current}});
        if (!parsedCurrent) return parsedCurrent;
        restoredCurrentStrips.insert(id, current.toObject());
        restoredInactiveStrips.insert(id, object.value("stripLayouts").toObject());
    }
    QHash<PaneId, TabOptions> descriptors;
    for (const auto& entry : snapshot.value("panes").toArray()) {
        const auto object = entry.toObject(); const PaneId id(object.value("id").toString());
        if (id.isNull() || descriptors.contains(id)) return {false, QCoreApplication::translate("WindowSystem", "Duplicate or invalid content ID")};
        TabOptions options{object.value("title").toString(), object.value("type").toString(),
            object.value("state").toObject().toVariantMap(), object.value("showIcon").toBool(true)};
        options.name = object.value("name").toString();
        for (const bool top : {true, false}) {
            const auto key = top ? "topBarSharing" : "bottomBarSharing";
            const auto value = object.value(key);
            if (!value.isUndefined() && (!value.isString() || (value.toString() != "shared" && value.toString() != "perPane")))
                return {false, QCoreApplication::translate("WindowSystem", "Invalid pane bar sharing setting")};
            (top ? options.topBarSharing : options.bottomBarSharing) = value.toString() == "perPane"
                ? PaneBarSharing::PerPane : PaneBarSharing::Shared;
        }
        descriptors.insert(id, options);
    }
    for (const auto& tab : candidate.tabs()) {
        const auto options = descriptors.value(tab.activePane);
        for (const auto pane : candidate.panes(tab.id)) {
            const auto other = descriptors.value(pane);
            if (other.topBarSharing != options.topBarSharing || other.bottomBarSharing != options.bottomBarSharing)
                return {false, QCoreApplication::translate("WindowSystem", "Inconsistent pane bar sharing settings within one tab")};
        }
    }
    // The presentation creates content from the descriptors.
    QHash<PaneId, TabOptions> restoredPanes;
    for (const auto& tab : candidate.tabs()) for (const auto id : candidate.panes(tab.id)) {
        if (!descriptors.contains(id)) return {false, QCoreApplication::translate("WindowSystem", "Missing content restoration descriptor")};
        restoredPanes.insert(id, descriptors.value(id));
    }
    QVector<TabId> affected;
    QVector<PaneId> closing;
    for (const auto& tab : d->model.tabs()) {
        const auto start = closing.size();
        for (const auto pane : d->model.panes(tab.id)) {
            const auto saved = restoredPanes.constFind(pane);
            if (saved == restoredPanes.cend() || !d->matchesDescriptor(pane, *saved)) closing.append(pane);
        }
        if (closing.size() != start) affected.append(tab.id);
    }
    if (!closing.isEmpty()) {
        const auto unchanged = closeContextUnchanged();
        if (!approveClose(affected, [this, snapshot, unchanged] {
                if (unchanged()) restoreLayout(snapshot);
            }, closing) || !unchanged()) return {};
    }
    WindowPresenter* const presenter = d->presenter;
    if (presenter) {
        const bool prepared = presenter->prepareRestoredContent(restoredPanes);
        if (!self) return {false, QCoreApplication::translate("WindowSystem", "The window manager was destroyed while preparing content restoration")};
        if (!prepared || d->presenter != presenter) return {false, QCoreApplication::translate("WindowSystem", "Content restoration failed")};
    }
    const bool previouslyBlocked = blockSignals(true);
    auto unblock = qScopeGuard([self, previouslyBlocked] { if (self) self->blockSignals(previouslyBlocked); });
    d->drag->releaseForMutation();
    d->descriptors = descriptors; d->model = std::move(candidate);
    d->options.clear(); d->viewStates.clear(); d->behavior = restoredBehavior;
    d->inputMethods.reset();
    d->inputMethods.setScope(restoredBehavior.inputMethodScope);
    d->appearance = std::move(restoredAppearance);
    d->toolbarProfiles = std::move(restoredProfiles);
    d->visibilityProfiles = std::move(restoredVisibilityProfiles);
    d->windowVisibility = std::move(restoredWindowVisibility); d->visibilityKinds.clear();
    const auto available = availableScreenGeometries();
    for (const auto& entry : snapshot.value("windows").toArray()) {
        const auto object = entry.toObject(); const WindowId id(object.value("id").toString());
        if (!d->model.window(id)) continue;
        WindowOptions options;
        options.title = object.value("title").toString(options.title);
        options.size = normalizeWindowPlacement(savedWindowGeometry(object), available, {480, 320}).size();
        options.tabBarsVisible = object.value("tabBarsVisible").toBool(true);
        options.sideBarsVisible = object.value("sideBarsVisible").toBool(true);
        options.toolbarsVisible = object.value("toolbarsVisible").toBool(true);
        options.statusBarVisible = object.value("statusBarVisible").toBool(true);
        options.inheritVisibilityProfile = false;
        for (const auto& item : object.value("hiddenStatusItems").toArray()) options.hiddenStatusItems.append(item.toString());
        d->options.insert(id, options);
        const auto kind = d->model.window(id)->kind;
        const auto bars = preferredBarVisibility(id);
        d->windowVisibility[id].insert(kind, bars); d->visibilityKinds.insert(id, kind);
    }
    if (presenter) {
        ++d->restoredContent;
        presenter->commitRestoredContent();
        if (!self) return {false, QCoreApplication::translate("WindowSystem", "The window manager was destroyed during restoration")};
    }
    d->toolbarLayouts.clear();
    for (auto it = restoredCurrentStrips.cbegin(); it != restoredCurrentStrips.cend(); ++it) {
        auto& layouts = d->toolbarLayouts[it.key()];
        if (!it.value().isEmpty()) layouts.insert(d->model.window(it.key())->kind, it.value());
        const auto inactive = restoredInactiveStrips.value(it.key());
        for (const auto kind : {WindowKind::Workbench, WindowKind::Floating})
            if (inactive.contains(toolbarKindKey(kind))) layouts.insert(kind, inactive.value(toolbarKindKey(kind)).toObject());
    }
    refresh();
    if (!self) return {false, QCoreApplication::translate("WindowSystem", "The window manager was destroyed during restoration")};
    for (const auto& entry : snapshot.value("windows").toArray()) {
        const auto object = entry.toObject(); const WindowId id(object.value("id").toString());
        // Without a saved position the presentation places it as a new one.
        if (d->presenter && d->model.window(id) && object.contains("x"))
            d->presenter->restorePlacement(id, normalizeWindowPlacement(savedWindowGeometry(object), available, {480, 320}),
                                           object.value("maximized").toBool());
    }
    // Normal/maximized placement and bar preferences survive restart;
    // fullscreen and Zen are confined to the current running window.
    applyWindowViewStates();
    if (!self) return {false, QCoreApplication::translate("WindowSystem", "The window manager was destroyed during restoration")};
    blockSignals(previouslyBlocked); unblock.dismiss();
    emit layoutChanged();
    return {true, {}};
}
} // namespace window_system
