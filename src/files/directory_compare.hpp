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
};

struct CompareStep {
    enum class Action { CopyRight, CopyLeft, RemoveRight, RemoveLeft, Conflict };
    Action action;
    QByteArray path; // Relative, using left names where both exist.
    std::optional<FileInfo> left;
    std::optional<FileInfo> right;
};

[[nodiscard]] std::optional<QList<CompareStep>> compareDirectories(
    FileSystem& left, FileSystem& right, FilePath from, FilePath to, CompareOptions options,
    const std::stop_token& stop, const std::function<void(const FilePath&)>& progress, FileError* error);

} // namespace muxora
