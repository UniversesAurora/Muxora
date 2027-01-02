// SPDX-License-Identifier: MIT
#include "api_catalog.hpp"
#include "script_host_p.hpp"
#include <QVector>
#include <iterator>
#include <string_view>

namespace window_system_lua {
namespace {
constexpr LuaApiParameter callParams[] = {
    {"method", "string", false, "Registered component or host service method name."},
    {"...", "any", true, "Arguments forwarded to the service handler."},
};

constexpr LuaApiParameter commandsExecuteParams[] = {
    {"command_id", "string", false, "Command identifier to execute."},
    {"args", "table", true, "Command argument map."},
    {"context", "table", true, "Explicit target context with window, group, tab and pane IDs."},
};
constexpr LuaApiParameter commandsRegisterParams[] = {
    {"spec", "table", false, "Command descriptor with user.* id, title and optional menu or context_menus."},
    {"fn", "fun(context: table)", false, "Callback invoked when the command runs."},
};
constexpr LuaApiParameter commandsRemoveParams[] = {
    {"command_id", "string", false, "Registered user.* command identifier."},
};

constexpr LuaApiParameter keymapSetParams[] = {
    {"keys", "string|string[]", false, "Key sequence or list of key sequences (up to four chords each)."},
    {"target", "string|fun(context: table)", false, "Target command ID or callback function."},
    {"options", "table", true, "Binding options: replace, when, args, and id or title for function targets."},
};
constexpr LuaApiParameter keymapRemoveParams[] = {
    {"key", "string", false, "Shortcut key sequence to remove."},
    {"command_id", "string", false, "Command identifier owning the binding."},
};

constexpr LuaApiParameter windowsNewParams[] = {
    {"options", "table", true, "Optional title, width, height, kind ('workbench' or 'floating') and owner window ID."},
};
constexpr LuaApiParameter optionalWindowParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
};
constexpr LuaApiParameter requiredWindowParams[] = {
    {"window_id", "string", false, "Window ID to activate."},
};
constexpr LuaApiParameter windowsDemoteParams[] = {
    {"window_id", "string", true, "Workbench window ID to demote, or nil for the source window."},
    {"owner_id", "string", false, "Target workbench window ID whose family adopts the window."},
};
constexpr LuaApiParameter windowsSetOwnerParams[] = {
    {"window_id", "string", false, "Floating window ID to reassign."},
    {"owner_id", "string", false, "Target workbench window ID."},
};
constexpr LuaApiParameter windowsSetVisibilityParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"visibility", "table", false, "Boolean visibility flags for tabs, sidebar, toolbars and status."},
};
constexpr LuaApiParameter windowsSetModeParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"mode", "string", false, "Fullscreen display scope: 'normal', 'window', 'group' or 'pane'."},
};
constexpr LuaApiParameter windowsSetZenParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"enabled", "boolean", false, "Whether Zen mode is active."},
};
constexpr LuaApiParameter windowsResizeParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"width", "integer", false, "Content width in logical pixels (200..65536)."},
    {"height", "integer", false, "Content height in logical pixels (100..65536)."},
};
constexpr LuaApiParameter windowsMoveParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"x", "integer", false, "Frame X screen coordinate (-65536..65536)."},
    {"y", "integer", false, "Frame Y screen coordinate (-65536..65536)."},
};
constexpr LuaApiParameter windowsSetTitleParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"title", "string", false, "Window base title text."},
};
constexpr LuaApiParameter windowsSetStateParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"state", "string", false, "Window state: 'normal', 'maximized' or 'minimized'."},
};

constexpr LuaApiParameter optionalGroupParams[] = {
    {"group_id", "string", true, "Tab group ID, or nil for the current group."},
};
constexpr LuaApiParameter tabsNewParams[] = {
    {"options", "table", true, "Optional window, group, title and creation command ID."},
};
constexpr LuaApiParameter optionalTabParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
};
constexpr LuaApiParameter requiredTabParams[] = {
    {"tab_id", "string", false, "Tab ID to activate."},
};
constexpr LuaApiParameter tabsRenameParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"title", "string", false, "Custom tab title, or empty string to use the content title."},
};
constexpr LuaApiParameter tabsColorParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"color_id", "string", true, "Color preset ID, or empty/nil to clear."},
};
constexpr LuaApiParameter tabsStickyParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"sticky", "boolean", true, "Whether the tab is sticky (defaults to true)."},
};
constexpr LuaApiParameter tabsMoveParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"group_id", "string", false, "Destination tab group ID."},
    {"placement", "string", true, "Placement relative to group: 'center' (default), 'left', 'right', 'top' or 'bottom'."},
    {"index", "integer", true, "Zero-based insertion index, or -1 to append."},
};
constexpr LuaApiParameter tabsMoveToWindowParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"window_id", "string", false, "Destination window ID."},
    {"placement", "string", true, "Placement in destination window (defaults to 'center')."},
};
constexpr LuaApiParameter tabsReorderParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"forward", "boolean", true, "True to shift one slot forward (default), false for backward."},
};
constexpr LuaApiParameter tabsDetachParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"kind", "string", true, "Detached window kind: 'floating' (default) or 'workbench'."},
};
constexpr LuaApiParameter tabsSortParams[] = {
    {"group_id", "string", true, "Tab group ID, or nil for the current group."},
    {"order", "string", false, "Sort order: alphabetical, opened or visited (ascending or descending)."},
};
constexpr LuaApiParameter tabsSetBarSharingParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"side", "string", false, "Bar position: 'top' or 'bottom'."},
    {"shared", "boolean", true, "True for one shared tab bar (default), false for per-pane bars."},
};
constexpr LuaApiParameter tabsSetBarParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"side", "string", false, "Bar position: 'top' or 'bottom'."},
    {"bar", "string|table", true, "Bar text or { text, tooltip } table; omit or nil to remove."},
};
constexpr LuaApiParameter tabsSetAppearanceParams[] = {
    {"appearance", "table", false, "Tab appearance fields and optional color presets to apply."},
};
constexpr LuaApiParameter tabsIntoTabParams[] = {
    {"tab_id", "string", true, "Source tab ID, or nil for the current tab."},
    {"target_tab_id", "string", false, "Destination tab ID."},
    {"target_pane_id", "string", true, "Destination pane ID, or nil for the destination tab's active pane."},
    {"direction", "string", true, "Split direction: 'left', 'right' (default), 'top' or 'bottom'."},
};
constexpr LuaApiParameter tabsToGroupParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"direction", "string", true, "Split direction when other tabs remain: 'left', 'right' (default), 'top' or 'bottom'."},
};

