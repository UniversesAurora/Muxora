#pragma once

#include <window_system/layout_model.hpp>
#include <QKeySequence>
#include <QHash>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <functional>
#include <memory>
#include <optional>

namespace window_system {

struct CommandContext {
    WindowId window;
    GroupId group;
    TabId tab;
    PaneId pane;
    QVariantMap args;
};

// Where a binding comes from; of two that match a key, the later source wins.
enum class BindingSource { Default, Extension, User };
struct CommandBinding {
    QKeySequence sequence;
    QVariantMap args = {};
    // The condition over WindowManager::contextKeys() under which the binding
    // applies; empty for always. The registry stores it as normalizedWhen().
    QString when = {};
    BindingSource source = BindingSource::Default;
    bool operator==(const CommandBinding&) const = default;
};

// The one spelling of a condition, so that equal conditions compare equal;
// nullopt, with the reason in `error`, when it is invalid.
[[nodiscard]] std::optional<QString> normalizedWhen(const QString& when, QString* error = nullptr);

// Keys as keybindings.json spells them, such as "ctrl+k ctrl+s".
[[nodiscard]] QString portableKeys(const QKeySequence& sequence);

enum class ContextMenuTarget { Tab, Pane, Group, Window };
struct ContextMenuPlacement {
    ContextMenuTarget target = ContextMenuTarget::Pane;
    QStringList path;
    QString contentType; // Empty matches any host content type.
    int order = 0;
    bool startsGroup = false; // With a line above it, or above its submenu.
};

struct MenuSpec {
    QStringList path;
    // Empty title inserts a separator inside `path`.
    QString title;
    int order = 0;
};

// What a command accepts. It is not run with arguments that do not fit, so
// execute() only checks what a declaration cannot say.
struct CommandArgument {
    enum class Type { Text, Integer, Number, Boolean, Id, List };
    QString name;
    Type type = Type::Text;
    QString description;     // One short sentence in translate(), for people and programs that run it.
    QStringList values = {}; // All it may be, where that is a fixed set.
    bool required = false;   // Without it the command does nothing. Not when it then asks the user.
};

struct Command {
    QString id;
    QString title;
    QString category;
    QKeySequence shortcut;
    std::function<bool(const CommandContext&)> enabled;
    std::function<bool(const CommandContext&)> execute;
    // Optional main-menu placement. The first segment names a top-level menu;
    // later segments name submenus. Commands with an empty path are omitted
    // from the main menu and remain in the command palette, shortcuts and
    // scripting. Never changes routing or shortcut execution.
    QStringList menuPath = {};
    int menuOrder = 0;
    // Canonical bindings, including the primary shortcut. The registry mirrors
    // the first sequence to shortcut for existing hosts and presentation code.
    QVector<CommandBinding> bindings = {};
    QVector<ContextMenuPlacement> contextMenus = {};
    // The command that takes its place in a menu while Shift is held, Option on
    // macOS. Nobody sees it there, so it needs a key or a place of its own too.
    QString alternate = {};
    // Whether menus have it at all there. Those that only cannot run now stay
    // in them, unavailable.
    std::function<bool(const CommandContext&)> visible = {};
    // Its shortcuts of one stroke work whatever program is in front.
    bool global = false;
    // Of its button in a toolbar: a name in SymbolSet of GlassUi, and a word or
    // two that fit below it, where the title is longer.
    QString icon = {};
    QString label = {};
    QVector<CommandArgument> arguments = {};
    // The first one that is missing or given as something it cannot be.
    // Names that are not declared are not looked at.
    [[nodiscard]] const CommandArgument* unfitArgument(const QVariantMap& args) const;
};

// A host registers operations here. Menus, the palette and keyboard all invoke
// the same validated handler; the registry has no settings or business dependency.
class CommandRegistry {
public:
    CommandRegistry();
    ~CommandRegistry();
    CommandRegistry(const CommandRegistry&) = delete;
    CommandRegistry& operator=(const CommandRegistry&) = delete;
    bool add(Command command);
    // Declares a host top-level menu, submenu, or separator (when title is
    // empty) in the application menu bar.
    bool addMenu(MenuSpec menu);
    [[nodiscard]] QVector<MenuSpec> menus() const;
    // Built-in runCommands is structural and cannot be removed. Removing a
    // running command does not invalidate the retained invocation callback.
    bool remove(const QString& id);
    bool setTitle(const QString& id, const QString& title);
    bool setIcon(const QString& id, const QString& icon);
    // Replaces every binding; an empty sequence removes them all.
    bool setShortcut(const QString& id, const QKeySequence& shortcut);
    bool setBindings(const QString& id, QVector<CommandBinding> bindings);
    // Validate all entries first, then publish one change notification. No
    // observer can see a partially replaced set of conflicting shortcuts.
    bool setBindingsBatch(QHash<QString, QVector<CommandBinding>> bindings);
    bool addBinding(const QString& id, CommandBinding binding);
    bool removeBinding(const QString& id, int index);
    [[nodiscard]] QVector<CommandBinding> bindings(const QString& id) const;
    // What a command is reset to: the bindings it was added with, or those it
    // had when a host captured them, such as after its scripts changed some.
    [[nodiscard]] QVector<CommandBinding> defaultBindings(const QString& id) const;
    void captureDefaultBindings();
    bool restoreDefaultBindings();
    void setBindingsChangedHandler(std::function<void()> handler);
    // Catalog observers are separate from binding edits. Window hosts may
    // coalesce presentation refresh without running enabled handlers in add().
    void setCatalogChangedHandler(std::function<void()> handler);
    // Applied to captured-context execution and every composite step. Direct
    // execute() leaves checking the target to each handler.
    void setExecutionValidator(std::function<bool(const CommandContext&)> validator);
    // The first composite step uses its captured target. Before later steps a
    // host may resolve the current active content within that original target's
    // window; nullopt aborts. Without a resolver every step retains the target.
    void setCompositeContextResolver(std::function<std::optional<CommandContext>(const CommandContext&)> resolver);
    [[nodiscard]] const Command* find(const QString& id) const;
    [[nodiscard]] QVector<Command> commands() const;
    bool execute(const QString& id, const CommandContext& context) const;
    bool executeValidated(const QString& id, const CommandContext& context) const;
private:
    bool executeImpl(const QString& id, const CommandContext& context, bool validateContext) const;
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace window_system
