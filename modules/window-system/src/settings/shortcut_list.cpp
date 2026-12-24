// SPDX-License-Identifier: MIT
#include "shortcut_list.hpp"
#include "commands/panel_rows.hpp"
#include "localization/display_names.hpp"
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <tuple>

namespace window_system {
namespace {

QString titleFor(const Command& command) { return command.title.isEmpty() ? command.id : command.title; }

struct Query {
    explicit Query(QString text)
    {
        static const QRegularExpression part(QStringLiteral(R"re(@(command|when|source):(?:"([^"]*)"|(\S*))|"([^"]*)")re"));
        for (auto match = part.match(text); match.hasMatch(); match = part.match(text)) {
            const auto value = match.captured(2) + match.captured(3);
            const auto kind = match.captured(1);
            if (kind.isEmpty()) keys = QKeySequence::fromString(match.captured(4), QKeySequence::NativeText);
            else (kind == QStringLiteral("command") ? command : kind == QStringLiteral("when") ? when : source) = value;
            text.remove(match.capturedStart(), match.capturedLength());
        }
        words = text;
    }
    bool finds(const ShortcutRow& row, const QKeySequence& sequence) const
    {
        static constexpr const char* sources[] = {"default", "extension", "user"};
        return (!command || row.command == *command) && (!when || row.when.contains(*when, Qt::CaseInsensitive))
            && (!source || (row.binding >= 0 && *source == QLatin1String(sources[int(row.source)])))
            && (!keys || keys->matches(sequence) != QKeySequence::NoMatch)
            && matchesPanelSearch(QStringList{row.title, commandCategoryDisplayName(row.category), row.command, row.shortcut}.join(QLatin1Char(' ')), words);
    }
    QString words;
    std::optional<QKeySequence> keys;
    std::optional<QString> command, when, source;
};

// Empty when they are fine.
QString argumentProblem(const CommandRegistry& registry, const ShortcutDraft& draft, QVariantMap& arguments)
{
    if (const auto text = draft.arguments.trimmed(); !text.isEmpty()) {
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(text.toUtf8(), &error);
        if (error.error != QJsonParseError::NoError)
            return QCoreApplication::translate("WindowSystem", "The arguments are not valid JSON: %1").arg(error.errorString());
        if (!document.isObject()) return QCoreApplication::translate("WindowSystem", "The arguments must be a JSON object.");
        arguments = document.object().toVariantMap();
    }
    if (draft.command != QStringLiteral("runCommands")) return {};
    const auto steps = QJsonObject::fromVariantMap(arguments).value(QStringLiteral("commands")).toArray();
    if (steps.isEmpty()) return QCoreApplication::translate("WindowSystem", "A command sequence requires a nonempty commands array and runs in order.");
    for (const auto& step : steps) {
        const auto object = step.toObject();
        const auto id = step.isString() ? step.toString() : object.value(QStringLiteral("command")).toString();
        if (!registry.find(id))
            return QCoreApplication::translate("WindowSystem", "The command sequence contains an unknown or missing command ID: %1").arg(id);
        if (const auto args = object.value(QStringLiteral("args")); !args.isUndefined() && !args.isObject())
            return QCoreApplication::translate("WindowSystem", "Each command step's args must be a JSON object.");
    }
    return {};
}

} // namespace

QString shortcutArgumentText(const QVariantMap& arguments, bool compact)
{
    if (arguments.isEmpty()) return {};
    return QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(arguments)).toJson(compact ? QJsonDocument::Compact : QJsonDocument::Indented)).trimmed();
}

QString shortcutRuleText(const QString& command, const CommandBinding& binding)
{
    // By hand, for the order of VS Code.
    const auto quoted = [](const QString& text) {
        const auto array = QString::fromUtf8(QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact));
        return array.sliced(1, array.size() - 2);
    };
    QStringList parts{QStringLiteral("\"key\": ") + quoted(portableKeys(binding.sequence)), QStringLiteral("\"command\": ") + quoted(command)};
    if (!binding.when.isEmpty()) parts.append(QStringLiteral("\"when\": ") + quoted(binding.when));
    if (!binding.args.isEmpty()) parts.append(QStringLiteral("\"args\": ") + shortcutArgumentText(binding.args, true));
    return QStringLiteral("{ ") + parts.join(QStringLiteral(", ")) + QStringLiteral(" }");
}

