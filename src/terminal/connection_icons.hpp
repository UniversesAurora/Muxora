// SPDX-License-Identifier: MIT
#pragma once

#include <QList>
#include <QString>
#include <QStringView>

namespace muxora::connection_icons {

struct Entry {
    QString id;    // Stored value: "os/ubuntu", "server", etc.
    QString label; // Display name shown in the icon picker.
};

// Encodes a local program path as "program/<percent-encoded>" and decodes it
// back. Empty when the input is empty or not a program icon.
[[nodiscard]] QString programIcon(const QString& path);
[[nodiscard]] QString programIconPath(QStringView icon);

// The system in the name of a WSL distribution, as "Ubuntu-24.04"; "linux"
// when it is none that has a logo.
[[nodiscard]] QString wslOsId(QStringView distribution);

// The logo of a system as findRemoteSystem() names it; some, as "synology",
// have none.
[[nodiscard]] QString osSymbol(QStringView osId, const QString& fallback);

// Turns a stored or automatic icon ("os/...", "program/...", built-in symbol
// name, or local picture path) into a GlassUi Symbol name (ordinary name,
// "os/...", "image://file-icons/file/...", or "file:///..."). Falls back to
// `fallback` when empty or unsafe (e.g. remote URL or UNC path).
[[nodiscard]] QString resolveSymbol(const QString& icon, const QString& fallback);

// All bundled OS logos in picker order (ids are "os/<id>").
[[nodiscard]] QList<Entry> osEntries();

// Common built-in symbols offered in the icon picker.
[[nodiscard]] QList<Entry> commonEntries();

} // namespace muxora::connection_icons

namespace muxora {

// What the "icon" argument of commands, scripts and AI tools may be: what the
// picker offers, without local pictures of the user.
[[nodiscard]] const QStringList& connectionIconIds();

} // namespace muxora
