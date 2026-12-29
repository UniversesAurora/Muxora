#pragma once

#include <QByteArrayView>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <functional>

class QObject;

namespace muxora {

class SystemProbe;

// How to start a shell of this computer.
struct TerminalProfile {
    // Who made it, in the order of menus.
    enum class Source { Detected, Own, WindowsTerminal };

    QString id; // Stays the same for the same shell: "pwsh", "wsl:{GUID}".
    QString name;
    QString commandLine;
    QString directory = {};                 // To start in; empty for the user's.
    QMap<QString, QString> environment = {}; // On top of the usual; empty takes away.
    Source source = Source::Detected;
    QJsonObject settings = {}; // Those that it has for itself, by ID.
    QString icon = {};         // What the user chose: built-in name, "os/...", or local picture path.
    QString defaultIcon = {};  // Automatic icon from detection: "program/..." or "os/...".

    [[nodiscard]] QString effectiveIcon() const { return !icon.isEmpty() ? icon : defaultIcon; }

    friend bool operator==(const TerminalProfile&, const TerminalProfile&) = default;
};

// The shells that are installed, the one to use without a choice first.
[[nodiscard]] QList<TerminalProfile> detectProfiles(const SystemProbe& system);

// Path to Visual Studio's vswhere.exe if installed; empty otherwise.
[[nodiscard]] QString vswherePath(const SystemProbe& system);
// Parses `vswhere.exe -products * -format json -utf8` into Developer Command
// Prompt and Developer PowerShell profiles (newest installation first).
[[nodiscard]] QList<TerminalProfile> parseVisualStudioProfiles(QByteArrayView json, const SystemProbe& system);
// Queries vswhere.exe on a background thread and posts the resulting profiles
// back to `context`'s thread. Returns false immediately when vswhere.exe is absent.
bool detectVisualStudioProfiles(QObject* context, std::function<void(QList<TerminalProfile>)> done);

} // namespace muxora
