#pragma once

#include "file_place.hpp"
#include "file_system.hpp"

#include <functional>
#include <optional>
#include <stop_token>

namespace muxora {

// Does it with all of them, also when one fails, unless the connection is
// lost. Tells the first error, and whether there was none.
bool forEach(const QList<FilePath>& paths, const std::stop_token& stop, FileError* error,
             const std::function<bool(const FilePath& path, FileError* error)>& work);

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
[[nodiscard]] QString formatOctalPermissions(quint32 bits);
[[nodiscard]] std::optional<quint32> parseOctalPermissions(const QString& text);
// Not of links. Goes on after an error, unless the connection is lost, and
// tells the first one.
bool changePermissions(FileSystem& files, const FilePath& path, const PermissionChange& change, const std::stop_token& stop,
                       FileError* error);

// Turns a typed path (absolute, relative to `current`, or starting with "~")
// into one of `place`, resolving it when it exists (or requiring it when `mustExist`).
// Spaces belong to the name; whoever reads what the user types removes them.
[[nodiscard]] std::optional<FilePath> resolvePath(const FilePlace& place, FileSystem& files, const QString& text,
                                                  const FilePath& current, bool mustExist, FileError* error);
// The same for what is to be moved, copied or deleted: a link stays itself
// instead of becoming what it points to.
[[nodiscard]] std::optional<FilePath> resolveEntry(const FilePlace& place, FileSystem& files, const QString& text,
                                                   const FilePath& current, FileError* error);

// Creates `path` and any missing folders above it. Already being a folder is no error.
bool makeDirectories(FileSystem& files, const FilePath& path, FileError* error);

// Replaces a symbolic link by creating a temporary link and renaming it into
// place, never deleting the old link first.
bool replaceLink(FileSystem& files, const FilePath& link, const FilePath& target, FileError* error);

} // namespace muxora
