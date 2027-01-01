#include "file_copy.hpp"

#include <vector>

namespace muxora {
namespace {

constexpr qsizetype bufferSize = 64 * 1024;
// Up to there it is cheaper to send one again than to look first whether there
// is something with its name. WinSCP draws the line for its .filepart here.
constexpr quint64 smallFile = 100 * 1024;
constexpr qsizetype longestName = 230; // Bytes. Nearly everywhere 255, with what is added.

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
    bool inPlace = part && part->file == to;
    if (options.listed && options.newDirectory && !part && sourceInfo->size < smallFile) {
        targetInfo.reset();
        const Result result = move(source, target, false, options, stop, error);
        if (result != Result::Exists)
            return result;
        if (!target.remove(part->file, false, error))
            return Result::Failed;
        part.reset();
    }
    targetInfo = target.stat(to, false, error);
    if (!targetInfo && error->kind != FileError::Kind::NotFound)
        return Result::Failed;
    if (targetInfo && targetInfo->kind == FileInfo::Kind::Link) {
        const std::optional<FileInfo> file = target.stat(to, true, error); // What would be written, if there is one.
        if (!file && error->kind != FileError::Kind::NotFound)
            return Result::Failed;
        targetInfo->size = file ? file->size : 0;
        targetInfo->modified = file ? file->modified : std::nullopt;
    }
    // An old listing must not decide whether to skip or overwrite a file.
    if (!options.listed || targetInfo || inPlace)
        sourceInfo = source.stat(from, true, error);
    if (!sourceInfo)
        return Result::Failed;
    if (sourceInfo->kind != FileInfo::Kind::File)
        return Result::Skipped;
    if (const Result result = settle(target, &inPlace, error); result != Result::Done) {
        if (result == Result::Skipped)
            discard(target);
        return result;
    }
    if (targetInfo && &source == &target) {
        // Maybe through a link. To write there could empty what is to be read.
        const std::optional<FilePath> one = source.resolve(from, error);
        const std::optional<FilePath> other = one ? target.resolve(to, error) : std::nullopt;
        if (!other && error->kind != FileError::Kind::NotFound)
            return Result::Failed;
        if (other && one == other) {
            *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "This is the same file.")};
            return Result::Failed;
        }
    }
    return move(source, target, inPlace, options, stop, error);
}

void FileCopy::discard(FileSystem& target)
{
    if (!part || part->file == to)
        return;
    FileError none;
    target.remove(part->file, false, &none);
    part.reset();
}

// Whether and where to write. Done: go on.
FileCopy::Result FileCopy::settle(FileSystem& target, bool* inPlace, FileError* error)
{
    if (!targetInfo)
        return Result::Done;
    if (targetInfo->kind == FileInfo::Kind::Directory || targetInfo->leadsToDirectory) {
        *error = {FileError::Kind::Exists, QCoreApplication::translate("Muxora", "There is a folder with this name.")};
        return Result::Failed;
    }
    if (*inPlace)
        return Result::Done; // It is what this one has written so far.
    // Asked again each time it goes on: the target may have changed meanwhile.
    switch (whenExists) {
    case WhenExists::Ask:
        return Result::Exists;
    case WhenExists::Skip:
        return Result::Skipped;
    case WhenExists::ReplaceOlder:
        if (sourceInfo->modified && targetInfo->modified && *sourceInfo->modified < *targetInfo->modified + sameTime)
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
        if (targetInfo->size >= sourceInfo->size) // A larger one is no part of it.
            return Result::Skipped;
        if (!dropPart(target, error))
            return Result::Failed;
        part = {to, targetInfo->size, sourceInfo->size, sourceInfo->modified};
        *inPlace = true;
        return Result::Done;
    case WhenExists::Replace:
        break;
    }
    *inPlace = targetInfo->kind == FileInfo::Kind::Link; // Which it stays.
    return !*inPlace || dropPart(target, error) ? Result::Done : Result::Failed;
}

// What has been written beside the target is of no use when that is written itself.
bool FileCopy::dropPart(FileSystem& target, FileError* error)
{
    if (part && !target.remove(part->file, false, error) && error->kind != FileError::Kind::NotFound)
        return false;
    part.reset();
    return true;
}

