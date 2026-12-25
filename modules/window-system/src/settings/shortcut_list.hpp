// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/command_registry.hpp>

namespace window_system {

// A line of the shortcuts page: a binding, or a command that has none.
struct ShortcutRow {
    QString command;
    int binding = -1; // Among those of the command.
    QString title;
    QString category; // Its identity.
    QString arguments; // Compact JSON; empty without any.
    QString shortcut; // As the platform names the keys.
    QString when;
    BindingSource source = BindingSource::Default;
    bool changed = false; // The command does not have its default bindings.
    // Another binding has the same keys under the same condition.
    bool clash = false;
    bool priority = false; // It goes before other programs. The page adds this.
    bool operator==(const ShortcutRow&) const = default;
};

// The rows a query finds, in catalog order. Every word has to be in the
// title, category, ID or keys of a row. Keys in quotes find the bindings that
// begin with them; @command:, @when: and @source:default|extension|user look
// only there, for a text that may be in quotes.
[[nodiscard]] QVector<ShortcutRow> shortcutRows(const CommandRegistry& registry, const QString& query);

// One binding as it stands in keybindings.json.
[[nodiscard]] QString shortcutRuleText(const QString& command, const CommandBinding& binding);
[[nodiscard]] QString shortcutArgumentText(const QVariantMap& arguments, bool compact);

struct ShortcutDraft {
    QString command;
    int binding = -1; // The one it is to replace, or -1 for a new one,
    CommandBinding original; // and how that was.
    QKeySequence sequence;
    QString when;
    QString arguments; // JSON
};

struct ShortcutCheck {
    std::optional<CommandBinding> binding; // What to store; not without keys or with a problem.
    QString problem;
    QString note; // Worth knowing, but no reason to refuse it.
};

// Only looks at a draft; it changes and runs nothing.
[[nodiscard]] ShortcutCheck checkShortcut(const CommandRegistry& registry, const ShortcutDraft& draft);

} // namespace window_system
