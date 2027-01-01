#pragma once

#include "files/file_copy.hpp"
#include "files/file_system.hpp"

#include <window_system/window_manager.hpp>

#include <QJsonArray>
#include <QJsonValue>
#include <functional>

namespace muxora {

[[nodiscard]] QString joinedNames(int count, const QByteArray& firstName);
[[nodiscard]] inline QString joinedNames(const QList<FileInfo>& infos)
{
    Q_ASSERT(!infos.isEmpty());
    return joinedNames(int(infos.size()), infos.first().name);
}

// Confirmation dialog shared by file views and search results.
void confirmDeleteFiles(window_system::WindowManager& windows, window_system::WindowId window, const QString& what,
                        bool trash, std::function<void(bool useTrash)> confirmed);

// What a transfer can do with a file that is there already, by the names in the settings.
struct WayWhenExists {
    WhenExists what;
    QString id;
    QString title;
};
[[nodiscard]] QList<WayWhenExists> waysWhenExists();

// Finder-style duplicate name in raw bytes ("name copy.ext", "name copy 2.ext"),
// avoiding any name for which `taken` returns true.
[[nodiscard]] QByteArray duplicateName(const QByteArray& name, bool isFolder,
                                       const std::function<bool(const QByteArray&)>& taken);

// Validation and lookup for the `files.editors` setting.
[[nodiscard]] QString editorsProblem(const QJsonValue& value);
[[nodiscard]] QString editorCommandFor(const QString& fileName, const QJsonArray& editors, const QString& fallback);

struct EditorLaunch {
    QString program;
    QStringList arguments;
    bool operator==(const EditorLaunch&) const = default;
};
// Builds program + arguments for opening `file` (and optionally 1-based `line`)
// with `command`, falling back to `defaultProgram` when `command` is empty.
[[nodiscard]] EditorLaunch editorLaunchFor(const QString& command, const QString& defaultProgram,
                                           const QString& file, int line = 0);

} // namespace muxora
