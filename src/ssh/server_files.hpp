#pragma once

#include "files/file_place.hpp"
#include "ssh_target.hpp"

#include <condition_variable>
#include <mutex>

namespace muxora {

class SshFiles;

// The files of a server. Everyone who looks at them shares a connection.
// Transfers get further ones for as long as logging in again needs no answer
// from the user.
class ServerFiles final : public FilePlace {
public:
    struct Server {
        SshTarget target;
        QString command; // See SftpFiles.
        bool operator==(const Server&) const = default;
    };
    struct Questions {
        SshAsk ask;
        SshAsk known; // Answers without the user, or with nothing.
        std::function<void(const QString&)> notice; // On any thread.
    };

    ServerFiles(QString id, Server server, Questions questions);

    // From then on; what is connected stays.
    void setServer(const Server& server);

    [[nodiscard]] QString id() const override { return id_; }
    [[nodiscard]] bool isServer() const override { return true; }
    // The one already open, without connecting when there is none.
    [[nodiscard]] std::shared_ptr<FileSystem> existing();
    std::shared_ptr<FileSystem> open(const std::stop_token& stop, FileError* error) override;
    std::shared_ptr<FileSystem> openForTransfer(const std::stop_token& stop, FileError* error) override;

private:
    struct Attempt {
        bool over = false;
        FileError error;
    };
    std::shared_ptr<SshFiles> connect(const SshAsk& ask, const std::stop_token& stop, FileError* error);

    const QString id_;
    const Questions questions_;
    std::mutex mutex_; // For all that follows.
    std::condition_variable_any changed_;
    Server server_;
    std::weak_ptr<SshFiles> shared_;
    std::shared_ptr<Attempt> attempt_; // To get that one, while there is one.
    bool onlyOne_ = false; // A further one was not to be had.
};

} // namespace muxora