constexpr LuaApiParameter groupsRenameParams[] = {
    {"group_id", "string", true, "Tab group ID, or nil for the current group."},
    {"name", "string", false, "Group display name, or empty string to clear."},
};
constexpr LuaApiParameter groupsMoveParams[] = {
    {"group_id", "string", true, "Source group ID, or nil for the current group."},
    {"target_group_id", "string", false, "Reference group ID."},
    {"direction", "string", false, "Split direction relative to target group: 'left', 'right', 'top' or 'bottom'."},
};
constexpr LuaApiParameter groupsMergeParams[] = {
    {"group_id", "string", true, "Source group ID, or nil for the current group."},
    {"target_group_id", "string", false, "Destination group ID."},
    {"index", "integer", true, "Zero-based insertion index, or -1 to append."},
};
constexpr LuaApiParameter groupsSwapParams[] = {
    {"group_id", "string", true, "First group ID, or nil for the current group."},
    {"other_group_id", "string", false, "Second group ID."},
};
constexpr LuaApiParameter groupsDetachParams[] = {
    {"group_id", "string", true, "Tab group ID, or nil for the current group."},
    {"kind", "string", true, "Detached window kind: 'floating' (default) or 'workbench'."},
};
constexpr LuaApiParameter groupsToWindowParams[] = {
    {"group_id", "string", true, "Tab group ID, or nil for the current group."},
    {"window_id", "string", false, "Destination window ID."},
    {"direction", "string", true, "Split direction in destination window (defaults to 'right')."},
};
constexpr LuaApiParameter groupsToEdgeParams[] = {
    {"group_id", "string", true, "Tab group ID, or nil for the current group."},
    {"window_id", "string", true, "Destination window ID, or nil for the source window."},
    {"edge", "string", false, "Sidebar edge: 'left', 'right', 'top' or 'bottom'."},
    {"pinned", "boolean", true, "True for a pinned panel, false (default) for a put-away panel."},
};
constexpr LuaApiParameter groupsIntoTabParams[] = {
    {"group_id", "string", true, "Visible source group ID, or nil for the current group."},
    {"target_tab_id", "string", false, "Destination tab ID outside the source group."},
    {"target_pane_id", "string", true, "Destination pane ID, or nil for the destination tab's active pane."},
    {"direction", "string", true, "Split direction: 'left', 'right' (default), 'top' or 'bottom'."},
};
constexpr LuaApiParameter groupsToTabParams[] = {
    {"group_id", "string", true, "Visible group ID, or nil for the current group."},
    {"direction", "string", true, "Split direction used to combine panes (defaults to 'right')."},
};

constexpr LuaApiParameter foldersNewParams[] = {
    {"tabs", "string|string[]", true, "Tab ID or list of tab IDs, or nil for the current tab."},
    {"options", "table", true, "Optional folder name and color preset ID."},
};
constexpr LuaApiParameter foldersAddTabParams[] = {
    {"folder_id", "string", false, "Destination tab folder ID."},
    {"tab_id", "string", true, "Tab ID to add, or nil for the current tab."},
};
constexpr LuaApiParameter requiredFolderParams[] = {
    {"folder_id", "string", false, "Tab folder ID."},
};
constexpr LuaApiParameter foldersRenameParams[] = {
    {"folder_id", "string", false, "Tab folder ID."},
    {"name", "string", false, "Folder name, or empty string to clear."},
};
constexpr LuaApiParameter foldersColorParams[] = {
    {"folder_id", "string", false, "Tab folder ID."},
    {"color_id", "string", true, "Color preset ID, or empty/nil for automatic coloring."},
};
constexpr LuaApiParameter foldersIconParams[] = {
    {"folder_id", "string", false, "Tab folder ID."},
    {"icon", "string", true, "Icon name as the command tabFolder.setIcon offers it, or empty/nil for the dot."},
};
constexpr LuaApiParameter foldersCollapseParams[] = {
    {"folder_id", "string", false, "Tab folder ID."},
    {"collapsed", "boolean", true, "Whether the folder is collapsed (defaults to true)."},
};
constexpr LuaApiParameter foldersMoveParams[] = {
    {"folder_id", "string", false, "Tab folder ID."},
    {"steps", "integer", true, "Signed number of strip items to move past (defaults to 1)."},
};
constexpr LuaApiParameter foldersToGroupParams[] = {
    {"folder_id", "string", false, "Tab folder ID."},
    {"group_id", "string", false, "Destination tab group ID."},
    {"index", "integer", true, "Zero-based insertion index, or -1 to append."},
};
constexpr LuaApiParameter foldersToWindowParams[] = {
    {"folder_id", "string", false, "Tab folder ID."},
    {"window_id", "string", false, "Destination window ID."},
};
constexpr LuaApiParameter foldersDetachParams[] = {
    {"folder_id", "string", false, "Tab folder ID."},
    {"kind", "string", true, "Detached window kind: 'floating' (default) or 'workbench'."},
};
constexpr LuaApiParameter foldersMergeParams[] = {
    {"source_folder_id", "string", false, "Source tab folder ID."},
    {"target_folder_id", "string", false, "Destination tab folder ID."},
};
constexpr LuaApiParameter foldersToNewGroupParams[] = {
    {"folder_id", "string", false, "Tab folder ID."},
    {"direction", "string", true, "Split direction for the new group (defaults to 'right')."},
};
constexpr LuaApiParameter foldersFromGroupParams[] = {
    {"group_id", "string", true, "Source group ID, or nil for the current group."},
    {"target_group_id", "string", false, "Destination group ID."},
};

constexpr LuaApiParameter panesSplitParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"pane_id", "string", true, "Pane ID to split, or nil for the tab's active pane."},
    {"direction", "string", true, "Split direction: 'left', 'right' (default), 'top' or 'bottom'."},
};
constexpr LuaApiParameter paneTargetParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"pane_id", "string", true, "Pane ID, or nil for the tab's active pane."},
};
constexpr LuaApiParameter panesMoveParams[] = {
    {"tab_id", "string", true, "Source tab ID, or nil for the current tab."},
    {"pane_id", "string", true, "Source pane ID, or nil for the source tab's active pane."},
    {"target_tab_id", "string", false, "Destination tab ID."},
    {"target_pane_id", "string", true, "Destination pane ID, or nil for the destination tab's active pane."},
    {"direction", "string", true, "Split direction: 'left', 'right' (default), 'top' or 'bottom'."},
};
constexpr LuaApiParameter panesSwapParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"pane_id", "string", true, "First pane ID, or nil for the tab's active pane."},
    {"other_pane_id", "string", false, "Second pane ID in the same tab."},
};
constexpr LuaApiParameter panesDetachParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"pane_id", "string", true, "Pane ID, or nil for the tab's active pane."},
    {"kind", "string", true, "Detached window kind: 'floating' (default) or 'workbench'."},
};
constexpr LuaApiParameter panesSetBarParams[] = {
    {"pane_id", "string", true, "Pane ID, or nil for the current pane."},
    {"side", "string", false, "Bar position: 'top' or 'bottom'."},
    {"bar", "string|table", true, "Bar text or { text, tooltip } table; omit or nil to remove."},
};
constexpr LuaApiParameter optionalPaneParams[] = {
    {"pane_id", "string", true, "Pane ID, or nil for the current pane."},
};

