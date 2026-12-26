#include "server_files.hpp"

#include "shell_files.hpp"
#include "ssh_connections.hpp"

namespace muxora {

ServerFiles::ServerFiles(QString id, Server server, Questions questions)
    : id_(std::move(id)), questions_(std::move(questions)), server_(std::move(server))
{
}

void ServerFiles::setServer(const Server& server)
{
    const std::scoped_lock lock(mutex_);
    server_ = server;
}

std::shared_ptr<FileSystem> ServerFiles::existing()
{
    const std::scoped_lock lock(mutex_);
    if (auto files = shared_.lock(); files && !files->lost())
        return files;
    return nullptr;
}

std::shared_ptr<FileSystem> ServerFiles::open(const std::stop_token& stop, FileError* error)
{
    std::unique_lock lock(mutex_);
    for (;;) {
        if (auto files = shared_.lock(); files && !files->lost())
            return files;
        if (!attempt_)
            break;
        const std::shared_ptr<Attempt> attempt = attempt_;
        if (!changed_.wait(lock, stop, [&] { return attempt->over; }))
            return nullptr;
        if (!attempt->error.text.isEmpty()) { // Or else somebody stopped it.
            *error = attempt->error;
            return nullptr;
        }
    }
    const auto attempt = attempt_ = std::make_shared<Attempt>();
    lock.unlock();
    const std::shared_ptr<SshFiles> files = connect(questions_.ask, stop, &attempt->error);
    lock.lock();
    shared_ = files;
    onlyOne_ = false;
    attempt->over = true;
    attempt_.reset();
    changed_.notify_all();
    *error = attempt->error;
    return files;
}

std::shared_ptr<FileSystem> ServerFiles::openForTransfer(const std::stop_token& stop, FileError* error)
{
    bool first = false;
    {
        const std::scoped_lock lock(mutex_);
        first = shared_.expired() && !attempt_;
    }
    std::shared_ptr<FileSystem> shared = open(stop, error);
    {
        const std::scoped_lock lock(mutex_);
        if (!shared || first || onlyOne_)
            return shared;
    }
    FileError none;
    if (std::shared_ptr<FileSystem> own = connect(questions_.known, stop, &none))
        return own;
    const std::scoped_lock lock(mutex_);
    onlyOne_ = !stop.stop_requested();
    return shared;
}

std::shared_ptr<SshFiles> ServerFiles::connect(const SshAsk& ask, const std::stop_token& stop, FileError* error)
{
    Server server;
    {
        const std::scoped_lock lock(mutex_);
        server = server_;
    }
    SshConnection::Login login;
    login.ask = ask;
    login.progress = [](const QString&) {};
    login.notice = questions_.notice;
    login.stop = stop;
    login.forwards = false;
    SshError problem;
    std::shared_ptr<SshConnection> connection = ssh_connections::openAlone(server.target, login, &problem);
    if (connection) {
        auto files = SftpFiles::open(connection, server.command, error);
        if (files || !server.command.isEmpty() || error->kind != FileError::Kind::Unsupported)
            return files;
        FileError ignored;
        auto shell = ShellFiles::open(std::move(connection), &ignored);
        if (shell)
            *error = {};
        return shell;
    }
    *error = {problem.network ? FileError::Kind::Lost : FileError::Kind::Other, problem.text};
    return nullptr;
}

} // namespace muxora
