#pragma once

#include <QString>
#include <QVariantMap>
#include <QVector>

namespace window_system {

struct CommandStep {
    QString id;
    QVariantMap args;
};

inline constexpr int maximumCommandDepth = 16;
inline constexpr int maximumCommandSteps = 256;

// The steps in the arguments of runCommands. They are looked at as a whole
// before the first one runs; those of a runCommands among them take its place.
// Returns false, with the reason in `problem`, when it cannot run them.
[[nodiscard]] bool parseCommandSteps(const QVariantMap& args, QVector<CommandStep>& steps, QString* problem = nullptr);

} // namespace window_system