constexpr LuaApiParameter sidebarMoveParams[] = {
    {"tab_id", "string", true, "Tab ID, or nil for the current tab."},
    {"edge", "string", false, "Sidebar edge: 'left', 'right', 'top' or 'bottom'."},
    {"pinned", "boolean", true, "True for a pinned panel, false (default) for a put-away panel."},
};
constexpr LuaApiParameter sidebarPinParams[] = {
    {"tab_id", "string", true, "Sidebar tab ID, or nil for the current tab."},
    {"pinned", "boolean", true, "True to pin (default), false to return to auto-hide."},
};
constexpr LuaApiParameter sidebarPinAllParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"edge", "string", false, "Sidebar edge: 'left', 'right', 'top' or 'bottom'."},
    {"pinned", "boolean", true, "True to pin all tabs on the edge (default), false to unpin."},
};
constexpr LuaApiParameter sidebarSetSizeParams[] = {
    {"tab_id", "string", true, "Sidebar tab ID, or nil for the current tab."},
    {"edge", "string", false, "Sidebar edge: 'left', 'right', 'top' or 'bottom'."},
    {"size", "table", false, "Size policy table with optional width and height in pixels."},
};
constexpr LuaApiParameter sidebarEdgeParams[] = {
    {"tab_id", "string", true, "Sidebar tab ID, or nil for the current tab."},
    {"edge", "string", false, "Sidebar edge: 'left', 'right', 'top' or 'bottom'."},
};

constexpr LuaApiParameter toolbarsRegisterParams[] = {
    {"spec", "table", false, "Toolbar descriptor with user.* id, commands, and optional title, area and row."},
};
constexpr LuaApiParameter toolbarsRemoveParams[] = {
    {"toolbar_id", "string", false, "Registered user.* toolbar identifier."},
};
constexpr LuaApiParameter windowToolbarParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"toolbar_id", "string", false, "Toolbar identifier."},
};
constexpr LuaApiParameter toolbarsMoveParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"toolbar_id", "string", false, "Toolbar identifier."},
    {"area", "string", false, "Toolbar area: 'top' or 'bottom'."},
    {"row", "integer", true, "Zero-based toolbar row (defaults to 0)."},
    {"index", "integer", true, "Zero-based index in the row, or -1 to append."},
};
constexpr LuaApiParameter toolbarsVisibleParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"toolbar_id", "string", false, "Toolbar identifier."},
    {"visible", "boolean", false, "Whether the toolbar is visible."},
};
constexpr LuaApiParameter toolbarsWidthParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"toolbar_id", "string", false, "Toolbar identifier."},
    {"width", "integer", false, "Toolbar width in logical pixels (1..65536)."},
};
constexpr LuaApiParameter toolbarsItemVisibleParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"toolbar_id", "string", false, "Toolbar identifier."},
    {"item_id", "string", false, "Command identifier inside the toolbar."},
    {"visible", "boolean", false, "Whether the toolbar item is visible."},
};
constexpr LuaApiParameter toolbarsLockedParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"locked", "boolean", false, "Whether toolbars are locked against dragging."},
};

constexpr LuaApiParameter statusSetParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"text", "string", false, "Status bar message text."},
};
constexpr LuaApiParameter statusRegisterParams[] = {
    {"spec", "table", false, "Status item descriptor with user.* id and optional text and tooltip."},
};
constexpr LuaApiParameter statusRemoveParams[] = {
    {"item_id", "string", false, "Registered user.* status item identifier."},
};
constexpr LuaApiParameter statusUpdateParams[] = {
    {"item_id", "string", false, "Registered user.* status item identifier."},
    {"text", "string", false, "Updated status item text."},
    {"tooltip", "string", true, "Optional updated tooltip text."},
};
constexpr LuaApiParameter statusVisibleParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"item_id", "string", false, "Status item identifier."},
    {"visible", "boolean", false, "Whether the status item is visible."},
};

constexpr LuaApiParameter layoutRestoreParams[] = {
    {"snapshot", "table", false, "Layout snapshot table returned by layout.snapshot()."},
};
constexpr LuaApiParameter settingsGetParams[] = {
    {"id", "string", true, "Setting identifier, or nil to return a table of all settings."},
};
constexpr LuaApiParameter settingsUpdateParams[] = {
    {"values", "table", false, "Map of setting identifiers to values to validate and apply atomically."},
};
constexpr LuaApiParameter settingsRegisterParams[] = {
    {"spec", "table", false, "Setting descriptor with user.* or <script>.* id, type, default, and optional title, description, enum, minimum and maximum."},
};
constexpr LuaApiParameter themeUpdateParams[] = {
    {"values", "table", false, "Theme name, color tokens or metrics subtable to update."},
};

constexpr LuaApiParameter uiPanelParams[] = {
    {"window_id", "string", true, "Window ID, or nil for the source window."},
    {"options", "table", true, "Panel options: modal and dismiss_on_outside booleans."},
};
constexpr LuaApiParameter uiNotifyParams[] = {
    {"notification", "string|table", false, "Notification body text or { text, title } descriptor."},
};

constexpr LuaApiParameter appLaunchParams[] = {
    {"program", "string|table", false, "Executable path or { program, args, cwd } launch descriptor."},
    {"args", "string[]", true, "Command-line arguments when program is passed as a string."},
};
constexpr LuaApiParameter appPlaySoundParams[] = {
    {"sound", "string", true, "Sound identifier 'beep' (default) or path to a local WAV file."},
};

constexpr LuaApiParameter eventsOnParams[] = {
    {"name", "string", false, "Host or user.* event name to subscribe to."},
    {"fn", "fun(context: table, event: table)", false, "Callback receiving context and { name, data } event."},
};
constexpr LuaApiParameter eventsOffParams[] = {
    {"subscription_id", "string", false, "Subscription ID returned by events.on()."},
};
constexpr LuaApiParameter eventsEmitParams[] = {
    {"name", "string", false, "Custom event name starting with 'user.'."},
    {"data", "any", true, "JSON-compatible event payload."},
};

constexpr LuaApiParameter timersAfterParams[] = {
    {"delay_ms", "integer", false, "Delay in milliseconds (minimum 10)."},
    {"fn", "fun(context: table, event: table)", false, "Callback invoked once when the timer fires."},
};
constexpr LuaApiParameter timersEveryParams[] = {
    {"interval_ms", "integer", false, "Repeat interval in milliseconds (minimum 10)."},
    {"fn", "fun(context: table, event: table)", false, "Callback invoked on each interval."},
};
constexpr LuaApiParameter timersCancelParams[] = {
    {"timer_id", "string", false, "Timer ID returned by timers.after() or timers.every()."},
};

constexpr LuaApiParameter appRunParams[] = {
    {"program", "string|table", false, "Executable path or { program, args, cwd, timeout_ms } run descriptor."},
    {"args", "string[]", true, "Command-line arguments when program is passed as a string."},
};

constexpr LuaApiParameter storageGetParams[] = {
    {"key", "string", false, "Storage key to look up."},
    {"default", "any", true, "Fallback value returned when key is absent."},
};
constexpr LuaApiParameter storageSetParams[] = {
    {"key", "string", false, "Storage key to write."},
    {"value", "any", false, "JSON-compatible value to store."},
};
constexpr LuaApiParameter storageRemoveParams[] = {
    {"key", "string", false, "Storage key to remove."},
};

