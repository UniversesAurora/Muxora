#pragma once

#include "file_system.hpp"

#include <stop_token>

namespace muxora {

// With all that is in it. Links are removed, not what they lead to. What is
// gone already is no error.
bool removeTree(FileSystem& files, const FilePath& path, const std::stop_token& stop, FileError* error);

struct PermissionChange {
    quint32 set = 0; // Of the bits of chmod;
    quint32 clear = 0; // the others stay as they are.
    bool below = false; // Also for everything in folders.
    bool entersFolders = false; // Whoever may read a folder may also enter it.
};
bool changePermissions(FileSystem& files, const FilePath& path, const PermissionChange& change, const std::stop_token& stop,
                       FileError* error);

} // namespace muxora