QVector<ShortcutRow> shortcutRows(const CommandRegistry& registry, const QString& query)
{
    const auto commands = registry.commands();
    QHash<std::pair<QKeySequence, QString>, int> uses;
    for (const auto& command : commands)
        for (const auto& binding : command.bindings) ++uses[{binding.sequence, binding.when}];

    const Query wanted(query);
    QVector<ShortcutRow> rows;
    for (const auto& command : commands) {
        ShortcutRow row{.command = command.id, .title = titleFor(command), .category = command.category,
            .changed = command.bindings != registry.defaultBindings(command.id)};
        if (command.bindings.isEmpty()) {
            if (wanted.finds(row, {})) rows.append(row);
            continue;
        }
        for (const auto& binding : command.bindings) {
            ++row.binding;
            row.arguments = shortcutArgumentText(binding.args, true);
            row.shortcut = binding.sequence.toString(QKeySequence::NativeText);
            row.when = binding.when;
            row.source = binding.source;
            row.clash = uses.value({binding.sequence, binding.when}) > 1;
            if (wanted.finds(row, binding.sequence)) rows.append(row);
        }
    }
    return rows;
}

ShortcutCheck checkShortcut(const CommandRegistry& registry, const ShortcutDraft& draft)
{
    ShortcutCheck result;
    const auto current = registry.bindings(draft.command);
    if (!registry.find(draft.command) || (draft.binding >= 0 && current.value(draft.binding) != draft.original)) {
        result.problem = QCoreApplication::translate("WindowSystem", "This shortcut was changed elsewhere meanwhile.");
        return result;
    }
    QString error;
    const auto when = normalizedWhen(draft.when, &error);
    if (!when) {
        result.problem = error;
        return result;
    }
    CommandBinding binding{draft.sequence, {}, *when, BindingSource::User};
    result.problem = argumentProblem(registry, draft, binding.args);
    if (!result.problem.isEmpty() || draft.sequence.isEmpty()) return result;
    if (draft.binding >= 0 && std::tie(binding.sequence, binding.args, binding.when)
            == std::tie(draft.original.sequence, draft.original.args, draft.original.when))
        binding.source = draft.original.source; // Nothing changed.

    QStringList same, longer;
    for (const auto& command : registry.commands()) {
        for (int index = 0; index < command.bindings.size(); ++index) {
            const auto& other = command.bindings[index];
            // Under another condition the same keys do not meet.
            if ((command.id == draft.command && index == draft.binding) || other.when != binding.when) continue;
            if (other.sequence == binding.sequence) {
                if (command.id == draft.command) {
                    result.problem = QCoreApplication::translate("WindowSystem", "The command has this shortcut already.");
                    return result;
                }
                same.append(titleFor(command));
            }
            else if (other.sequence.matches(binding.sequence) != QKeySequence::NoMatch
                || binding.sequence.matches(other.sequence) != QKeySequence::NoMatch) longer.append(titleFor(command));
        }
    }
    same.removeDuplicates();
    longer.removeDuplicates();
    const auto names = [](const QStringList& titles) {
        // A few say enough beside the buttons.
        auto text = QStringList(titles.first(std::min<qsizetype>(titles.size(), 3))).join(QStringLiteral(", "));
        return titles.size() > 3 ? text + QStringLiteral(", …") : text;
    };
    if (!same.isEmpty()) result.note = QCoreApplication::translate("WindowSystem", "Also used by: %1").arg(names(same));
    else if (!longer.isEmpty()) result.note = QCoreApplication::translate("WindowSystem", "Begins like the shortcut of: %1").arg(names(longer));
    result.binding = std::move(binding);
    return result;
}

} // namespace window_system
