#include "sftp_files.hpp"

#include "shell_files.hpp"

#include <algorithm>
#include <deque>
#include <fcntl.h>

#include <libssh/sftp.h>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

// What OpenSSH's sftp uses, and every server takes.
constexpr quint32 blockSize = 32 * 1024;
constexpr int blocksUnderWay = 64;
// Of all files. The answers must fit into the window that libssh gives the
// server, or else it could wait for us to read while we wait for it to do so.
constexpr int readsUnderWay = blocksUnderWay - 1;

struct FreeAttributes {
    void operator()(sftp_attributes attributes) const { sftp_attributes_free(attributes); }
};
using Attributes = std::unique_ptr<sftp_attributes_struct, FreeAttributes>;

struct FreeString {
    void operator()(char* text) const { ssh_string_free_char(text); }
};
using String = std::unique_ptr<char, FreeString>;

FileInfo info(const sftp_attributes_struct& from)
{
    FileInfo result;
    result.name = from.name;
    result.hidden = result.name.startsWith('.');
    switch (from.type) {
    case SSH_FILEXFER_TYPE_DIRECTORY: result.kind = FileInfo::Kind::Directory; break;
    case SSH_FILEXFER_TYPE_SYMLINK: result.kind = FileInfo::Kind::Link; break;
    case SSH_FILEXFER_TYPE_SPECIAL: result.kind = FileInfo::Kind::Other; break;
    }
    result.size = from.size;
    if (from.flags & SSH_FILEXFER_ATTR_ACMODTIME)
        result.modified = from.mtime;
    if (from.flags & SSH_FILEXFER_ATTR_PERMISSIONS)
        result.permissions = from.permissions & 07777;
    if (from.flags & SSH_FILEXFER_ATTR_UIDGID) {
        result.user = from.uid;
        result.group = from.gid;
    }
    result.userName = QString::fromUtf8(from.owner);
    result.groupName = QString::fromUtf8(from.group);
    return result;
}

} // namespace

FileSession::FileSession(std::shared_ptr<SshConnection> server)
    : connection(std::move(server))
{
    const ssh_session ssh = connection->session();
    socket = Socket::Handle(ssh_get_fd(ssh));
    const long seconds = waitSeconds;
    ssh_options_set(ssh, SSH_OPTIONS_TIMEOUT, &seconds);
    ssh_set_blocking(ssh, 1);
}

bool FileSession::disconnected(FileError* error)
{
    if (!ssh_is_connected(connection->session()))
        abort();
    if (!late())
        return false;
    *error = {FileError::Kind::Lost, QCoreApplication::translate("Muxora", "The connection to %1 was lost.").arg(connection->name())};
    return true;
}

void FileSession::idle(ssh_channel channel)
{
    {
        const std::scoped_lock lock(mutex);
        if (thisTurn != lastTurn)
            return;
        ++lastTurn;
    }
    const Turn turn(*this, std::adopt_lock);
    // Something to send keeps routers from forgetting the connection.
    const ssh_session ssh = connection->session();
    if (!lost && (ssh_send_ignore(ssh, "") != SSH_OK || (channel && ssh_channel_poll(channel, 0) < 0) || !ssh_is_connected(ssh)))
        abort();
}

struct SftpFiles::Session : FileSession {
    using FileSession::FileSession;

    ~Session()
    {
        if (sftp)
            sftp_free(sftp); // With the channel.
    }

    // Why the call that ready() was for has failed. Always false.
    bool failed(FileError* error)
    {
        if (ssh_channel_is_closed(sftp->channel) || ssh_channel_is_eof(sftp->channel))
            abort();
        if (disconnected(error))
            return false;
        switch (sftp_get_error(sftp)) {
        case SSH_FX_NO_SUCH_FILE:
        case SSH_FX_NO_SUCH_PATH:
            *error = {FileError::Kind::NotFound, QCoreApplication::translate("Muxora", "It does not exist.")};
            break;
        case SSH_FX_PERMISSION_DENIED:
        case SSH_FX_WRITE_PROTECT:
            *error = {FileError::Kind::Denied, QCoreApplication::translate("Muxora", "The server does not permit it.")};
            break;
        case SSH_FX_FILE_ALREADY_EXISTS:
            *error = exists();
            break;
        case SSH_FX_OP_UNSUPPORTED:
            *error = unsupported();
            break;
        default:
            *error = {FileError::Kind::Other, connection->lastError()};
        }
        return false;
    }

