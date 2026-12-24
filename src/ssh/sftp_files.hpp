#pragma once

#include "files/file_system.hpp"
#include "ssh_connection.hpp"

namespace muxora {

// The files of a server, through a connection of its own.
class SftpFiles final : public FileSystem {
public:
    // Takes a connection that nobody else uses, and that no loop serves.
    // `command`: what to run there instead of the usual server program.
    [[nodiscard]] static std::shared_ptr<SftpFiles> open(std::shared_ptr<SshConnection> connection,
                                                         const QString& command, FileError* error);
    ~SftpFiles() override;

    // Whether it can still be used.
    [[nodiscard]] bool lost() const;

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
    void keepAttributes(const FilePath& path, std::optional<quint32> permissions, std::optional<qint64> modified) override;
    std::optional<quint64> freeSpace(const FilePath& directory, FileError* error) override;
    void abort() override;
    void idle() override;

    struct Session; // libssh's, and whose turn it is.

private:
    explicit SftpFiles(std::shared_ptr<Session> session) : session_(std::move(session)) {}
    const std::shared_ptr<Session> session_; // Files that are open hold it too.
};

} // namespace muxora