FileCopy::Result FileCopy::move(FileSystem& source, FileSystem& target, bool inPlace, const Options& options,
                                const std::stop_token& stop, FileError* error)
{
    if (!part && inPlace)
        part = {to};
    if (part && (part->sourceSize != sourceInfo->size || part->sourceModified != sourceInfo->modified))
        part = {part->file, 0, sourceInfo->size, sourceInfo->modified}; // It is of another content.
    quint64 done = part ? part->size : 0;
    std::unique_ptr<FileWriter> writer;
    if (done > 0) {
        const std::optional<FileInfo> there = target.stat(part->file, true, error);
        if (there && there->size >= done)
            writer = target.write(part->file, FileSystem::Open::Continue, done, error);
        else if (!there && error->kind != FileError::Kind::NotFound)
            return Result::Failed;
        else
            done = 0;
        if (done > 0 && !writer)
            return Result::Failed;
    }
    std::unique_ptr<FileReader> reader = source.read(from, done, error);
    if (!reader)
        return Result::Failed;
    // Those of /proc say that they are empty, and are not.
    if (sourceInfo->size > 0)
        reader->expectedEnd = sourceInfo->size;
    if (!writer && part) {
        writer = target.write(part->file, FileSystem::Open::Replace, 0, error);
    } else if (!writer) {
        writer = begin(target, error);
        if (writer && targetInfo && targetInfo->user) {
            const std::optional<FileInfo> mine = writer->info(error);
            if (!mine)
                return Result::Failed;
            // A new file in the place of this one would belong to somebody else.
            if (mine->user != targetInfo->user || mine->group != targetInfo->group) {
                writer.reset();
                if (!target.remove(part->file, false, error))
                    return Result::Failed;
                inPlace = true;
                part->file = to;
                writer = target.write(to, FileSystem::Open::Replace, 0, error);
            }
        }
    }
    if (!writer)
        return Result::Failed;

    if (&source == &target && !inPlace && sourceInfo->size > done + smallFile) {
        if (!writer->finish(error))
            return Result::Failed;
        writer.reset();
        const quint64 before = done;
        options.progress(done, sourceInfo->size);
        target.copy(from, part->file, done, sourceInfo->size, [&](quint64 reached) {
            done = reached;
            options.progress(done, sourceInfo->size);
            return !stop.stop_requested();
        });
        // The rest, or all when it could not do that, goes through here.
        const std::optional<FileInfo> there = target.stat(part->file, true, error);
        if (!there)
            return Result::Failed;
        if (there->size < done)
            done = before;
        part->size = done;
        writer = target.write(part->file, FileSystem::Open::Continue, done, error);
        reader = writer ? source.read(from, done, error) : nullptr;
        if (!reader)
            return Result::Failed;
        reader->expectedEnd = sourceInfo->size;
    }

    const auto keep = [&] {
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
        FileError none;
        if (!inPlace)
            target.remove(part->file, false, &none);
        part.reset();
        *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "The file was changed while it was read.")};
        return Result::Failed;
    }
    keep(); // All of it, for the case that what follows fails.

    // Not everyone who may write a file may do this, and the content is there.
    const auto permissions = targetInfo ? targetInfo->permissions : sourceInfo->permissions;
    target.keepAttributes(part->file, inPlace ? std::nullopt : permissions, options.keepTimes ? sourceInfo->modified : std::nullopt);
    if (!inPlace && !putInPlace(target, error))
        return !targetInfo && error->kind == FileError::Kind::Exists ? Result::Exists : Result::Failed;
    part.reset();
    return Result::Done;
}

// A file of its own: another transfer may have the same target, and what an
// earlier one has left there is not for this one to go on with.
std::unique_ptr<FileWriter> FileCopy::begin(FileSystem& target, FileError* error)
{
    const QByteArray name = to.name();
    qsizetype size = std::min(name.size(), longestName);
    while (size < name.size() && size > 0 && (uchar(name[size]) & 0xC0) == 0x80)
        --size; // Not in the middle of a character.
    const FilePath first = to.parent().child(name.first(size) + ".filepart");
    for (FilePath file = first;;) {
        if (auto writer = target.write(file, FileSystem::Open::New, 0, error)) {
            part = {file, 0, sourceInfo->size, sourceInfo->modified};
            return writer;
        }
        const auto free = error->kind == FileError::Kind::Exists ? freeName(target, first, error) : std::nullopt;
        if (!free)
            return {};
        file = *free;
    }
}

bool replaceExisting(FileSystem& files, const FilePath& from, const FilePath& to, FileError* error)
{
    if (files.rename(from, to, true, error))
        return true;
    if (error->kind != FileError::Kind::Unsupported)
        return false;
    const std::optional<FilePath> aside = freeName(files, to, error);
    if (!aside || !files.rename(to, *aside, false, error))
        return false;
    FileError none;
    if (!files.rename(from, to, false, error)) {
        files.rename(*aside, to, false, &none);
        return false;
    }
    return files.remove(*aside, false, error);
}

bool FileCopy::putInPlace(FileSystem& target, FileError* error)
{
    return targetInfo ? replaceExisting(target, part->file, to, error)
                      : target.rename(part->file, to, false, error);
}

} // namespace muxora
