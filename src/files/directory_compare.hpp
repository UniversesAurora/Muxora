#pragma once

#include "file_system.hpp"

#include <stop_token>

namespace muxora {

struct CompareOptions {
    enum class Direction { ToRight, ToLeft, Both };
    enum class By { Time, Size, Either };
    Direction direction = Direction::ToRight;
    By by = By::Time;
    bool removeExtra = false;
    bool below = true;   // Also what is in the folders in them.
    QString exclude;     // FileMasks (as files.exclude): skipped on both sides.
    QByteArray relative; // Position of this folder below the sync root, for path masks.
};

struct CompareStep {
    enum class Action { CopyRight, CopyLeft, RemoveRight, RemoveLeft, Conflict };
    Action action;
    QByteArray path; // To show: relative, using left names where both exist.
    FilePath leftPath; // Where it is, or would be.
    FilePath rightPath;
    std::optional<FileInfo> left;
    std::optional<FileInfo> right;
};

[[nodiscard]] std::optional<QList<CompareStep>> compareDirectories(
    FileSystem& left, FileSystem& right, FilePath from, FilePath to, const CompareOptions& options,
    const std::stop_token& stop, const std::function<void(const FilePath&)>& progress, FileError* error);

// What to remove from a folder without touching anything matched by `exclude`
// (same syntax as CompareOptions::exclude; `relative` is the folder's path
// below the sync root). Returns the folder itself when nothing inside is
// excluded, otherwise the allowed items below it, or nullopt on error or stop.
[[nodiscard]] std::optional<QList<FilePath>> folderRemovals(
    FileSystem& files, const FilePath& folder, const QByteArray& relative, const QString& exclude,
    const std::stop_token& stop, FileError* error);

} // namespace muxora
