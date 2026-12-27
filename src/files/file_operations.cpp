#include "file_operations.hpp"

#include "file_search.hpp"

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

// `error` is the first one.
void changeThis(FileSystem& files, const FilePath& path, const FileInfo& info, const PermissionChange& change,
                const std::stop_token& stop, std::optional<FileError>& error)
{
    if (info.kind == FileInfo::Kind::Link)
        return; // It has none of its own.
    const bool directory = info.kind == FileInfo::Kind::Directory;
    FileError problem;
    const auto goesOn = [&](bool done) {
        if (!done && !error)
            error = problem;
        return !stop.stop_requested() && (done || problem.kind != FileError::Kind::Lost);
    };
    // First, as another owner takes away the bits for running as the owner.
    if ((!change.user.isEmpty() || !change.group.isEmpty()) && !goesOn(files.setOwner(path, change.user, change.group, &problem)))
        return;
    quint32 wanted = (info.permissions.value_or(0) & ~change.clear) | change.set;
    if (directory && change.entersFolders)
        wanted |= (wanted & 0444) >> 2;
    if ((change.set || change.clear || change.entersFolders) && !goesOn(files.setPermissions(path, wanted, &problem)))
        return;
    if (!directory || !change.below)
        return;
    const auto below = contents(files, path, stop, &problem);
    if (!goesOn(below.has_value()) || !below)
        return;
    for (const FileInfo& child : *below) {
        changeThis(files, path.child(child.name), child, change, stop, error);
        if (stop.stop_requested() || (error && error->kind == FileError::Kind::Lost))
            return;
    }
}

} // namespace

bool removeTree(FileSystem& files, const FilePath& path, const std::stop_token& stop, FileError* error)
{
    Q_ASSERT(error);
    const std::optional<FileInfo> info = files.stat(path, false, error);
    return info ? removeThis(files, path, info->kind == FileInfo::Kind::Directory, stop, error) : error->kind == FileError::Kind::NotFound;
}

std::optional<TreeSize> sizeOfTree(FileSystem& files, const FilePath& path, const std::stop_token& stop,
                                   const std::function<void(const TreeSize&)>& progress, FileError* error)
{
    TreeSize size;
    const auto add = [&](const FileInfo& info) {
        if (info.kind == FileInfo::Kind::File)
            size.bytes += info.size;
        ++(info.kind == FileInfo::Kind::Directory ? size.folders : size.files);
    };
    const auto info = files.stat(path, false, error);
    if (!info)
        return {};
    add(*info);
    if (info->kind != FileInfo::Kind::Directory)
        return size;
    const auto skipped = searchFiles(files, path, [&](const QByteArray&, const FileInfo& found) { add(found); }, [&] { progress(size); }, stop, error);
    if (!skipped)
        return {};
    size.skipped = *skipped;
    return size;
}

bool changePermissions(FileSystem& files, const FilePath& path, const PermissionChange& change, const std::stop_token& stop, FileError* error)
{
    const auto info = files.stat(path, true, error);
    if (!info)
        return false;
    std::optional<FileError> problem;
    changeThis(files, path, *info, change, stop, problem);
    if (problem)
        *error = *problem;
    return !problem && !stop.stop_requested();
}

} // namespace muxora