constexpr LuaApiParameter clipboardSetTextParams[] = {
    {"text", "string", false, "Plain text to place on the system clipboard."},
};

constexpr LuaApiParameter filesWatchParams[] = {
    {"path", "string", false, "File or directory path to watch for settled changes."},
    {"fn", "fun(context: table, event: table)", false, "Callback receiving context and { id, path, exists } event."},
};
constexpr LuaApiParameter filesUnwatchParams[] = {
    {"watch_id", "string", false, "Watch ID returned by files.watch()."},
};

constexpr LuaApiParameter httpRequestParams[] = {
    {"request", "string|table", false, "HTTP/HTTPS URL or { url, method, headers, body, timeout_ms } descriptor."},
};

constexpr LuaApiParameter terminalPaneParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
};
constexpr LuaApiParameter terminalTextParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"range", "table", true, "Optional { from, to } inclusive 0-based line range (negative for scrollback; up to 10000 lines)."},
};
constexpr LuaApiParameter terminalCellParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"row", "integer", false, "Zero-based row index (negative for scrollback history)."},
    {"col", "integer", false, "Zero-based column index."},
};
constexpr LuaApiParameter terminalRegionParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"spec", "table", false, "Rectangular range { row, col, rows, cols } (up to 10000 rows)."},
};
constexpr LuaApiParameter terminalFindParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"pattern", "string", false, "Search text or regular expression."},
    {"options", "table", true, "Optional { regex, case, from } search flags and start row."},
};
constexpr LuaApiParameter terminalSendParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"text", "string", false, "Text sent directly to the terminal program."},
};
constexpr LuaApiParameter terminalSendKeysParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"keys", "string|string[]", false, "Key sequence or list of key sequences encoded through the terminal's active key modes."},
};
constexpr LuaApiParameter terminalPasteParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"text", "string", false, "Text pasted into the terminal using bracketed paste when enabled."},
};
constexpr LuaApiParameter terminalScrollParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"lines", "integer", false, "Signed line delta to scroll the viewport (negative scrolls up into history)."},
};
constexpr LuaApiParameter terminalOnOutputParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"fn", "fun(event: table, context: table)", false, "Callback receiving { pane, lines, text, dropped_batches }."},
    {"options", "table", true, "Optional { pattern } regular expression matched on the session thread."},
};
constexpr LuaApiParameter terminalCallbackParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"fn", "fun(event: table, context: table)", false, "Callback invoked when the terminal event occurs."},
};
constexpr LuaApiParameter terminalOffParams[] = {
    {"subscription_id", "string", false, "Subscription or completion provider ID returned by terminal.on_*() or terminal.add_completion_provider()."},
};
constexpr LuaApiParameter terminalExpectParams[] = {
    {"pane", "string", true, "Terminal pane ID, or nil for the current pane."},
    {"pattern", "string", false, "Regular expression to wait for in terminal output."},
    {"timeout_ms", "integer", true, "Timeout in milliseconds (1..30000, default 10000)."},
};
constexpr LuaApiParameter terminalAddCompletionProviderParams[] = {
    {"spec", "table", false, "Completion provider descriptor { complete, commands?, pattern?, timeout_ms? }. In complete(req, ctx), req.cursor and candidate.replace_start are 0-based UTF-8 byte offsets matching #req.line."},
};

constexpr LuaApiParameter sessionsReferenceParams[] = {
    {"reference", "string", false, "Session or OpenSSH host reference from sessions.list()."},
};
constexpr LuaApiParameter sessionsNewParams[] = {
    {"session", "table", false, "Session fields matching session_save (name, kind, host, port, user, folder, options, settings and others)."},
};
constexpr LuaApiParameter sessionsUpdateParams[] = {
    {"reference", "string", false, "Session or OpenSSH host reference to update."},
    {"fields", "table", false, "Fields to change; omitted fields stay as they are."},
};
constexpr LuaApiParameter sessionsConnectParams[] = {
    {"reference", "string", false, "Session or OpenSSH host reference, saved name, alias, or server/device address."},
    {"options", "table", true, "Optional { place, window, group, tab, pane, directory, timeout_ms } placement and wait options."},
};
constexpr LuaApiParameter sessionsPaneParams[] = {
    {"pane", "string", true, "Remote session pane ID, or nil for the current pane."},
};
constexpr LuaApiParameter sessionsReconnectParams[] = {
    {"pane", "string", true, "Remote session pane ID, or nil for the current pane."},
    {"options", "table", true, "Optional { timeout_ms } wait options."},
};

constexpr LuaApiParameter localTerminalsOpenParams[] = {
    {"profile", "string", true, "Local terminal profile ID or name, or nil for the default profile."},
    {"options", "table", true, "Optional { place, window, group, tab, pane, directory, timeout_ms } placement and wait options."},
};

constexpr LuaApiParameter sftpListParams[] = {
    {"place", "string", true, "'local', a server reference (host alias, 'host::alias', 'session:id' or 'user@host'), or a files/terminal pane ID; nil uses the active files/terminal pane, else 'local'."},
    {"path", "string", true, "Folder path on place; nil or empty uses the pane's current folder, else home."},
    {"options", "table", true, "Optional { mask?, from?, limit? } filter mask and 0-based slice options."},
};
constexpr LuaApiParameter sftpPathParams[] = {
    {"place", "string", true, "Target place or pane ID, or nil for the active files/terminal pane (else 'local')."},
    {"path", "string", false, "Target file or folder path on place."},
};
constexpr LuaApiParameter sftpRenameParams[] = {
    {"place", "string", true, "Target place or pane ID, or nil for the active files/terminal pane (else 'local')."},
    {"path", "string", false, "Existing file or folder path on place."},
    {"to", "string", false, "New name, new path, or existing destination folder on place."},
};
constexpr LuaApiParameter sftpUploadParams[] = {
    {"place", "string", true, "Destination server or place (or pane ID), or nil for the active files/terminal pane (else 'local')."},
    {"from", "string|string[]", false, "Local file or folder path, or list of local paths, to upload."},
    {"to", "string", true, "Destination folder or file path on place; nil or empty uses the pane's current folder, else home."},
    {"options", "table", true, "Optional { when_exists?, mask?, wait? } transfer options (wait defaults to true)."},
};
constexpr LuaApiParameter sftpDownloadParams[] = {
    {"place", "string", true, "Source server or place (or pane ID), or nil for the active files/terminal pane (else 'local')."},
    {"from", "string|string[]", false, "File or folder path on place, or list of paths, to download."},
    {"to", "string", true, "Local destination folder or file path; nil or empty uses the local home folder."},
    {"options", "table", true, "Optional { when_exists?, mask?, wait? } transfer options (wait defaults to true)."},
};

