#include "command_steps.hpp"

#include <QCoreApplication>

namespace window_system {
namespace {

bool parse(const QVariantMap& args, QVector<CommandStep>& steps, int depth, QString& problem)
{
    const auto value = args.value(QStringLiteral("commands"));
    const auto type = value.metaType().id();
    const auto entries = value.toList();
    if ((type != QMetaType::QVariantList && type != QMetaType::QStringList) || entries.isEmpty()) {
        problem = QCoreApplication::translate("WindowSystem", "A command sequence requires a nonempty commands array and runs in order.");
        return false;
    }
    if (depth >= maximumCommandDepth) {
        problem = QCoreApplication::translate("WindowSystem", "The command sequences are nested too deeply.");
        return false;
    }
    for (const auto& entry : entries) {
        const bool named = entry.metaType().id() == QMetaType::QString;
        const auto object = entry.toMap();
        const auto id = named ? entry : object.value(QStringLiteral("command"));
        CommandStep step;
        if (id.metaType().id() == QMetaType::QString) step.id = id.toString(); // 42 is none.
        if (!named) {
            const auto stepArgs = object.value(QStringLiteral("args"));
            if (stepArgs.isValid() && stepArgs.metaType().id() != QMetaType::QVariantMap) {
                problem = QCoreApplication::translate("WindowSystem", "Each command step's args must be a JSON object.");
                return false;
            }
            step.args = stepArgs.toMap();
        }
        if (step.id.trimmed().isEmpty()) {
            problem = QCoreApplication::translate("WindowSystem", "The command sequence contains an unknown or missing command ID: %1").arg(step.id);
            return false;
        }
        if (step.id == QStringLiteral("runCommands")) {
            if (!parse(step.args, steps, depth + 1, problem)) return false;
            continue;
        }
        if (steps.size() >= maximumCommandSteps) {
            problem = QCoreApplication::translate("WindowSystem", "A command sequence can have at most %1 steps.").arg(maximumCommandSteps);
            return false;
        }
        steps.append(std::move(step));
    }
    return true;
}

} // namespace

bool parseCommandSteps(const QVariantMap& args, QVector<CommandStep>& steps, QString* problem)
{
    QString reason;
    if (parse(args, steps, 0, reason)) return true;
    if (problem) *problem = std::move(reason);
    return false;
}

} // namespace window_system
