#pragma once

#include "file_system.hpp"

#include <QCoreApplication>
#include <stop_token>

namespace muxora {

// What to do with a file whose name is taken.
enum class WhenExists { Ask, Replace, ReplaceOlder, ReplaceOtherSize, Continue, KeepBoth, Skip };

// One file on its way, which can be interrupted and go on later.
struct FileCopy {
    FilePath from;
    FilePath to;
    WhenExists whenExists = WhenExists::Ask;

    // The part that is there already, and what it is of.
    struct Part {
        FilePath file; // Beside the target, or that itself.
        quint64 size = 0;
        quint64 sourceSize = 0;
        std::optional<qint64> sourceModified;
        bool operator==(const Part&) const = default;
    };
    std::optional<Part> part;

    enum class Result {
        Done,
        Skipped, // As whenExists says, or since it is neither a file nor leads to one.
        Exists,  // The user has to say what to do.
        Stopped,
        Failed,
    };
    struct Options {
        bool keepTimes = true;
        bool listed = false;       // sourceInfo has just been read with its folder.
        bool newDirectory = false; // The one it goes into has just been made.
        // Before that many bytes go on their way; may wait.
        std::function<void(qint64)> moves = [](qint64) {};
        std::function<void(quint64 done, quint64 size)> progress = [](quint64, quint64) {};
    };
    // Waits until it is over. Another run goes on where this one ended.
    // `source` and `target` are for Exists.
    Result run(FileSystem& source, FileSystem& target, const Options& options, const std::stop_token& stop, FileError* error);

    // When it is not to go on: removes what it has written, unless that is the
    // target itself, as for links and files of other owners.
    void discard(FileSystem& target);

    std::optional<FileInfo> sourceInfo; // Known once it has begun.
    std::optional<FileInfo> targetInfo; // Of the file that is in the way.

private:
    Result settle(FileSystem& target, bool* inPlace, FileError* error);
    bool dropPart(FileSystem& target, FileError* error);
    Result move(FileSystem& source, FileSystem& target, bool inPlace, const Options& options, const std::stop_token& stop, FileError* error);
    std::unique_ptr<FileWriter> begin(FileSystem& target, FileError* error);
    bool putInPlace(FileSystem& target, FileError* error);
};

// A name beside `path` that is free.
[[nodiscard]] std::optional<FilePath> freeName(FileSystem& files, const FilePath& path, FileError* error);

// Moves `from` over an existing `to`, moving `to` aside first if atomic replace is unsupported.
bool replaceExisting(FileSystem& files, const FilePath& from, const FilePath& to, FileError* error);

} // namespace muxora
