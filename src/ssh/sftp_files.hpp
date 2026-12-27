#pragma once

#include "files/file_system.hpp"
#include "ssh_connection.hpp"

#include <QCoreApplication>
#include <condition_variable>
#include <mutex>

namespace muxora {

struct FileSession {
    explicit FileSession(std::shared_ptr<SshConnection> connection);
    static constexpr long waitSeconds = 15; // For the server, as WinSCP does.
    bool disconnected(FileError* error);
    void idle(ssh_channel channel);

    // One thread at a time, in the order they came: one that moves a large
    // file would otherwise keep all others out.
    class Turn {
    public:
        explicit Turn(FileSession& session)
            : session_(session)
        {
            std::unique_lock lock(session_.mutex);
            const quint64 mine = session_.lastTurn++;
            session_.turns.wait(lock, [&] { return session_.thisTurn == mine; });
        }
        // For one that has the turn already.
        Turn(FileSession& session, std::adopt_lock_t)
            : session_(session)
        {
        }
        ~Turn()
        {
            {
                const std::scoped_lock lock(session_.mutex);
                ++session_.thisTurn;
            }
            session_.turns.notify_all();
        }
        Turn(const Turn&) = delete;

    private:
        FileSession& session_;
    };

    void abort()
    {
        lost = true;
        endSocket(socket);
    }

    // Before each call.
    bool ready()
    {
        started.start();
        return !lost;
    }
    // After a wait that was too long the rest of an answer may still come, or
    // only a part of a request was sent: nothing can follow on that.
    bool late()
    {
        if (started.hasExpired(waitSeconds * 1000))
            abort();
        return lost;
    }

    static FileError exists() { return {FileError::Kind::Exists, QCoreApplication::translate("Muxora", "It exists already.")}; }
    static FileError unsupported()
    {
        return {FileError::Kind::Unsupported, QCoreApplication::translate("Muxora", "The server cannot do that.")};
    }

    std::shared_ptr<SshConnection> connection;
    Socket::Handle socket = Socket::none;
    std::atomic<bool> lost = false;
    QElapsedTimer started;
    std::mutex mutex;
    std::condition_variable turns;
    quint64 thisTurn = 0;
    quint64 lastTurn = 0;
};

// A dedicated connection, shared with open files.
class SshFiles : public FileSystem {
public:
    [[nodiscard]] bool lost() const { return state_->lost; }
    void abort() override { state_->abort(); }
    void idle() override { state_->idle(channel_); }

protected:
    explicit SshFiles(std::shared_ptr<FileSession> state, ssh_channel channel = nullptr)
        : state_(std::move(state)), channel_(channel) {}
    const std::shared_ptr<FileSession> state_;

private:
    ssh_channel channel_;
};

// The files of a server, through a connection of its own.
class SftpFiles final : public SshFiles {
public:
    // Takes a connection that nobody else uses, and that no loop serves.
    // `command`: what to run there instead of the usual server program.
    [[nodiscard]] static std::shared_ptr<SftpFiles> open(std::shared_ptr<SshConnection> connection,
                                                         const QString& command, FileError* error);
    ~SftpFiles() override;

    std::optional<FilePath> home(FileError* error) override;
    std::optional<FilePath> resolve(const FilePath& path, FileError* error) override;
    bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) override;
    std::optional<FileInfo> stat(const FilePath& path, bool follow, FileError* error) override;
    std::optional<FilePath> linkTarget(const FilePath& link, FileError* error) override;
    std::unique_ptr<FileReader> read(const FilePath& file, quint64 from, FileError* error) override;
    std::unique_ptr<FileWriter> write(const FilePath& file, Open open, quint64 from, FileError* error) override;
    bool copy(const FilePath& from, const FilePath& to, quint64 at, quint64 size, const std::function<bool(quint64)>& reached) override;
    bool makeDirectory(const FilePath& path, FileError* error) override;
    bool makeLink(const FilePath& link, const FilePath& target, FileError* error) override;
    bool rename(const FilePath& from, const FilePath& to, bool replace, FileError* error) override;
    bool remove(const FilePath& path, bool directory, FileError* error) override;
    bool setPermissions(const FilePath& path, quint32 permissions, FileError* error) override;
    bool setOwner(const FilePath& path, const QString& user, const QString& group, FileError* error) override;
    bool setModified(const FilePath& path, qint64 seconds, FileError* error) override;
    std::optional<QByteArray> checksum(const FilePath& file, Checksum algorithm, const std::stop_token& stop, FileError* error) override;
    void keepAttributes(const FilePath& path, std::optional<quint32> permissions, std::optional<qint64> modified) override;
    std::optional<quint64> freeSpace(const FilePath& directory, FileError* error) override;

    struct Session; // libssh's, and whose turn it is.

private:
    explicit SftpFiles(std::shared_ptr<Session> session);
    const std::shared_ptr<Session> session_; // Files that are open hold it too.
};

} // namespace muxora
