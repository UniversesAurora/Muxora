#include "file_search.hpp"

namespace muxora {

std::optional<quint64> searchFiles(FileSystem& files, const FilePath& directory,
                                   const std::function<void(const QByteArray& path, const FileInfo& info)>& take,
                                   const std::function<void()>& folderDone, const std::stop_token& stop, FileError* error)
{
    quint64 skipped = 0;
    QByteArrayList folders{QByteArray()}; // From `directory`, the next one last.
    while (!folders.isEmpty()) {
        const QByteArray folder = folders.takeLast();
        const qsizetype waiting = folders.size();
        const bool listed = files.list({folder.isEmpty() ? directory.bytes : directory.child(folder).bytes}, [&](const QList<FileInfo>& entries) {
            for (const FileInfo& info : entries) {
                const QByteArray path = folder.isEmpty() ? info.name : folder + '/' + info.name;
                if (info.kind == FileInfo::Kind::Directory)
                    folders.insert(waiting, path);
                take(path, info);
            }
            return !stop.stop_requested();
        }, error);
        if (stop.stop_requested())
            return {};
        if (!listed) {
            if (folder.isEmpty() || (error->kind != FileError::Kind::Denied && error->kind != FileError::Kind::NotFound))
                return {};
            skipped += error->kind == FileError::Kind::Denied; // The others are gone by now.
        }
        folderDone();
    }
    return skipped;
}

} // namespace muxora