constexpr LuaApiFunction catalog[] = {
    {"", "context", {}, "table",
     "Return the active window, group, tab, pane IDs and arguments for the source window.",
     "context", false},
    {"", "call", callParams, "any",
     "Invoke a host or component service method by name.",
     "", false},

    {"runtime", "stats", {}, "table",
     "Return Lua memory usage, pending jobs, retained callbacks and registered resource counts.",
     "runtime.stats", true},

    {"clock", "now", {}, "table",
     "Return the current local and UTC timestamps and calendar fields.",
     "clock.now", true},

    {"commands", "list", {}, "table[]",
     "List all registered commands with their titles, menus and shortcut bindings.",
     "commands.list", true},
    {"commands", "execute", commandsExecuteParams, "boolean",
     "Execute a command in the current or specified target context.",
     "commands.execute", true},
    {"commands", "register", commandsRegisterParams, "string|boolean",
     "Register a user.* command and return its command ID, or false if rejected.",
     "commands.register", false},
    {"commands", "remove", commandsRemoveParams, "boolean",
     "Unregister a script-owned command and release its callback.",
     "commands.remove", true},

    {"keymap", "set", keymapSetParams, "boolean",
     "Bind one or more shortcut sequences to a command or callback.",
     "keymap.set", false},
    {"keymap", "remove", keymapRemoveParams, "boolean",
     "Remove a shortcut sequence from a command.",
     "keymap.remove", true},

    {"windows", "list", {}, "table[]",
     "List all open windows in window order.",
     "windows.list", true},
    {"windows", "new", windowsNewParams, "string",
     "Create and show a window and return its ID.",
     "windows.new", true},
    {"windows", "close", optionalWindowParams, "boolean",
     "Request closing a window through the host close guard.",
     "windows.close", true},
    {"windows", "activate", requiredWindowParams, "boolean",
     "Bring a window to the front and activate it.",
     "windows.activate", true},
    {"windows", "promote", optionalWindowParams, "boolean",
     "Promote a floating window to a full workbench window.",
     "windows.promote", true},
    {"windows", "demote", windowsDemoteParams, "boolean",
     "Demote a workbench window into a floating window owned by another workbench.",
     "windows.demote", true},
    {"windows", "set_owner", windowsSetOwnerParams, "boolean",
     "Reassign a floating window to another workbench window family.",
     "windows.set_owner", true},
    {"windows", "set_visibility", windowsSetVisibilityParams, "boolean",
     "Set bar visibility flags on a window.",
     "windows.set_visibility", true},
    {"windows", "visibility", optionalWindowParams, "table",
     "Return preferred and effective bar visibility flags for a window.",
     "windows.visibility", true},
    {"windows", "set_mode", windowsSetModeParams, "boolean",
     "Set the fullscreen display scope of a window.",
     "windows.set_mode", true},
    {"windows", "mode", optionalWindowParams, "string",
     "Return the fullscreen display scope of a window.",
     "windows.mode", true},
    {"windows", "set_zen", windowsSetZenParams, "boolean",
     "Enable or disable Zen mode on a window.",
     "windows.set_zen", true},
    {"windows", "zen", optionalWindowParams, "boolean",
     "Return whether Zen mode is active on a window.",
     "windows.zen", true},
    {"windows", "resize", windowsResizeParams, "boolean",
     "Resize a window's content area.",
     "windows.resize", true},
    {"windows", "move", windowsMoveParams, "boolean",
     "Move a window frame to screen coordinates.",
     "windows.move", true},
    {"windows", "set_title", windowsSetTitleParams, "boolean",
     "Set a window's base title.",
     "windows.set_title", true},
    {"windows", "state", optionalWindowParams, "table|nil",
     "Return minimized, maximized and fullscreen mode state for a window, or nil if missing.",
     "windows.state", true},
    {"windows", "set_state", windowsSetStateParams, "boolean",
     "Restore, maximize or minimize a window.",
     "windows.set_state", true},

    {"tabs", "list", optionalGroupParams, "table[]",
     "List all tabs in a tab group.",
     "tabs.list", true},
    {"tabs", "new", tabsNewParams, "string",
     "Open a new tab and return its ID, or an empty string if refused.",
     "tabs.new", true},
    {"tabs", "close", optionalTabParams, "boolean",
     "Close a tab after consulting the close guard.",
     "tabs.close", true},
    {"tabs", "activate", requiredTabParams, "boolean",
     "Activate and reveal a tab.",
     "tabs.activate", true},
    {"tabs", "rename", tabsRenameParams, "boolean",
     "Set or clear a tab's custom title.",
     "tabs.rename", true},
    {"tabs", "color", tabsColorParams, "boolean",
     "Set or clear a tab's color preset.",
     "tabs.color", true},
    {"tabs", "sticky", tabsStickyParams, "boolean",
     "Pin or unpin a sticky tab at the start of its tab strip.",
     "tabs.sticky", true},
    {"tabs", "move", tabsMoveParams, "boolean",
     "Move a tab into an existing group or a split beside it.",
     "tabs.move", true},
    {"tabs", "move_to_window", tabsMoveToWindowParams, "boolean",
     "Move a tab to another window.",
     "tabs.move_to_window", true},
    {"tabs", "reorder", tabsReorderParams, "boolean",
     "Shift a tab one position within its tab strip.",
     "tabs.reorder", true},
    {"tabs", "detach", tabsDetachParams, "string",
     "Detach a tab into a new window and return the new window ID.",
     "tabs.detach", true},
    {"tabs", "sort", tabsSortParams, "boolean",
     "Sort tabs within a tab group.",
     "tabs.sort", true},
    {"tabs", "set_bar_sharing", tabsSetBarSharingParams, "boolean",
     "Configure whether a tab's top or bottom bar is shared across panes.",
     "tabs.set_bar_sharing", true},
    {"tabs", "set_bar", tabsSetBarParams, "boolean",
     "Set or remove a plain-text bar above or below a tab.",
     "tabs.set_bar", true},
    {"tabs", "appearance", {}, "table",
     "Return the current tab strip appearance settings and color presets.",
     "tabs.appearance", true},
    {"tabs", "set_appearance", tabsSetAppearanceParams, "boolean",
     "Update tab strip appearance settings and color presets.",
     "tabs.set_appearance", true},
    {"tabs", "into_tab", tabsIntoTabParams, "boolean",
     "Merge a tab's pane tree into another tab beside a target pane.",
     "tabs.into_tab", true},
    {"tabs", "to_group", tabsToGroupParams, "string",
     "Expand each pane of a tab into its own single-pane tab and return the target group ID.",
     "tabs.to_group", true},

    {"groups", "list", optionalWindowParams, "table[]",
     "List all tab groups in a window.",
     "groups.list", true},
    {"groups", "rename", groupsRenameParams, "boolean",
     "Set or clear a tab group's display name.",
     "groups.rename", true},
    {"groups", "close", optionalGroupParams, "boolean",
     "Close all tabs in a tab group after consulting the close guard.",
     "groups.close", true},
    {"groups", "move", groupsMoveParams, "boolean",
     "Move a tab group beside another group.",
     "groups.move", true},
    {"groups", "merge", groupsMergeParams, "boolean",
     "Merge all tabs of a group into another group.",
     "groups.merge", true},
    {"groups", "swap", groupsSwapParams, "boolean",
     "Swap the positions of two tab groups.",
     "groups.swap", true},
    {"groups", "detach", groupsDetachParams, "string",
     "Detach a tab group into a new window and return the window ID.",
     "groups.detach", true},
    {"groups", "to_window", groupsToWindowParams, "boolean",
     "Move a tab group to another window.",
     "groups.to_window", true},
    {"groups", "to_edge", groupsToEdgeParams, "boolean",
     "Dock a tab group onto a window edge as a pinned or put-away panel.",
     "groups.to_edge", true},
    {"groups", "to_center", optionalGroupParams, "boolean",
     "Move an edge-docked tab group back to the central workspace.",
     "groups.to_center", true},
    {"groups", "into_tab", groupsIntoTabParams, "boolean",
     "Merge all tabs of a group as panes into another tab.",
     "groups.into_tab", true},
    {"groups", "to_tab", groupsToTabParams, "string",
     "Combine all tabs in a group into one multi-pane tab and return the retained tab ID.",
     "groups.to_tab", true},

    {"folders", "list", optionalGroupParams, "table[]",
     "List all tab folders in a tab group.",
     "folders.list", true},
    {"folders", "new", foldersNewParams, "string",
     "Create a tab folder from one or more tabs and return its folder ID.",
     "folders.new", true},
    {"folders", "add_tab", foldersAddTabParams, "boolean",
     "Append a tab to an existing tab folder.",
     "folders.add_tab", true},
    {"folders", "remove_tab", optionalTabParams, "boolean",
     "Remove a tab from its folder and place it after the folder.",
     "folders.remove_tab", true},
    {"folders", "rename", foldersRenameParams, "boolean",
     "Set or clear a tab folder's name.",
     "folders.rename", true},
    {"folders", "color", foldersColorParams, "boolean",
     "Set a tab folder's color preset or reset to automatic coloring.",
     "folders.color", true},
    {"folders", "icon", foldersIconParams, "boolean",
     "Set a tab folder's icon or reset it to the dot.",
     "folders.icon", true},
    {"folders", "collapse", foldersCollapseParams, "boolean",
     "Collapse or expand a tab folder.",
     "folders.collapse", true},
    {"folders", "ungroup", requiredFolderParams, "boolean",
     "Dissolve a tab folder while keeping its tabs.",
     "folders.ungroup", true},
    {"folders", "close", requiredFolderParams, "boolean",
     "Close all tabs in a tab folder after consulting the close guard.",
     "folders.close", true},
    {"folders", "move", foldersMoveParams, "boolean",
     "Move a tab folder along its tab strip.",
     "folders.move", true},
    {"folders", "to_group", foldersToGroupParams, "boolean",
     "Move an entire tab folder into another tab group.",
     "folders.to_group", true},
    {"folders", "to_window", foldersToWindowParams, "boolean",
     "Move an entire tab folder to another window.",
     "folders.to_window", true},
    {"folders", "detach", foldersDetachParams, "string",
     "Detach a tab folder into a new window and return the window ID.",
     "folders.detach", true},
    {"folders", "merge", foldersMergeParams, "boolean",
     "Merge a tab folder into another tab folder.",
     "folders.merge", true},
    {"folders", "to_new_group", foldersToNewGroupParams, "string",
     "Convert a tab folder into an adjacent tab group and return the group ID.",
     "folders.to_new_group", true},
    {"folders", "from_group", foldersFromGroupParams, "string",
     "Convert all tabs of a group into a new folder inside another group and return the folder ID.",
     "folders.from_group", true},

    {"panes", "list", optionalTabParams, "string[]",
     "List all pane IDs belonging to a tab.",
     "panes.list", true},
    {"panes", "split", panesSplitParams, "string",
     "Split a pane and return the new active pane ID.",
     "panes.split", true},
    {"panes", "close", paneTargetParams, "boolean",
     "Close a pane after consulting the close guard.",
     "panes.close", true},
    {"panes", "focus", paneTargetParams, "boolean",
     "Focus a pane within a tab.",
     "panes.focus", true},
    {"panes", "move", panesMoveParams, "boolean",
     "Move a pane to another tab beside a target pane.",
     "panes.move", true},
    {"panes", "swap", panesSwapParams, "boolean",
     "Swap two panes within a tab.",
     "panes.swap", true},
    {"panes", "detach", panesDetachParams, "string",
     "Extract a pane into a new window and return the extracted tab ID.",
     "panes.detach", true},
    {"panes", "set_bar", panesSetBarParams, "boolean",
     "Set or remove a plain-text bar above or below a pane.",
     "panes.set_bar", true},
    {"panes", "to_tab", optionalPaneParams, "string",
     "Extract a pane into a tab in the same group and return the tab ID.",
     "panes.to_tab", true},

    {"sidebar", "move", sidebarMoveParams, "boolean",
     "Move a tab onto a sidebar edge.",
     "sidebar.move", true},
    {"sidebar", "pin", sidebarPinParams, "boolean",
     "Pin or unpin a sidebar tab.",
     "sidebar.pin", true},
    {"sidebar", "pin_all", sidebarPinAllParams, "boolean",
     "Pin or unpin all tabs on a window's sidebar edge.",
     "sidebar.pin_all", true},
    {"sidebar", "set_size", sidebarSetSizeParams, "boolean",
     "Set the temporary peek panel size policy for an auto-hide tab.",
     "sidebar.set_size", true},
    {"sidebar", "size", sidebarEdgeParams, "table",
     "Return the temporary peek panel size for an auto-hide tab on an edge.",
     "sidebar.size", true},
    {"sidebar", "reset_size", sidebarEdgeParams, "boolean",
     "Reset the temporary peek panel size for an auto-hide tab on an edge.",
     "sidebar.reset_size", true},

    {"toolbars", "list", {}, "table[]",
     "List all registered command toolbars.",
     "toolbars.list", true},
    {"toolbars", "register", toolbarsRegisterParams, "boolean",
     "Register or update a script-owned command toolbar.",
     "toolbars.register", true},
    {"toolbars", "remove", toolbarsRemoveParams, "boolean",
     "Remove a script-owned command toolbar.",
     "toolbars.remove", true},
    {"toolbars", "state", windowToolbarParams, "table|nil",
     "Return a toolbar's placement, width, visibility and hidden items in a window, or nil if absent.",
     "toolbars.state", true},
    {"toolbars", "move", toolbarsMoveParams, "boolean",
     "Move a toolbar to an area, row and position in a window.",
     "toolbars.move", true},
    {"toolbars", "visible", toolbarsVisibleParams, "boolean",
     "Show or hide a toolbar in a window.",
     "toolbars.visible", true},
    {"toolbars", "width", toolbarsWidthParams, "boolean",
     "Set a toolbar's width in a window.",
     "toolbars.width", true},
    {"toolbars", "add_blank", windowToolbarParams, "boolean",
     "Add a blank after a toolbar, which takes the room left in the row.",
     "toolbars.add_blank", true},
    {"toolbars", "remove_blank", windowToolbarParams, "boolean",
     "Remove a blank between toolbars.",
     "toolbars.remove_blank", true},
    {"toolbars", "item_visible", toolbarsItemVisibleParams, "boolean",
     "Show or hide an individual command item on a toolbar.",
     "toolbars.item_visible", true},
    {"toolbars", "locked", toolbarsLockedParams, "boolean",
     "Lock or unlock toolbar layout editing in a window.",
     "toolbars.locked", true},
    {"toolbars", "reset_size", windowToolbarParams, "boolean",
     "Restore a toolbar's natural width in a window.",
     "toolbars.reset_size", true},

    {"status", "set", statusSetParams, "boolean",
     "Set the status bar message text of a window.",
     "status.set", true},
    {"status", "register", statusRegisterParams, "boolean",
     "Register or update a script-owned status bar item.",
     "status.register", true},
    {"status", "remove", statusRemoveParams, "boolean",
     "Remove a script-owned status bar item.",
     "status.remove", true},
    {"status", "items", {}, "table",
     "Return all status item IDs and custom status item descriptors.",
     "status.items", true},
    {"status", "update", statusUpdateParams, "boolean",
     "Update the text and tooltip of a script-owned status bar item.",
     "status.update", true},
    {"status", "visible", statusVisibleParams, "boolean",
     "Show or hide a status item in a window.",
     "status.visible", true},

    {"layout", "snapshot", {}, "table",
     "Capture the current workspace and window layout as a snapshot table.",
     "layout.snapshot", true},
    {"layout", "restore", layoutRestoreParams, "boolean",
     "Restore a workspace layout snapshot after consulting the close guard.",
     "layout.restore", true},

    {"settings", "get", settingsGetParams, "any",
     "Return one setting's value, or a table of all registered settings when id is omitted.",
     "settings.get", true},
    {"settings", "update", settingsUpdateParams, "boolean",
     "Atomically validate and apply settings in the settings registry by setting ID.",
     "settings.update", true},
    {"settings", "register", settingsRegisterParams, "boolean",
     "Register a script-owned setting in the settings registry.",
     "settings.register", false},

    {"theme", "get", {}, "table",
     "Return the active theme name, ARGB color tokens and layout metrics.",
     "theme.get", true},
    {"theme", "update", themeUpdateParams, "boolean",
     "Update theme name, color tokens or layout metrics.",
     "theme.update", true},

    {"ui", "settings", optionalWindowParams, "boolean",
     "Open the settings view in a window.",
     "ui.settings", true},
    {"ui", "command_palette", uiPanelParams, "boolean",
     "Open the command palette floating panel without blocking Lua execution.",
     "ui.command_palette", true},
    {"ui", "window_selector", uiPanelParams, "boolean",
     "Open the window selector floating panel without blocking Lua execution.",
     "ui.window_selector", true},
    {"ui", "notify", uiNotifyParams, "boolean",
     "Display a system notification associated with the source window.",
     "", true},

    {"app", "launch", appLaunchParams, "string",
     "Start a detached external program and return its launch request ID.",
     "", true},
    {"app", "play_sound", appPlaySoundParams, "boolean",
     "Play the system alert sound or a local WAV file.",
     "", true},
    {"app", "exit", {}, "boolean",
     "Request normal application exit after saving workspace state and checking close permission.",
     "", true},
    {"app", "run", appRunParams, "table",
     "Run an external program without a shell, wait for completion and return { ok, exit_code, stdout, stderr }.",
     "", true},

    {"events", "on", eventsOnParams, "string",
     "Subscribe to a host or user.* event and return the subscription ID.",
     "events.on", false},
    {"events", "off", eventsOffParams, "boolean",
     "Cancel an event subscription and release its callback.",
     "events.off", true},
    {"events", "emit", eventsEmitParams, "boolean",
     "Publish a custom user.* event to active subscribers.",
     "events.emit", true},

    {"timers", "after", timersAfterParams, "string",
     "Schedule a one-shot timer and return its timer ID.",
     "timers.create", false},
    {"timers", "every", timersEveryParams, "string",
     "Schedule a repeating interval timer and return its timer ID.",
     "timers.create", false},
    {"timers", "cancel", timersCancelParams, "boolean",
     "Cancel an active timer and release its callback.",
     "timers.cancel", true},

    {"storage", "get", storageGetParams, "any",
     "Return the value stored for key in this script's persistent storage, or default when absent.",
     "", false},
    {"storage", "set", storageSetParams, "boolean",
     "Store a JSON-compatible value under key in this script's persistent storage.",
     "", false},
    {"storage", "remove", storageRemoveParams, "boolean",
     "Remove key from this script's persistent storage and return whether it existed.",
     "", false},
    {"storage", "keys", {}, "string[]",
     "List all keys in this script's persistent storage.",
     "", false},

    {"clipboard", "text", {}, "string",
     "Return the current plain text from the system clipboard.",
     "", true},
    {"clipboard", "set_text", clipboardSetTextParams, "boolean",
     "Replace the system clipboard contents with plain text.",
     "", true},

    {"files", "watch", filesWatchParams, "string",
     "Watch a file or directory for settled changes and return its watch ID.",
     "", false},
    {"files", "unwatch", filesUnwatchParams, "boolean",
     "Cancel a file or directory watch and release its callback.",
     "", true},

    {"http", "request", httpRequestParams, "table",
     "Send an asynchronous HTTP or HTTPS request and return { ok, status, status_text, url, headers, body }.",
      "", true},

    {"terminal", "list", {}, "table[]",
     "List all terminal panes across all windows and tabs, including unshown tabs.",
     "", true},
    {"terminal", "current", {}, "string|nil",
     "Return the current terminal pane ID, or nil when the active pane is not a terminal.",
     "", true},
    {"terminal", "size", terminalPaneParams, "table",
     "Return { cols, rows, history } dimensions for a terminal.",
     "", true},
    {"terminal", "cursor", terminalPaneParams, "table",
     "Return { row, col, visible } cursor state on the active screen.",
     "", true},
    {"terminal", "text", terminalTextParams, "string[]",
     "Read a snapshot of lines in the inclusive 0-based { from, to } range (negative for scrollback).",
     "", true},
    {"terminal", "cell", terminalCellParams, "table|nil",
     "Read character, column width, theme or #rrggbb colors, attributes and hyperlink of one cell.",
     "", true},
    {"terminal", "region", terminalRegionParams, "string",
     "Read a rectangular text snapshot { row, col, rows, cols } joined by newlines.",
     "", true},
    {"terminal", "screen", terminalPaneParams, "string",
     "Read a snapshot of the visible active screen joined by newlines.",
     "", true},
    {"terminal", "selection", terminalPaneParams, "string",
     "Return the terminal's current selected text, or an empty string.",
     "", true},
    {"terminal", "find", terminalFindParams, "table[]",
     "Search history and screen and return { row, col, end_row, end_col, text } matches.",
     "", true},
    {"terminal", "send", terminalSendParams, "boolean",
     "Send raw text input to a terminal.",
     "", true},
    {"terminal", "send_keys", terminalSendKeysParams, "boolean",
     "Encode and send one or more named key sequences to a terminal.",
     "", true},
    {"terminal", "paste", terminalPasteParams, "boolean",
     "Paste text into a terminal, honoring bracketed paste mode when active.",
     "", true},
    {"terminal", "clear", terminalPaneParams, "boolean",
     "Clear the scrollback history and all of the screen but the row of the cursor, which moves to the top.",
     "", true},
    {"terminal", "scroll", terminalScrollParams, "boolean",
     "Scroll the terminal viewport by a signed number of lines.",
     "", true},
    {"terminal", "on_output", terminalOnOutputParams, "string",
     "Subscribe to batched terminal output lines (optionally filtered by pattern) and return the subscription ID.",
     "", false},
    {"terminal", "on_command", terminalCallbackParams, "string",
     "Subscribe to completed OSC 133 shell commands and return the subscription ID.",
     "", false},
    {"terminal", "on_title", terminalCallbackParams, "string",
     "Subscribe to terminal title changes and return the subscription ID.",
     "", false},
    {"terminal", "on_cwd", terminalCallbackParams, "string",
     "Subscribe to terminal working directory reports and return the subscription ID.",
     "", false},
    {"terminal", "on_bell", terminalCallbackParams, "string",
     "Subscribe to terminal bell events and return the subscription ID.",
     "", false},
    {"terminal", "on_exit", terminalCallbackParams, "string",
     "Subscribe to terminal session exit or close events and return the subscription ID.",
     "", false},
    {"terminal", "off", terminalOffParams, "boolean",
     "Cancel a terminal subscription or completion provider and release its callback.",
     "", true},
    {"terminal", "expect", terminalExpectParams, "string|nil, string[]|string",
     "Wait until terminal output matches pattern or timeout_ms elapses; returns the line and { match, captures... }, or nil and 'timeout'.",
     "", true},
    {"terminal", "add_completion_provider", terminalAddCompletionProviderParams, "string",
     "Register a terminal command autocomplete provider and return its provider ID.",
     "", false},

    {"sessions", "list", {}, "table[]",
     "List all saved sessions and OpenSSH configuration hosts.",
     "", true},
    {"sessions", "get", sessionsReferenceParams, "table",
     "Return all fields and per-session settings of a saved session or OpenSSH host.",
     "", true},
    {"sessions", "new", sessionsNewParams, "string, boolean",
     "Create a saved session or OpenSSH host and return its reference and whether it was saved immediately.",
     "", true},
    {"sessions", "update", sessionsUpdateParams, "boolean",
     "Update only the given fields of a saved session or OpenSSH host.",
     "", true},
    {"sessions", "delete", sessionsReferenceParams, "boolean",
     "Delete a saved session or OpenSSH host.",
     "", true},
    {"sessions", "connect", sessionsConnectParams, "table",
     "Open a session or server address, wait for connection, login prompt or failure, and return { pane, tab, window, status, directory?, error? }.",
     "", true},
    {"sessions", "disconnect", sessionsPaneParams, "boolean",
     "Disconnect an active remote session pane.",
     "", true},
    {"sessions", "reconnect", sessionsReconnectParams, "table",
     "Reconnect a remote session pane, wait for connection, login prompt or failure, and return { pane, tab, window, status, directory?, error? }.",
     "", true},

    {"local_terminals", "list", {}, "table[]",
     "List all local terminal profiles with their id, name, command, default flag and optional startingDirectory, icon, color and settings.",
     "", true},
    {"local_terminals", "open", localTerminalsOpenParams, "table",
     "Open a local terminal using the specified or default profile and return { pane, tab, window, status, directory?, error? }.",
     "", true},

    {"sftp", "list", sftpListParams, "table",
     "List a folder on a server or this computer and return { place, path, pane?, files, total, from? }.",
     "", true},
    {"sftp", "make_folder", sftpPathParams, "table",
     "Create a folder (with any missing parent folders) and return { place, path, pane? }.",
     "", true},
    {"sftp", "rename", sftpRenameParams, "table",
     "Rename or move a file or folder within one place and return { place, path, to, pane? }.",
     "", true},
    {"sftp", "delete", sftpPathParams, "table",
     "Delete a file or folder (moving to the recycle bin when local) and return { place, path, recoverable, pane? }.",
     "", true},
    {"sftp", "upload", sftpUploadParams, "table",
     "Queue an upload through the transfer queue, wait by default, and return its transfer status table.",
     "", true},
    {"sftp", "download", sftpDownloadParams, "table",
     "Queue a download through the transfer queue, wait by default, and return its transfer status table.",
     "", true},
};

} // namespace

