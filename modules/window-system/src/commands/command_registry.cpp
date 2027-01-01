#include <QCoreApplication>
#include <window_system/command_registry.hpp>
#include "commands/command_steps.hpp"
#include "commands/when_expression.hpp"
#include <QMetaType>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace window_system {
namespace {
bool normalizeBindings(QVector<CommandBinding>& bindings)
{
    QVector<CommandBinding> normalized;
    for (auto& binding : bindings) {
        const auto when = normalizedWhen(binding.when);
        if (!when) return false;
        binding.when = *when;
        if (binding.sequence.isEmpty() || binding.sequence.count() > 4) return false;
        for (int i = 0; i < binding.sequence.count(); ++i) {
            const auto key = binding.sequence[i].key();
            if (!key || key == Qt::Key_unknown || key == Qt::Key_Control || key == Qt::Key_Shift
                || key == Qt::Key_Alt || key == Qt::Key_Meta || key == Qt::Key_AltGr) return false;
        }
        const auto existing = std::find_if(normalized.cbegin(), normalized.cend(), [&](const auto& item) {
            return item.sequence == binding.sequence && item.when == binding.when;
        });
        if (existing != normalized.cend()) {
            if (existing->args != binding.args) return false;
            continue;
        }
        normalized.append(binding);
    }
    bindings = std::move(normalized);
    return true;
}
}

std::optional<QString> normalizedWhen(const QString& when, QString* error)
{
    if (when.trimmed().isEmpty()) return QString();
    const auto parsed = WhenExpression::parse(when);
    if (const auto* problem = std::get_if<WhenError>(&parsed)) {
        if (error) *error = QCoreApplication::translate("WindowSystem", "Condition, position %1: %2").arg(problem->offset + 1).arg(problem->message);
        return std::nullopt;
    }
    return std::get<WhenExpression>(parsed).normalized();
}

QString portableKeys(const QKeySequence& sequence)
{
    QStringList strokes;
    for (int index = 0; index < sequence.count(); ++index)
        strokes.append(QKeySequence(sequence[index]).toString(QKeySequence::PortableText).toLower());
    return strokes.join(QLatin1Char(' '));
}

// Numbers come as whole ones or not, depending on where they were written.
bool isWhole(const QVariant& value)
{
    switch (value.metaType().id()) {
    case QMetaType::Int: case QMetaType::UInt: case QMetaType::LongLong: case QMetaType::ULongLong:
    case QMetaType::Double: case QMetaType::Float: break;
    default: return false;
    }
    const double number = value.toDouble();
    return std::trunc(number) == number && number >= std::numeric_limits<int>::min() && number <= std::numeric_limits<int>::max();
}

bool fits(const CommandArgument& argument, const QVariant& value)
{
    const auto type = value.metaType().id();
    const bool text = type == QMetaType::QString;
    bool right = false;
    switch (argument.type) {
    case CommandArgument::Type::Text: right = text; break;
    case CommandArgument::Type::Integer: right = isWhole(value); break;
    case CommandArgument::Type::Number: right = isWhole(value) || (type == QMetaType::Double && std::isfinite(value.toDouble())); break;
    case CommandArgument::Type::Boolean: right = type == QMetaType::Bool; break;
    case CommandArgument::Type::Id: right = text || type == QMetaType::QUuid; break;
    case CommandArgument::Type::List: right = type == QMetaType::QVariantList || type == QMetaType::QStringList; break;
    }
    return right && (argument.values.isEmpty() || argument.values.contains(value.toString()));
}

struct CommandRegistry::State {
    std::function<void()> catalogChanged;
    bool alive = true;
    QVector<Command> commands;
    QVector<MenuSpec> menus;
    QHash<QString, qsizetype> indexById;
    QHash<QString, QVector<CommandBinding>> defaults;
    std::function<void()> bindingsChanged;
    std::function<bool(const CommandContext&)> validator;
    std::function<std::optional<CommandContext>(const CommandContext&)> compositeResolver;
    struct Invocation {
        QStringList active;
        int steps = 0;
    };
    std::shared_ptr<Invocation> invocation;

    const Command* find(const QString& id) const {
        const auto index = indexById.constFind(id);
        return index == indexById.cend() ? nullptr : &commands[*index];
    }

    void rebuildIndex()
    {
        indexById.clear();
        indexById.reserve(commands.size());
        for (qsizetype index = 0; index < commands.size(); ++index)
            indexById.insert(commands[index].id, index);
    }

