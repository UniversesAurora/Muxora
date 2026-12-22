#pragma once

#include <QList>
#include <QString>

namespace muxora {

class SystemProbe;

// How to start a shell of this computer.
struct TerminalProfile {
    QString id; // Stays the same for the same shell: "pwsh", "wsl:{GUID}".
    QString name;
    QString commandLine;

    friend bool operator==(const TerminalProfile&, const TerminalProfile&) = default;
};

// The shells that are installed, the one to use without a choice first.
[[nodiscard]] QList<TerminalProfile> detectProfiles(const SystemProbe& system);

} // namespace muxora
