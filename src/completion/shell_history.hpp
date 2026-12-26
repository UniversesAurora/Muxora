#pragma once

#include <QByteArrayView>
#include <QDateTime>
#include <QList>
#include <QString>
#include <optional>

namespace muxora {

enum class ShellHistoryFormat : quint8 {
    Bash,
    Zsh,
    Fish,
};

struct ShellHistoryFile {
    ShellHistoryFormat format;
    QByteArrayView content; // Or the end of it.
};

struct ShellHistoryEntry {
    QString command;
    int count = 1;
    std::optional<QDateTime> lastUsed;
    int order = 0; // Rising with the last appearance.

    friend bool operator==(const ShellHistoryEntry&, const ShellHistoryEntry&) = default;
};

// Reads bash (with HISTTIMEFORMAT `#<seconds>` markers), zsh (with extended
// `: <seconds>:<elapsed>;` headers, `\` line continuations and 0x83 metafied
// bytes), and fish (`- cmd:` pseudo-YAML), the most used shell last.
[[nodiscard]] QList<ShellHistoryEntry> parseShellHistory(const QList<ShellHistoryFile>& files, int maximumEntries = 2000);

} // namespace muxora