std::span<const LuaApiFunction> luaApiCatalog() { return catalog; }

QByteArray luaBootstrapGroups() {
    struct Group {
        std::string_view name;
        QByteArray methods;
    };
    QVector<Group> groups;
    for (const auto &entry : luaApiCatalog()) {
        if (!entry.group[0])
            continue;
        const std::string_view group(entry.group);
        if (groups.isEmpty() || groups.back().name != group)
            groups.append({group, {}});
        if (!entry.directPassthrough)
            continue;
        if (!groups.back().methods.isEmpty())
            groups.back().methods += ' ';
        groups.back().methods += entry.name;
    }
    QByteArray lua = QByteArrayLiteral("local apiGroups = {\n");
    for (const auto &group : groups) {
        lua += QByteArrayLiteral("  { '");
        lua.append(group.name.data(), qsizetype(group.name.size()));
        lua += QByteArrayLiteral("', '");
        lua += group.methods;
        lua += QByteArrayLiteral("' },\n");
    }
    lua += QByteArrayLiteral("}\n");
    return lua;
}

QByteArray luaTypeDeclarations() {
    QByteArray source = QByteArrayLiteral(
        "---@meta\n\n"
        "muxora = {}\n"
        "---@type { api: integer, lua: string }\n"
        "muxora.version = { api = 1, lua = _VERSION }\n");
    std::string_view currentGroup;
    for (const auto &entry : luaApiCatalog()) {
        const std::string_view group(entry.group);
        if (!group.empty() && group != currentGroup) {
            currentGroup = group;
            source += QByteArrayLiteral("\nmuxora.");
            source.append(group.data(), qsizetype(group.size()));
            source += QByteArrayLiteral(" = {}\n");
        }
        source += QByteArrayLiteral("\n---");
        source += entry.description;
        source += '\n';
        for (const auto &param : entry.parameters) {
            source += QByteArrayLiteral("---@param ");
            source += param.name;
            if (param.optional && std::string_view(param.name) != "...")
                source += '?';
            source += ' ';
            source += param.type;
            source += ' ';
            source += param.description;
            source += '\n';
        }
        source += QByteArrayLiteral("---@return ");
        source += entry.returns;
        source += QByteArrayLiteral("\nfunction muxora.");
        if (!group.empty()) {
            source.append(group.data(), qsizetype(group.size()));
            source += '.';
        }
        source += entry.name;
        source += '(';
        for (size_t i = 0; i < entry.parameters.size(); ++i) {
            if (i > 0)
                source += QByteArrayLiteral(", ");
            source += entry.parameters[i].name;
        }
        source += QByteArrayLiteral(") end\n");
    }
    return source;
}

QStringList registeredHostHandlers(const ScriptHost &host) { return host.d->handlers.keys(); }
} // namespace window_system_lua