    // For requests with a yes or no.
    bool ask(const std::function<int()>& request, FileError* error)
    {
        const Turn turn(*this);
        return (ready() && request() == SSH_OK) || failed(error);
    }

    [[nodiscard]] bool supports(const char* extension) const { return sftp_extension_supported(sftp, extension, "1"); }

    sftp_session sftp = nullptr;
    int reads = 0; // Under way, of all files.
    bool commands = false; // Commands on the connection see the same files.
    std::atomic<bool> copies = true; // By a command, as far as it is known.
};

namespace {

using Session = SftpFiles::Session;

// Open on the server.
class Handle {
public:
    Handle(std::shared_ptr<Session> session, sftp_file file)
        : session(std::move(session)), file(file)
    {
        sftp_file_set_blocking(file);
    }
    ~Handle()
    {
        if (file)
            close();
    }
    Handle(const Handle&) = delete;

    bool close()
    {
        const Session::Turn turn(*session);
        const bool there = session->ready();
        return sftp_close(std::exchange(file, nullptr)) == SSH_OK && there; // Frees it in any case.
    }

    std::optional<FileInfo> info(FileError* error)
    {
        const Session::Turn turn(*session);
        const Attributes attributes(session->ready() ? sftp_fstat(file) : nullptr);
        if (attributes)
            return muxora::info(*attributes);
        session->failed(error);
        return {};
    }

    const std::shared_ptr<Session> session;
    sftp_file file;
};

class Reader final : public FileReader {
public:
    Reader(std::shared_ptr<Session> session, sftp_file file, quint64 from)
        : handle_(std::move(session), file), next_(from), read_(from)
    {
    }
    ~Reader() override
    {
        const Session::Turn turn(*handle_.session);
        forget();
    }

    std::optional<FileInfo> info(FileError* error) override { return handle_.info(error); }

    qint64 read(std::span<char> to, FileError* error) override
    {
        if (taken_ == block_.size()) {
            if (!nextBlock(error))
                return -1;
            taken_ = 0;
        }
        const size_t size = std::min(to.size(), size_t(block_.size() - taken_));
        std::copy_n(block_.cbegin() + taken_, size, to.begin());
        taken_ += qsizetype(size);
        return qint64(size);
    }

private:
    struct Request {
        sftp_aio aio;
        quint32 size;
    };

    bool nextBlock(FileError* error)
    {
        Session& session = *handle_.session;
        const Session::Turn turn(session);
        // More with each block, so that a small file takes few.
        for (size_t added = 0; added < 2 && requests_.size() < blocksUnderWay && !end_
                               && (!expectedEnd || next_ < *expectedEnd) && (session.reads < readsUnderWay || requests_.empty()); ++added) {
            sftp_seek64(handle_.file, next_);
            sftp_aio aio = nullptr;
            const ssize_t size = session.ready() ? sftp_aio_begin_read(handle_.file, blockSize, &aio) : SSH_ERROR;
            if (size < 0)
                return session.failed(error);
            requests_.push_back({aio, quint32(size)});
            ++session.reads;
            next_ += quint64(size);
        }
        if (requests_.empty()) {
            block_.clear();
            return true;
        }
        Request request = requests_.front();
        block_.resize(request.size);
        session.started.start();
        const ssize_t size = sftp_aio_wait_read(&request.aio, block_.data(), size_t(block_.size()));
        requests_.pop_front();
        --session.reads;
        if (size < 0) {
            block_.clear();
            return session.failed(error);
        }
        block_.truncate(size);
        read_ += quint64(size);
        if (size < request.size) {
            // The end, or a server that gives less than it was asked for: then
            // the others would leave a gap.
            forget();
            next_ = read_;
            end_ = size == 0;
        }
        return true;
    }

    // libssh keeps answers that nobody takes.
    void forget()
    {
        QByteArray nowhere(blockSize, Qt::Uninitialized);
        for (Request& request : requests_)
            sftp_aio_wait_read(&request.aio, nowhere.data(), size_t(nowhere.size()));
        handle_.session->reads -= int(requests_.size());
        requests_.clear();
    }