    bool run(const QString& id, const CommandContext& context, const std::shared_ptr<Invocation>& call,
             bool validateContext)
    {
        if (!alive || call->active.size() >= maximumCommandDepth || call->steps >= maximumCommandSteps
            || call->active.contains(id)) return false;
        const auto* command = find(id);
        if (!command) return false;
        const Command retained = *command;
        const bool captured = validateContext || id == QStringLiteral("runCommands")
            || call->active.contains(QStringLiteral("runCommands"));
        const auto validate = captured ? validator : decltype(validator){};
        if (id != QStringLiteral("runCommands")) ++call->steps;
        call->active.append(id);
        const auto pop = qScopeGuard([&] { call->active.removeLast(); });
        if (validate && !validate(context)) return false;
        if (!alive || retained.unfitArgument(context.args)) return false;
        if (retained.enabled && !retained.enabled(context)) return false;
        if (!alive || (validate && !validate(context))) return false;
        if (!alive) return false;
        if (id == QStringLiteral("runCommands")) {
            QVector<CommandStep> steps;
            if (!parseCommandSteps(context.args, steps) || steps.size() > maximumCommandSteps - call->steps) return false;
            const auto resolve = compositeResolver;
            bool first = true;
            for (const auto& step : steps) {
                auto target = context;
                if (!first && resolve) {
                    const auto resolved = resolve(context);
                    if (!alive || !resolved) return false;
                    target = *resolved;
                }
                first = false;
                target.args = step.args;
                if (!run(step.id, target, call, true)) return false;
            }
            return alive;
        }
        const bool result = retained.execute(context);
        return alive && result;
    }
};

const CommandArgument* Command::unfitArgument(const QVariantMap& args) const
{
    for (const auto& argument : arguments) {
        const auto given = args.constFind(argument.name);
        if (given == args.cend() ? argument.required : !fits(argument, *given)) return &argument;
    }
    return nullptr;
}

CommandRegistry::CommandRegistry() : state_(std::make_shared<State>())
{
    state_->commands.append({.id = QStringLiteral("runCommands"),
                             .title = QCoreApplication::translate("WindowSystem", "Run commands"),
                             .category = QStringLiteral("commands"),
                             .execute = [](const CommandContext&) { return false; },
                             .arguments = {{QStringLiteral("commands"), CommandArgument::Type::List,
                                            QCoreApplication::translate("WindowSystem", "Array of command IDs or {command, args} steps to run in order."),
                                            {}, true}}});
    state_->rebuildIndex();
}
CommandRegistry::~CommandRegistry() { state_->alive = false; }

