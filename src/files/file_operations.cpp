#include "file_operations.hpp"

#include <algorithm>

namespace muxora {
namespace {

// All at once: `work` may change the directory.
std::optional<QList<FileInfo>> contents(FileSystem& files, const FilePath& directory, const std::stop_token& stop, FileError* error)
{
    QList<FileInfo> all;
    const auto take = [&](const QList<FileInfo>& part) {
        all += part;
        return !stop.stop_requested();
    };
    if (!files.list(directory, take, error) || stop.stop_requested())
        return {};
    return all;
}

bool removeThis(FileSystem& files, const FilePath& path, bool directory, const std::stop_token& stop, FileError* error)
{
    if (directory) {
        const auto below = contents(files, path, stop, error);
        if (!below)
            return false;
        for (const FileInfo& info : *below) {
            if (stop.stop_requested() || !removeThis(files, path.child(info.name), info.kind == FileInfo::Kind::Directory, stop, error))
                return false;
        }
    }
    return files.remove(path, directory, error) || error->kind == FileError::Kind::NotFound;
}

bool changeThis(FileSystem& files, const FilePath& path, const FileInfo& info, const PermissionChange& change,
                const std::stop_token& stop, FileError* error)
{
    if (info.kind == FileInfo::Kind::Link)
        return true; // It has none of its own.
    const bool directory = info.kind == FileInfo::Kind::Directory;
    quint32 wanted = (info.permissions.value_or(0) & ~change.clear) | change.set;
    if (directory && change.entersFolders)
        wanted |= (wanted & 0444) >> 2;
    if (!files.setPermissions(path, wanted, error))
        return false;
    if (!directory || !change.below)
        return true;
    const auto below = contents(files, path, stop, error);
    if (!below)
        return false;
    return std::ranges::all_of(*below, [&](const FileInfo& child) {
        return !stop.stop_requested() && changeThis(files, path.child(child.name), child, change, stop, error);
    });
}

} // namespace

bool removeTree(FileSystem& files, const FilePath& path, const std::stop_token& stop, FileError* error)
{
    const std::optional<FileInfo> info = files.stat(path, false, error);
    return info ? removeThis(files, path, info->kind == FileInfo::Kind::Directory, stop, error) : error->kind == FileError::Kind::NotFound;
}

bool changePermissions(FileSystem& files, const FilePath& path, const PermissionChange& change, const std::stop_token& stop,
                       FileError* error)
{
    const std::optional<FileInfo> info = files.stat(path, false, error);
    return info && changeThis(files, path, *info, change, stop, error);
}

} // namespace muxora