    Handle handle_;
    std::deque<Request> requests_;
    quint64 next_; // To ask for.
    quint64 read_; // By the server.
    bool end_ = false;
    QByteArray block_;
    qsizetype taken_ = 0; // Of the block.
};

class Writer final : public FileWriter {
public:
    Writer(std::shared_ptr<Session> session, sftp_file file, quint64 from)
        : handle_(std::move(session), file), written_(from)
    {
        sftp_seek64(file, from);
    }
    ~Writer() override
    {
        const Session::Turn turn(*handle_.session);
        while (!requests_.empty())
            takeAnswer();
    }

    std::optional<FileInfo> info(FileError* error) override { return handle_.info(error); }
    [[nodiscard]] quint64 written() const override { return written_; }

    bool write(std::span<const char> from, FileError* error) override
    {
        while (!from.empty()) {
            Session& session = *handle_.session;
            const Session::Turn turn(session);
            if (requests_.size() == blocksUnderWay && !takeAnswer())
                return session.failed(error);
            session.connection->fitSendBuffer();
            const size_t size = std::min(from.size(), size_t(blockSize));
            sftp_aio aio = nullptr;
            const ssize_t sent = session.ready() ? sftp_aio_begin_write(handle_.file, from.data(), size, &aio) : SSH_ERROR;
            if (sent >= 0)
                requests_.push_back(aio);
            if (sent < 0 || session.late())
                return session.failed(error);
            from = from.subspan(size_t(sent));
        }
        return true;
    }

    bool finish(FileError* error) override
    {
        while (!requests_.empty()) {
            const Session::Turn turn(*handle_.session);
            if (!takeAnswer())
                return handle_.session->failed(error);
        }
        if (handle_.close())
            return true;
        const Session::Turn turn(*handle_.session);
        return handle_.session->failed(error);
    }

private:
    bool takeAnswer()
    {
        handle_.session->started.start();
        const ssize_t size = sftp_aio_wait_write(&requests_.front());
        requests_.pop_front();
        whole_ = whole_ && size >= 0;
        if (whole_)
            written_ += quint64(size);
        return size >= 0;
    }

    Handle handle_;
    std::deque<sftp_aio> requests_;
    bool whole_ = true; // So far.
    quint64 written_;
};

} // namespace

std::shared_ptr<SftpFiles> SftpFiles::open(std::shared_ptr<SshConnection> connection, const QString& command, FileError* error)
{
    const auto session = std::make_shared<Session>(std::move(connection));
    const ssh_session ssh = session->connection->session();
    const ssh_channel channel = ssh_channel_new(ssh);
    if (ssh_channel_open_session(channel) != SSH_OK
        || (command.isEmpty() ? ssh_channel_request_sftp(channel) : ssh_channel_request_exec(channel, command.toUtf8().constData())) != SSH_OK) {
        *error = {ssh_is_connected(ssh) ? FileError::Kind::Unsupported : FileError::Kind::Lost,
                  QCoreApplication::translate("Muxora", "The server does not give access to files: %1").arg(session->connection->lastError())};
        ssh_channel_free(channel);
        return nullptr;
    }
    session->sftp = sftp_new_channel(ssh, channel);
    if (sftp_init(session->sftp) != SSH_OK) {
        *error = {ssh_is_connected(ssh) ? FileError::Kind::Unsupported : FileError::Kind::Lost,
                  QCoreApplication::translate("Muxora", "The server does not give access to files: %1").arg(session->connection->lastError())};
        return nullptr;
    }
    session->copies = session->commands = command.isEmpty(); // Or else as another user.
    return std::shared_ptr<SftpFiles>(new SftpFiles(session));
}

SftpFiles::~SftpFiles() = default;

SftpFiles::SftpFiles(std::shared_ptr<Session> session)
    : SshFiles(session, session->sftp->channel), session_(std::move(session))
{
}

std::optional<FilePath> SftpFiles::home(FileError* error)
{
    return resolve({"."}, error);
}

std::optional<FilePath> SftpFiles::resolve(const FilePath& path, FileError* error)
{
    const Session::Turn turn(*session_);
    const String result(session_->ready() ? sftp_canonicalize_path(session_->sftp, path.bytes.constData()) : nullptr);
    if (result)
        return FilePath{result.get()};
    session_->failed(error);
    return {};
}

