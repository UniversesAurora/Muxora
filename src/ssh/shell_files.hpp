#pragma once

#include "sftp_files.hpp"

namespace muxora {

// See FileSystem::copy.
bool copyByCommand(const std::shared_ptr<FileSession>& session, const FilePath& from, const FilePath& to, quint64 at, quint64 size,
                   const std::function<bool(quint64)>& reached);
// As FileSystem::checksum.
std::optional<QByteArray> checksumByCommand(const std::shared_ptr<FileSession>& session, const FilePath& file,
                                            FileSystem::Checksum algorithm, const std::stop_token& stop, FileError* error);

class ShellFiles final : public SshFiles, public std::enable_shared_from_this<ShellFiles> {
public:
    static std::shared_ptr<ShellFiles> open(std::shared_ptr<SshConnection> connection, FileError* error);

    std::optional<FilePath> home(FileError* error) override;
    std::optional<FilePath> resolve(const FilePath& path, FileError* error) override;
    bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) override;
    std::optional<FileInfo> stat(const FilePath& path, bool follow, FileError* error) override;
    std::optional<FilePath> linkTarget(const FilePath& link, FileError* error) override;
    std::unique_ptr<FileReader> read(const FilePath& file, quint64 from, FileError* error) override;
    std::unique_ptr<FileWriter> write(const FilePath& file, Open open, quint64 from, FileError* error) override;
    bool copy(const FilePath& from, const FilePath& to, quint64 at, quint64 size, const std::function<bool(quint64)>& reached) override
    {
        return copyByCommand(state_, from, to, at, size, reached);
    }
    bool makeDirectory(const FilePath& path, FileError* error) override;
    bool makeLink(const FilePath& link, const FilePath& target, FileError* error) override;
    bool rename(const FilePath& from, const FilePath& to, bool replace, FileError* error) override;
    bool remove(const FilePath& path, bool directory, FileError* error) override;
    bool setPermissions(const FilePath& path, quint32 permissions, FileError* error) override;
    bool setOwner(const FilePath& path, const QString& user, const QString& group, FileError* error) override;
    bool setModified(const FilePath& path, qint64 seconds, FileError* error) override;
    std::optional<QByteArray> checksum(const FilePath& file, Checksum algorithm, const std::stop_token& stop, FileError* error) override
    {
        return checksumByCommand(state_, file, algorithm, stop, error);
    }
    std::optional<quint64> freeSpace(const FilePath& directory, FileError* error) override;

private:
    using SshFiles::SshFiles;
    QByteArray metadata_;
    bool gnuFind_ = false;
};

} // namespace muxora
