#pragma once

#include "file_system.hpp"

namespace muxora {

// Those of this computer.
class LocalFiles : public FileSystem {
public:
    // As the system writes it, and back.
    [[nodiscard]] static FilePath path(const QString& name);
    [[nodiscard]] static QString native(const FilePath& path);

    [[nodiscard]] QByteArray nameFor(const QByteArray& name) const override;

    std::optional<FilePath> home(FileError* error) override;
    std::optional<FilePath> resolve(const FilePath& path, FileError* error) override;
    bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) override;
    std::optional<FileInfo> stat(const FilePath& path, bool follow, FileError* error) override;
    std::optional<FilePath> linkTarget(const FilePath& link, FileError* error) override;
    std::unique_ptr<FileReader> read(const FilePath& file, quint64 from, FileError* error) override;
    std::unique_ptr<FileWriter> write(const FilePath& file, Open open, quint64 from, FileError* error) override;
    bool makeDirectory(const FilePath& path, FileError* error) override;
    bool makeLink(const FilePath& link, const FilePath& target, FileError* error) override;
    bool rename(const FilePath& from, const FilePath& to, bool replace, FileError* error) override;
    bool remove(const FilePath& path, bool directory, FileError* error) override;
    bool setPermissions(const FilePath& path, quint32 permissions, FileError* error) override;
    bool setModified(const FilePath& path, qint64 seconds, FileError* error) override;
    std::optional<quint64> freeSpace(const FilePath& directory, FileError* error) override;
};

} // namespace muxora