bool SftpFiles::list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error)
{
    sftp_dir opened = nullptr;
    {
        const Session::Turn turn(*session_);
        opened = session_->ready() ? sftp_opendir(session_->sftp, directory.bytes.constData()) : nullptr;
        if (!opened)
            return session_->failed(error);
    }
    const auto close = [this](sftp_dir directory) {
        const Session::Turn turn(*session_);
        session_->ready();
        sftp_closedir(directory);
    };
    const std::unique_ptr<sftp_dir_struct, decltype(close)> closing(opened, close);
    for (bool more = true; more;) {
        QList<FileInfo> part;
        {
            const Session::Turn turn(*session_);
            bool ready = session_->ready();
            do { // All of one answer.
                const Attributes attributes(ready ? sftp_readdir(session_->sftp, opened) : nullptr);
                if (!attributes) {
                    more = false;
                    break;
                }
                // A server could lead out of the directory with its names.
                const QByteArrayView name(attributes->name);
                if (!name.isEmpty() && name != "." && name != ".." && !name.contains('/'))
                    part.append(info(*attributes));
            } while (opened->buffer);
            if (!more && !sftp_dir_eof(opened))
                return session_->failed(error);
        }
        if (!part.isEmpty() && !take(std::move(part)))
            break;
    }
    return true;
}

std::optional<FileInfo> SftpFiles::stat(const FilePath& path, bool follow, FileError* error)
{
    const auto ask = [&](auto function) -> std::optional<FileInfo> {
        const Session::Turn turn(*session_);
        const Attributes attributes(session_->ready() ? function(session_->sftp, path.bytes.constData()) : nullptr);
        if (attributes)
            return info(*attributes);
        session_->failed(error);
        return {};
    };
    std::optional<FileInfo> result = ask(follow ? sftp_stat : sftp_lstat);
    if (!result)
        return {};
    result->name = path.name();
    if (result->kind == FileInfo::Kind::Link) {
        const std::optional<FileInfo> target = ask(sftp_stat); // Without one it leads nowhere.
        result->leadsToDirectory = target && target->kind == FileInfo::Kind::Directory;
        if (session_->lost)
            return {};
    }
    return result;
}

std::optional<FilePath> SftpFiles::linkTarget(const FilePath& link, FileError* error)
{
    const Session::Turn turn(*session_);
    const String target(session_->ready() ? sftp_readlink(session_->sftp, link.bytes.constData()) : nullptr);
    if (target)
        return FilePath{target.get()};
    session_->failed(error);
    return {};
}

std::unique_ptr<FileReader> SftpFiles::read(const FilePath& file, quint64 from, FileError* error)
{
    const Session::Turn turn(*session_);
    const sftp_file opened = session_->ready() ? sftp_open(session_->sftp, file.bytes.constData(), O_RDONLY, 0) : nullptr;
    if (opened)
        return std::make_unique<Reader>(session_, opened, from);
    session_->failed(error);
    return nullptr;
}

std::unique_ptr<FileWriter> SftpFiles::write(const FilePath& file, Open open, quint64 from, FileError* error)
{
    if (open == Open::Continue) {
        sftp_attributes_struct size{};
        size.flags = SSH_FILEXFER_ATTR_SIZE;
        size.size = from;
        if (!session_->ask([&] { return sftp_setstat(session_->sftp, file.bytes.constData(), &size); }, error))
            return nullptr;
    }
    const int flags = O_WRONLY | (open == Open::New ? O_CREAT | O_EXCL : open == Open::Replace ? O_CREAT | O_TRUNC : 0);
    // The server takes away what its umask says.
    const Session::Turn turn(*session_);
    const sftp_file opened = session_->ready() ? sftp_open(session_->sftp, file.bytes.constData(), flags, 0666) : nullptr;
    if (opened)
        return std::make_unique<Writer>(session_, opened, from);
    session_->failed(error);
    // SFTP 3 has no code for it.
    if (error->kind == FileError::Kind::Other && open == Open::New
        && Attributes(session_->ready() ? sftp_lstat(session_->sftp, file.bytes.constData()) : nullptr))
        *error = Session::exists();
    return nullptr;
}

// There is an extension for it, copy-data, but libssh has no call for that.
bool SftpFiles::copy(const FilePath& from, const FilePath& to, quint64 at, quint64 size, const std::function<bool(quint64)>& reached)
{
    bool any = false;
    const bool all = session_->copies && copyByCommand(session_, from, to, at, size, [&](quint64 done) {
        any = true;
        return reached(done);
    });
    if (!any)
        session_->copies = false;
    return all;
}

