#pragma once

#include "file_system.hpp"

#include <functional>
#include <optional>
#include <stop_token>

namespace muxora {

// With all that is in it. Links are removed, not what they lead to. What is
// gone already is no error.
bool removeTree(FileSystem& files, const FilePath& path, const std::stop_token& stop, FileError* error);

struct TreeSize {
    quint64 bytes = 0;
    quint64 files = 0; // And all that is no folder.
    quint64 folders = 0;
    quint64 skipped = 0; // Of those: may not be read.
};
// With `path` itself, but not what links lead to.
std::optional<TreeSize> sizeOfTree(FileSystem& files, const FilePath& path, const std::stop_token& stop,
                                   const std::function<void(const TreeSize&)>& progress, FileError* error);

struct PermissionChange {
    quint32 set = 0; // Of the bits of chmod;
    quint32 clear = 0; // the others stay as they are.
    bool below = false; // Also for everything in folders.
    bool entersFolders = false; // Whoever may read a folder may also enter it.
    QString user = {}; // As for FileSystem::setOwner.
    QString group = {};
};
// Not of links. Goes on after an error, unless the connection is lost, and
// tells the first one.
bool changePermissions(FileSystem& files, const FilePath& path, const PermissionChange& change, const std::stop_token& stop,
                       FileError* error);

} // namespace muxora
