// SPDX-License-Identifier: MIT
#pragma once

#include <QString>
#include <QStringList>

class QCoreApplication;

namespace muxora {

struct StartupOptions {
    bool fresh = false;
    bool smoke = false;
    QString screenshot;
    QString command;
};

// The state directory decides the language, which the option descriptions
// need; so it is read before the options are parsed. Empty when not given.
[[nodiscard]] QString stateDirectoryArgument(const QStringList& arguments);

// Prints help, the version or an error and ends the process when asked to.
[[nodiscard]] StartupOptions parseStartupOptions(const QCoreApplication& app);

} // namespace muxora