bool SftpFiles::makeDirectory(const FilePath& path, FileError* error)
{
    if (session_->ask([&] { return sftp_mkdir(session_->sftp, path.bytes.constData(), 0777); }, error))
        return true;
    FileError none;
    if (error->kind == FileError::Kind::Other && stat(path, false, &none))
        *error = Session::exists();
    return false;
}

bool SftpFiles::makeLink(const FilePath& link, const FilePath& target, FileError* error)
{
    return session_->ask([&] { return sftp_symlink(session_->sftp, target.bytes.constData(), link.bytes.constData()); }, error);
}

bool SftpFiles::rename(const FilePath& from, const FilePath& to, bool replace, FileError* error)
{
    // libssh asks for the replacing kind whenever the server has it.
    const bool replaces = session_->supports("posix-rename@openssh.com");
    if (replace && !replaces) {
        *error = Session::unsupported();
        return false;
    }
    if (!replace) {
        if (stat(to, false, error)) {
            *error = Session::exists();
            return false;
        }
        if (error->kind != FileError::Kind::NotFound)
            return false;
    }
    return session_->ask([&] { return sftp_rename(session_->sftp, from.bytes.constData(), to.bytes.constData()); }, error);
}

bool SftpFiles::remove(const FilePath& path, bool directory, FileError* error)
{
    return session_->ask([&] { return (directory ? sftp_rmdir : sftp_unlink)(session_->sftp, path.bytes.constData()); }, error);
}

bool SftpFiles::setPermissions(const FilePath& path, quint32 permissions, FileError* error)
{
    return session_->ask([&] { return sftp_chmod(session_->sftp, path.bytes.constData(), mode_t(permissions)); }, error);
}

void SftpFiles::keepAttributes(const FilePath& path, std::optional<quint32> permissions, std::optional<qint64> modified)
{
    if (permissions && modified) {
        sftp_attributes_struct attributes{};
        attributes.flags = SSH_FILEXFER_ATTR_PERMISSIONS | SSH_FILEXFER_ATTR_ACMODTIME;
        attributes.permissions = *permissions;
        attributes.atime = attributes.mtime = quint32(*modified);
        FileError ignored;
        if (session_->ask([&] { return sftp_setstat(session_->sftp, path.bytes.constData(), &attributes); }, &ignored))
            return;
    }
    FileSystem::keepAttributes(path, permissions, modified);
}

bool SftpFiles::setModified(const FilePath& path, qint64 seconds, FileError* error)
{
    sftp_attributes_struct times{};
    times.flags = SSH_FILEXFER_ATTR_ACMODTIME;
    times.atime = times.mtime = quint32(seconds);
    return session_->ask([&] { return sftp_setstat(session_->sftp, path.bytes.constData(), &times); }, error);
}

bool SftpFiles::setOwner(const FilePath& path, const QString& user, const QString& group, FileError* error)
{
    // Both go together, and only as numbers.
    const auto current = stat(path, true, error);
    if (!current)
        return false;
    bool known = true;
    const auto id = [&](const QString& text, std::optional<quint32> before) {
        bool number = before.has_value();
        const quint32 value = text.isEmpty() ? before.value_or(0) : text.toUInt(&number);
        known = known && number;
        return value;
    };
    const uid_t uid = id(user, current->user);
    const gid_t gid = id(group, current->group);
    if (!known) {
        *error = {FileError::Kind::Unsupported, QCoreApplication::translate("Muxora", "SFTP needs a numeric user or group ID.")};
        return false;
    }
    return session_->ask([&] { return sftp_chown(session_->sftp, path.bytes.constData(), uid, gid); }, error);
}

std::optional<QByteArray> SftpFiles::checksum(const FilePath& file, Checksum algorithm, const std::stop_token& stop, FileError* error)
{
    if (session_->commands)
        return checksumByCommand(session_, file, algorithm, stop, error);
    *error = Session::unsupported();
    return {};
}

std::optional<quint64> SftpFiles::freeSpace(const FilePath& directory, FileError* error)
{
    if (!sftp_extension_supported(session_->sftp, "statvfs@openssh.com", "2")) {
        *error = Session::unsupported();
        return {};
    }
    const Session::Turn turn(*session_);
    const std::unique_ptr<sftp_statvfs_struct, decltype(&sftp_statvfs_free)> space(
        session_->ready() ? sftp_statvfs(session_->sftp, directory.bytes.constData()) : nullptr, sftp_statvfs_free);
    if (space)
        return space->f_bavail * space->f_frsize;
    session_->failed(error);
    return {};
}

} // namespace muxora
