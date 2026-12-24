#include "file_copy.hpp"

#include <vector>

namespace muxora {
namespace {

constexpr qsizetype bufferSize = 64 * 1024;
constexpr qsizetype longestName = 255; // Bytes, nearly everywhere.
constexpr qint64 sameTime = 2; // Seconds; as exact as FAT is.

bool unchanged(const FileInfo& before, const FileInfo& after)
{
    return before.size == after.size && before.modified == after.modified;
}

} // namespace

std::optional<FilePath> freeName(FileSystem& files, const FilePath& path, FileError* error)
{
    const QByteArray name = path.name();
    const qsizetype dot = name.lastIndexOf('.');
    const qsizetype end = dot > 0 ? dot : name.size(); // Not that of ".bashrc".
    for (int number = 2;; ++number) {
        const FilePath candidate = path.parent().child(name.first(end) + " (" + QByteArray::number(number) + ')' + name.sliced(end));
        if (!files.stat(candidate, false, error)) {
            if (error->kind == FileError::Kind::NotFound)
                return candidate;
            return {};
        }
    }
}

FileCopy::Result FileCopy::run(FileSystem& source, FileSystem& target, const Options& options, const std::stop_token& stop, FileError* error)
{
    sourceInfo = source.stat(from, true, error);
    if (!sourceInfo)
        return Result::Failed;
    if (sourceInfo->kind != FileInfo::Kind::File)
        return Result::Skipped;
    bool inPlace = partPath().name().size() > longestName;
    if (const Result result = settle(target, &inPlace, error); result != Result::Done)
        return result;
    return move(source, target, inPlace, options, stop, error);
}

// Whether and where to write. Done: go on.
FileCopy::Result FileCopy::settle(FileSystem& target, bool* inPlace, FileError* error)
{
    targetInfo = target.stat(to, false, error);
    if (!targetInfo)
        return error->kind == FileError::Kind::NotFound ? Result::Done : Result::Failed;
    if (targetInfo->kind == FileInfo::Kind::Directory || targetInfo->leadsToDirectory) {
        *error = {FileError::Kind::Exists, QCoreApplication::translate("Muxora", "There is a folder with this name.")};
        return Result::Failed;
    }
    switch (whenExists) {
    case WhenExists::Ask:
        return Result::Exists;
    case WhenExists::Skip:
        return Result::Skipped;
    case WhenExists::ReplaceOlder:
        if (sourceInfo->modified && targetInfo->modified && *sourceInfo->modified <= *targetInfo->modified + sameTime)
            return Result::Skipped;
        break;
    case WhenExists::ReplaceOtherSize:
        if (sourceInfo->size == targetInfo->size)
            return Result::Skipped;
        break;
    case WhenExists::KeepBoth: {
        const std::optional<FilePath> free = freeName(target, to, error);
        if (!free)
            return Result::Failed;
        to = *free;
        whenExists = WhenExists::Ask; // For this name.
        targetInfo.reset();
        return Result::Done;
    }
    case WhenExists::Continue:
        if (targetInfo->size == sourceInfo->size)
            return Result::Skipped;
        if (!part && targetInfo->size < sourceInfo->size)
            part = {targetInfo->size, sourceInfo->size, sourceInfo->modified};
        *inPlace = true;
        return Result::Done;
    case WhenExists::Replace:
        break;
    }
    whenExists = WhenExists::Replace; // It is decided, whatever the target looks like when this goes on.
    *inPlace |= targetInfo->kind == FileInfo::Kind::Link; // Which it stays.
    return Result::Done;
}

FileCopy::Result FileCopy::move(FileSystem& source, FileSystem& target, bool inPlace, const Options& options,
                                const std::stop_token& stop, FileError* error)
{
    const Part whole{0, sourceInfo->size, sourceInfo->modified};
    if (part && (part->sourceSize != whole.sourceSize || part->sourceModified != whole.sourceModified))
        part.reset(); // It is of another content.
    quint64 done = part ? part->size : 0;
    std::unique_ptr<FileWriter> writer;
    if (done > 0) {
        const std::optional<FileInfo> there = target.stat(inPlace ? to : partPath(), true, error);
        if (there && there->size >= done)
            writer = target.write(inPlace ? to : partPath(), FileSystem::Open::Continue, done, error);
        else if (!there && error->kind != FileError::Kind::NotFound)
            return Result::Failed;
        else
            done = 0;
        if (done > 0 && !writer)
            return Result::Failed;
    }
    const std::unique_ptr<FileReader> reader = source.read(from, done, error);
    if (!reader)
        return Result::Failed;
    if (!writer && !inPlace) {
        writer = target.write(partPath(), FileSystem::Open::Replace, 0, error);
        if (writer && targetInfo && targetInfo->user) {
            const std::optional<FileInfo> mine = writer->info(error);
            if (!mine)
                return Result::Failed;
            // A new file in the place of this one would belong to somebody else.
            if (mine->user != targetInfo->user || mine->group != targetInfo->group) {
                writer.reset();
                if (!target.remove(partPath(), false, error))
                    return Result::Failed;
                inPlace = true;
            }
        }
    }
    if (!writer && inPlace)
        writer = target.write(to, FileSystem::Open::Replace, 0, error);
    if (!writer)
        return Result::Failed;

    const auto keep = [&] {
        part = whole;
        part->size = writer->written();
        return Result::Failed;
    };
    std::vector<char> buffer(bufferSize);
    options.progress(done, sourceInfo->size);
    for (;;) {
        if (stop.stop_requested()) {
            const bool safe = writer->finish(error);
            keep();
            return safe ? Result::Stopped : Result::Failed;
        }
        const qint64 size = reader->read(buffer, error);
        if (size < 0)
            return keep();
        if (size == 0)
            break;
        options.moves(size);
        if (!writer->write(std::span(buffer).first(size_t(size)), error))
            return keep();
        done += quint64(size);
        options.progress(done, sourceInfo->size);
    }
    const std::optional<FileInfo> after = reader->info(error);
    if (!after || !writer->finish(error))
        return keep();
    if (!unchanged(*sourceInfo, *after)) {
        part.reset();
        FileError none;
        if (!inPlace)
            target.remove(partPath(), false, &none);
        *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "The file was changed while it was read.")};
        return Result::Failed;
    }
    keep(); // All of it, for the case that what follows fails.

    const FilePath& written = inPlace ? to : partPath();
    // Not everyone who may write a file may do this, and the content is there.
    FileError none;
    if (!inPlace) {
        const std::optional<quint32> permissions = targetInfo ? targetInfo->permissions : sourceInfo->permissions;
        if (permissions)
            target.setPermissions(written, *permissions, &none);
    }
    if (options.keepTimes && sourceInfo->modified)
        target.setModified(written, *sourceInfo->modified, &none);
    if (!inPlace && !putInPlace(target, error))
        return !targetInfo && error->kind == FileError::Kind::Exists ? Result::Exists : Result::Failed;
    part.reset();
    return Result::Done;
}

bool FileCopy::putInPlace(FileSystem& target, FileError* error)
{
    if (!targetInfo)
        return target.rename(partPath(), to, false, error);
    if (target.rename(partPath(), to, true, error))
        return true;
    if (error->kind != FileError::Kind::Unsupported)
        return false;
    const std::optional<FilePath> aside = freeName(target, to, error);
    if (!aside || !target.rename(to, *aside, false, error))
        return false;
    FileError none;
    if (!target.rename(partPath(), to, false, error)) {
        target.rename(*aside, to, false, &none);
        return false;
    }
    return target.remove(*aside, false, error);
}

} // namespace muxora