bool CommandRegistry::add(Command command)
{
    const auto state = state_;
    if (command.id.isEmpty() || !command.execute || state->find(command.id)) return false;
    if (command.contextMenus.size() > 16) return false;
    for (const auto& menu : command.contextMenus) {
        if (menu.path.size() > 5 || menu.contentType.size() > 256
            || menu.target < ContextMenuTarget::Tab || menu.target > ContextMenuTarget::Window) return false;
        for (const auto& part : menu.path) {
            if (part.trimmed().isEmpty() || part.size() > 256) return false;
            for (const auto ch : part) if (ch.category() == QChar::Other_Control) return false;
        }
    }
    QSet<QString> argumentNames;
    for (const auto& argument : command.arguments) {
        if (argument.name.trimmed().isEmpty() || argumentNames.contains(argument.name)) return false;
        argumentNames.insert(argument.name);
    }
    if (command.bindings.isEmpty()) {
        if (!command.shortcut.isEmpty()) command.bindings.append({command.shortcut, {}});
    } else if (!command.shortcut.isEmpty() && command.bindings.first().sequence != command.shortcut) return false;
    if (!normalizeBindings(command.bindings)) return false;
    command.shortcut = command.bindings.isEmpty() ? QKeySequence{} : command.bindings.first().sequence;
    const auto index = state->commands.size();
    state->defaults.insert(command.id, command.bindings);
    state->commands.append(std::move(command));
    state->indexById.insert(state->commands[index].id, index);
    const auto changed = state->catalogChanged;
    if (changed) changed();
    return state->alive;
}
bool CommandRegistry::addMenu(MenuSpec menu)
{
    const auto state = state_;
    if (menu.path.isEmpty() || menu.path.size() > 5) return false;
    for (const auto& part : menu.path) {
        if (part.trimmed().isEmpty() || part.size() > 256) return false;
        for (const auto ch : part) if (ch.category() == QChar::Other_Control) return false;
    }
    if (!menu.title.isEmpty()) {
        const auto existing = std::find_if(state->menus.begin(), state->menus.end(), [&menu](const MenuSpec& item) {
            return !item.title.isEmpty() && item.path == menu.path;
        });
        if (existing != state->menus.end()) *existing = std::move(menu);
        else state->menus.append(std::move(menu));
    } else state->menus.append(std::move(menu));
    const auto changed = state->catalogChanged;
    if (changed) changed();
    return state->alive;
}
QVector<MenuSpec> CommandRegistry::menus() const { return state_->menus; }
bool CommandRegistry::remove(const QString& id)
{
    if (id == QStringLiteral("runCommands")) return false;
    const auto state = state_;
    const auto found = state->indexById.constFind(id);
    if (found == state->indexById.cend()) return false;
    state->commands.removeAt(*found);
    state->defaults.remove(id);
    state->rebuildIndex();
    const auto changed = state->catalogChanged;
    if (changed) changed();
    return state->alive;
}
bool CommandRegistry::setTitle(const QString& id, const QString& title)
{
    const auto state = state_;
    const auto found = state->indexById.constFind(id);
    if (found == state->indexById.cend()) return false;
    if (state->commands[*found].title == title) return true;
    state->commands[*found].title = title;
    const auto changed = state->catalogChanged;
    if (changed) changed();
    return state->alive;
}
bool CommandRegistry::setIcon(const QString& id, const QString& icon)
{
    const auto state = state_;
    const auto found = state->indexById.constFind(id);
    if (found == state->indexById.cend()) return false;
    if (state->commands[*found].icon == icon) return true;
    state->commands[*found].icon = icon;
    const auto changed = state->catalogChanged;
    if (changed) changed();
    return state->alive;
}
void CommandRegistry::setCatalogChangedHandler(std::function<void()> handler)
{
    state_->catalogChanged = std::move(handler);
}
bool CommandRegistry::setShortcut(const QString& id, const QKeySequence& shortcut)
{
    QVector<CommandBinding> replacement;
    if (!shortcut.isEmpty()) replacement.append({shortcut, {}});
    return setBindings(id, std::move(replacement));
}
bool CommandRegistry::setBindings(const QString& id, QVector<CommandBinding> bindings)
{
    return setBindingsBatch({{id, std::move(bindings)}});
}
bool CommandRegistry::setBindingsBatch(QHash<QString, QVector<CommandBinding>> bindings)
{
    const auto state = state_;
    for (auto it = bindings.begin(); it != bindings.end(); ++it)
        if (!state->find(it.key()) || !normalizeBindings(it.value())) return false;
    // One that the user set back to a default is that default again: with its
    // source it ranks as before, and as after the next start.
    for (auto it = bindings.begin(); it != bindings.end(); ++it)
        for (auto& binding : it.value())
            for (const auto& usual : state->defaults.value(it.key()))
                if (binding.source == BindingSource::User && std::tie(binding.sequence, binding.args, binding.when) == std::tie(usual.sequence, usual.args, usual.when))
                    binding.source = usual.source;
    bool anyChanged = false;
    for (auto& command : state->commands) if (bindings.contains(command.id)) {
        const auto replacement = bindings.value(command.id);
        if (command.bindings == replacement) continue;
        command.bindings = replacement;
        command.shortcut = command.bindings.isEmpty() ? QKeySequence{} : command.bindings.first().sequence;
        anyChanged = true;
    }
    const auto changed = state->bindingsChanged;
    if (anyChanged && changed) changed();
    return state->alive;
}
bool CommandRegistry::addBinding(const QString& id, CommandBinding binding)
{
    auto replacement = bindings(id);
    replacement.append(std::move(binding));
    return setBindings(id, std::move(replacement));
}
bool CommandRegistry::removeBinding(const QString& id, int index)
{
    auto replacement = bindings(id);
    if (index < 0 || index >= replacement.size()) return false;
    replacement.removeAt(index);
    return setBindings(id, std::move(replacement));
}
QVector<CommandBinding> CommandRegistry::bindings(const QString& id) const
{
    const auto* command = find(id);
    return command ? command->bindings : QVector<CommandBinding>{};
}
QVector<CommandBinding> CommandRegistry::defaultBindings(const QString& id) const { return state_->defaults.value(id); }
void CommandRegistry::captureDefaultBindings()
{
    for (const auto& command : std::as_const(state_->commands)) state_->defaults.insert(command.id, command.bindings);
}
bool CommandRegistry::restoreDefaultBindings() { return setBindingsBatch(state_->defaults); }
void CommandRegistry::setBindingsChangedHandler(std::function<void()> handler) { state_->bindingsChanged = std::move(handler); }
void CommandRegistry::setExecutionValidator(std::function<bool(const CommandContext&)> validator) { state_->validator = std::move(validator); }
void CommandRegistry::setCompositeContextResolver(std::function<std::optional<CommandContext>(const CommandContext&)> resolver) { state_->compositeResolver = std::move(resolver); }
const Command* CommandRegistry::find(const QString& id) const { return state_->find(id); }
QVector<Command> CommandRegistry::commands() const { return state_->commands; }
bool CommandRegistry::execute(const QString& id, const CommandContext& context) const
{
    return executeImpl(id, context, false);
}
bool CommandRegistry::executeValidated(const QString& id, const CommandContext& context) const
{
    return executeImpl(id, context, true);
}
bool CommandRegistry::executeImpl(const QString& id, const CommandContext& context, bool validateContext) const
{
    const auto state = state_;
    const bool outermost = !state->invocation;
    if (outermost) state->invocation = std::make_shared<State::Invocation>();
    const auto call = state->invocation;
    const auto release = qScopeGuard([&] { if (outermost) state->invocation.reset(); });
    return state->run(id, context, call, validateContext);
}
} // namespace window_system
