#include "shell_files.hpp"

#include <QDateTime>
#include <QRegularExpression>
#include <QTimeZone>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

using Error = FileError::Kind;
constexpr int block = 64 * 1024;

// One word for the shell, whatever is in it.
QByteArray word(QByteArray bytes)
{
    return '\'' + bytes.replace("'", "'\\''") + '\'';
}

// Nor does a command take it for an option.
QByteArray quote(const FilePath& path)
{
    return word(path.bytes.startsWith('-') ? "./" + path.bytes : path.bytes);
}

class Command {
public:
    explicit Command(std::shared_ptr<FileSession> state) : state_(std::move(state)) {}
    Command(const Command&) = delete;
    ~Command()
    {
        if (channel_) {
            const FileSession::Turn turn(*state_);
            ssh_remove_channel_callbacks(channel_, &callbacks_);
            ssh_channel_free(channel_);
        }
    }

    bool start(const QByteArray& script, FileError* error)
    {
        const FileSession::Turn turn(*state_);
        if (script.contains('\0')) {
            *error = FileSession::unsupported();
            return false;
        }
        if (!state_->ready())
            return failed(error);
        channel_ = ssh_channel_new(state_->connection->session());
        if (!channel_)
            return failed(error);
        callbacks_.userdata = this;
        callbacks_.channel_data_function = [](ssh_session, ssh_channel, void* data, uint32_t size, int diagnostic, void* self) {
            if (!diagnostic)
                return 0;
            auto& text = static_cast<Command*>(self)->message_;
            text.append(static_cast<char*>(data), std::min<qsizetype>(size, block - text.size()));
            return int(size);
        };
        ssh_callbacks_init(&callbacks_);
        ssh_set_channel_callbacks(channel_, &callbacks_);
        // The shell of the user may be another one, such as zsh, which splits no
        // variables.
        const QByteArray command = "exec sh -c " + word("unalias -a 2>/dev/null\nexport LC_ALL=C TZ=UTC0; unset CDPATH BLOCK_SIZE LS_BLOCK_SIZE\n" + script);
        return (ssh_channel_open_session(channel_) == SSH_OK && ssh_channel_request_exec(channel_, command.constData()) == SSH_OK)
            || failed(error);
    }

    // For longer than a network gets when a command works without a word.
    int receive(std::span<char> bytes, FileError* error, const std::stop_token& stop = {}, bool works = false)
    {
        for (;;) {
            const FileSession::Turn turn(*state_);
            if (!state_->ready()) {
                failed(error);
                return -1;
            }
            const int n = ssh_channel_read_timeout(channel_, bytes.data(), uint32_t(std::min<size_t>(bytes.size(), block)),
                                                   0, works ? 200 : int(FileSession::waitSeconds * 1000));
            if (n > 0)
                return n;
            if (works && !ssh_channel_is_eof(channel_) && !ssh_channel_is_closed(channel_) && ssh_is_connected(state_->connection->session())) {
                if (!stop.stop_requested())
                    continue;
                *error = {};
                return -1;
            }
            uint32_t status = 0;
            if (n < 0 || ssh_channel_get_exit_state(channel_, &status, nullptr, nullptr) != SSH_OK) {
                failed(error);
                return -1;
            }
            return exitStatus(status, error);
        }
    }

    bool run(const QByteArray& script, FileError* error, QByteArray* output = nullptr)
    {
        if (!start(script, error))
            return false;
        char bytes[4096];
        for (;;) {
            const int n = receive(bytes, error);
            if (n <= 0)
                return n == 0;
            if (!output || output->size() + n > block) {
                *error = FileSession::unsupported();
                return false;
            }
            output->append(bytes, n);
        }
    }

    bool endInput(FileError* error)
    {
        const FileSession::Turn turn(*state_);
        return (state_->ready() && ssh_channel_send_eof(channel_) == SSH_OK) || failed(error);
    }

    bool opened(const QByteArray& script, FileError* error)
    {
        char mark[1]{};
        if (!start(script, error) || receive(mark, error) < 0)
            return false;
        if (mark[0] == '.')
            return true;
        *error = FileSession::unsupported();
        return false;
    }

protected:
    int exitStatus(uint32_t status, FileError* error)
    {
        if (!status)
            return 0;
        const QByteArray reason = message_.trimmed();
        const QByteArray lower = reason.toLower();
        if (status == 73 || lower.endsWith("file exists") || lower.endsWith("cannot overwrite existing file"))
            *error = FileSession::exists();
        else if (status == 127 || lower.contains("invalid option") || lower.startsWith("usage:") || lower.endsWith("not supported"))
            *error = FileSession::unsupported();
        else if (lower.endsWith("no such file or directory") || lower.endsWith("nonexistent directory"))
            *error = {Error::NotFound, QCoreApplication::translate("Muxora", "It does not exist.")};
        else if (status == 77 || lower.endsWith("permission denied") || lower.endsWith("operation not permitted")
                 || lower.endsWith("read-only file system"))
            *error = {Error::Denied, QCoreApplication::translate("Muxora", "The server does not permit it.")};
        else
            *error = {lower.endsWith("no space left on device") ? Error::Full : Error::Other,
                      reason.isEmpty() ? QCoreApplication::translate("Muxora", "The command failed (exit code %1).").arg(status)
                                       : QString::fromUtf8(reason)};
        return -1;
    }

    bool failed(FileError* error)
    {
        if (!state_->disconnected(error))
            *error = {Error::Other, message_.isEmpty() ? state_->connection->lastError() : QString::fromUtf8(message_).trimmed()};
        return false;
    }

    const std::shared_ptr<FileSession> state_;
    ssh_channel channel_ = nullptr;
    ssh_channel_callbacks_struct callbacks_{};
    QByteArray message_;
};

class Stream final : public FileReader, public FileWriter, public Command {
public:
    Stream(std::shared_ptr<ShellFiles> files, const std::shared_ptr<FileSession>& state, FilePath path, quint64 from)
        : Command(state), files_(std::move(files)), path_(std::move(path)), sent_(from), confirmed_(from) {}

    std::optional<FileInfo> info(FileError* error) override { return files_->stat(path_, true, error); }
    qint64 read(std::span<char> to, FileError* error) override { return receive(to, error); }
    quint64 written() const override { return confirmed_; }

    bool write(std::span<const char> from, FileError* error) override
    {
        while (!from.empty()) {
            const FileSession::Turn turn(*state_);
            if (!state_->ready())
                return failed(error);
            state_->connection->fitSendBuffer();
            const int n = ssh_channel_write(channel_, from.data(), uint32_t(std::min<size_t>(from.size(), block)));
            if (n <= 0 || state_->late())
                return failed(error);
            sent_ += quint64(n);
            from = from.subspan(size_t(n));
            char bytes[1024];
            for (int count; (count = ssh_channel_read_nonblocking(channel_, bytes, sizeof(bytes), 0)) > 0;) {
                if (!acknowledge(bytes, count)) {
                    *error = FileSession::unsupported();
                    return false;
                }
            }
        }
        return true;
    }

    bool finish(FileError* error) override
    {
        if (!endInput(error))
            return false;
        char bytes[1024];
        for (;;) {
            const int n = receive(bytes, error);
            if (n < 0)
                return false;
            if (n == 0 && confirmed_ == sent_ && answers_.isEmpty())
                return true;
            if (!n || !acknowledge(bytes, n)) {
                *error = FileSession::unsupported();
                return false;
            }
        }
    }

private:
    bool acknowledge(const char* bytes, int count)
    {
        answers_.append(bytes, count);
        for (qsizetype end; (end = answers_.indexOf('\n')) >= 0; answers_.remove(0, end + 1)) {
            bool ok;
            const quint64 size = answers_.first(end).toULongLong(&ok);
            if (!ok || size < confirmed_ || size > sent_)
                return false;
            confirmed_ = size;
        }
        return answers_.size() <= 20; // Decimal quint64.
    }

    const std::shared_ptr<ShellFiles> files_;
    const FilePath path_;
    quint64 sent_;
    quint64 confirmed_;
    QByteArray answers_;
};

// Mode, size, time, uid, gid, target type, then the name verbatim.
std::optional<FileInfo> entry(const QByteArray& record, FileError* error)
{
    FileInfo result;
    auto invalid = [&]() -> std::optional<FileInfo> {
        *error = FileSession::unsupported();
        return {};
    };
    qsizetype pos = 0;
    const auto field = [&]() {
        const auto end = record.indexOf(' ', pos);
        if (end < 0)
            return QByteArray();
        const auto start = std::exchange(pos, end + 1);
        return record.sliced(start, end - start);
    };
    const auto mode = field();
    if (mode.size() < 10)
        return invalid();
    switch (mode[0]) {
    case '-': result.kind = FileInfo::Kind::File; break;
    case 'd': result.kind = FileInfo::Kind::Directory; break;
    case 'l': result.kind = FileInfo::Kind::Link; break;
    default: result.kind = FileInfo::Kind::Other;
    }
    quint32 permissions = 0;
    for (int i = 1; i <= 9; ++i) {
        if (QByteArrayView("rwxst").contains(mode[i]))
            permissions |= 1u << (9 - i);
        if (i % 3 == 0 && QByteArrayView("sStT").contains(mode[i]))
            permissions |= 04000u >> (i / 3 - 1);
    }
    result.permissions = permissions;
    bool ok;
    result.size = field().toULongLong(&ok);
    if (!ok && result.kind != FileInfo::Kind::Other)
        return invalid();
    const auto time = field().split('.').first();
    if (time != "?") {
        result.modified = time.toLongLong(&ok);
        if (!ok)
            return invalid();
    }
    result.user = field().toUInt(&ok);
    if (!ok)
        return invalid();
    result.group = field().toUInt(&ok);
    if (!ok)
        return invalid();
    const auto target = field();
    result.leadsToDirectory = result.kind == FileInfo::Kind::Link && target == "d";
    result.name = record.sliced(pos);
    result.hidden = result.name.startsWith('.');
    if (target.isEmpty() || result.name.isEmpty() || result.name.contains('/'))
        return invalid();
    return result;
}

} // namespace

bool copyByCommand(const std::shared_ptr<FileSession>& session, const FilePath& from, const FilePath& to, quint64 at, quint64 size,
                   const std::function<bool(quint64)>& reached)
{
    constexpr quint64 megabyte = 1024 * 1024;
    constexpr quint64 step = 4; // Megabytes, for each answer, which even a slow disk has to give in time.
    const quint64 begin = at / megabyte / step;
    const quint64 end = (size + step * megabyte - 1) / megabyte / step;
    Command command(session);
    FileError error;
    // Where SFTP shows other paths than the shell, `to` is not there, or another.
    if (!command.start("a=" + quote(from) + "; b=" + quote(to) + "; [ -f \"$a\" ] && [ -f \"$b\" ]" + (at ? "" : " && [ ! -s \"$b\" ]") + " || exit\n"
                       "i=" + QByteArray::number(begin) + "; while [ $i -lt " + QByteArray::number(end) + " ]; do "
                       "dd if=\"$a\" of=\"$b\" bs=1048576 count=" + QByteArray::number(step) + " skip=$((i * " + QByteArray::number(step)
                       + ")) seek=$((i * " + QByteArray::number(step) + ")) conv=notrunc 2>/dev/null || exit; i=$((i + 1)); printf .; done", &error)
        || !command.endInput(&error)) // Some servers run SFTP whatever they are asked for: it ends then.
        return false;
    char dots[64];
    for (quint64 done = begin; done < end;) {
        const int n = command.receive(dots, &error);
        if (n <= 0 || std::ranges::any_of(dots, dots + n, [](char dot) { return dot != '.'; }))
            return false;
        done += quint64(n);
        if (!reached(std::min(done * step * megabyte, size)))
            return false;
    }
    return true;
}

std::optional<QByteArray> checksumByCommand(const std::shared_ptr<FileSession>& session, const FilePath& file,
                                            FileSystem::Checksum algorithm, const std::stop_token& stop, FileError* error)
{
    const QByteArray name = [algorithm] {
        switch (algorithm) {
        case QCryptographicHash::Md5: return "md5";
        case QCryptographicHash::Sha1: return "sha1";
        case QCryptographicHash::Sha256: return "sha256";
        case QCryptographicHash::Sha512: return "sha512";
        default: Q_UNREACHABLE();
        }
    }();
    // Of Linux, of BSD and of macOS. The name of the file would change how they
    // write the answer.
    const QByteArray script = "p=" + quote(file) + "; [ ! -d \"$p\" ] || { echo Is a directory >&2; exit 1; }; exec <\"$p\" || exit\n"
        "command -v " + name + "sum >/dev/null && exec " + name + "sum\n"
        "command -v " + name + " >/dev/null && exec " + name + " -q\n"
        "exec openssl dgst -" + name + " -r";
    Command command(session);
    // A server may run SFTP whatever it is asked for, which ends without input.
    if (!command.start(script, error) || !command.endInput(error)) {
        if (error->kind != Error::Lost)
            *error = FileSession::unsupported();
        return {};
    }
    QByteArray output;
    char bytes[512];
    while (const int n = command.receive(bytes, error, stop, true)) {
        if (n < 0)
            return {};
        output.append(bytes, n);
        if (output.size() > block)
            break;
    }
    static const QRegularExpression answer(u"\\A([0-9A-Fa-f]+)(\\s+\\*?(-|stdin))?\\s*\\z"_s);
    const auto match = answer.match(QString::fromLatin1(output));
    if (match.hasMatch() && match.capturedLength(1) == 2 * QCryptographicHash::hashLength(algorithm))
        return match.captured(1).toLatin1().toLower();
    *error = FileSession::unsupported();
    return {};
}

std::shared_ptr<ShellFiles> ShellFiles::open(std::shared_ptr<SshConnection> connection, FileError* error)
{
    auto files = std::shared_ptr<ShellFiles>(new ShellFiles(std::make_shared<FileSession>(std::move(connection))));
    QByteArray answer;
    if (!Command(files->state_).run(
            "for tool in cat dd ls; do command -v $tool >/dev/null || exit 127; done\n"
            "if stat -c '%A %s %Y %u %g' . >/dev/null 2>&1; then printf c; "
            "elif stat -f '%Sp %z %m %u %g' . >/dev/null 2>&1; then printf f; "
            "else ls -ldn . >/dev/null || exit 127; printf l; fi\n"
            "if find . -maxdepth 0 -printf '' >/dev/null 2>&1; then printf +; fi", error, &answer))
        return nullptr;
    files->gnuFind_ = answer.endsWith('+');
    if (files->gnuFind_)
        answer.chop(1);
    if (answer == "c")
        files->metadata_ = "stat $follow -c '%A %s %Y %u %g'";
    else if (answer == "f")
        files->metadata_ = "stat $follow -f '%Sp %z %m %u %g'";
    else if (answer == "l")
        files->metadata_ = "legacy() { row=$(ls -ldn $follow \"$1\") || exit; set -f; set -- $row; "
                           "printf '%s %s ? %s %s' \"$1\" \"$5\" \"$3\" \"$4\"; }; legacy";
    else {
        *error = FileSession::unsupported();
        return nullptr;
    }
    return files;
}

std::optional<FilePath> ShellFiles::home(FileError* error)
{
    return resolve({"."}, error);
}

std::optional<FilePath> ShellFiles::resolve(const FilePath& path, FileError* error)
{
    QByteArray out;
    if (!Command(state_).run("p=" + quote(path) + "; if [ -d \"$p\" ]; then cd -P \"$p\" && pwd -P; else ls -d \"$p\" >/dev/null && readlink -f \"$p\"; fi", error, &out))
        return {};
    out.chop(1);
    return FilePath{out};
}

std::optional<FilePath> ShellFiles::linkTarget(const FilePath& link, FileError* error)
{
    QByteArray out;
    if (!Command(state_).run("readlink " + quote(link), error, &out))
        return {};
    out.chop(1);
    return FilePath{out};
}

bool ShellFiles::list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error)
{
    // Not every shell says why it cannot go there.
    QByteArray script = "p=" + quote(directory) + "; cd -P \"$p\" || { [ ! -d \"$p\" ] || exit 77; ls -d \"$p\"; exit 1; }\n";
    if (gnuFind_)
        script += "find . -mindepth 1 -maxdepth 1 -printf '%M %s %T@ %U %G %Y %f\\0'";
    else
        script += "follow=; [ -r . ] || exit 77\n"
                  "for p in ./* ./.[!.]* ./..?*; do [ -e \"$p\" ] || [ -L \"$p\" ] || continue\n"
                  "m=$(" + metadata_ + " \"$p\") || exit; t=-; if [ -d \"$p\" ]; then t=d; fi\n"
                  "printf '%s %s %s\\0' \"$m\" \"$t\" \"${p#./}\"; done";
    Command command(state_);
    if (!command.start(script, error))
        return false;
    QByteArray pending;
    char bytes[block];
    for (;;) {
        const int n = command.receive(bytes, error);
        if (n < 0)
            return false;
        if (!n && pending.isEmpty())
            return true;
        pending.append(bytes, n);
        QList<FileInfo> part;
        qsizetype start = 0;
        for (qsizetype end; (end = pending.indexOf('\0', start)) >= 0; start = end + 1) {
            auto item = entry(pending.sliced(start, end - start), error);
            if (!item)
                return false;
            if (item->name != "." && item->name != "..")
                part.append(std::move(*item));
        }
        pending.remove(0, start);
        if (!n || pending.size() > block) {
            *error = FileSession::unsupported();
            return false;
        }
        if (!part.isEmpty() && !take(std::move(part)))
            return true;
    }
}

std::optional<FileInfo> ShellFiles::stat(const FilePath& path, bool follow, FileError* error)
{
    QByteArray out;
    const QByteArray script = "p=" + quote(path) + "; follow=" + (follow ? "-L" : "") + "; m=$(" + metadata_
        + " \"$p\") || exit; t=-; if [ -d \"$p\" ]; then t=d; fi; printf '%s %s .' \"$m\" \"$t\"";
    if (!Command(state_).run(script, error, &out))
        return {};
    auto result = entry(out, error);
    if (result)
        result->name = path.name();
    return result;
}

std::unique_ptr<FileReader> ShellFiles::read(const FilePath& file, quint64 from, FileError* error)
{
    auto stream = std::make_unique<Stream>(shared_from_this(), state_, file, from);
    QByteArray script = "exec 0<" + quote(file) + " || exit; printf .; ";
    // Minimal BusyBox lacks tail -c. dd seeks on the shared descriptor,
    // leaving cat to stream everything after the first byte.
    if (from)
        script += "dd bs=1 count=1 skip=" + QByteArray::number(from) + " && ";
    if (!stream->opened(script + "exec cat", error))
        return nullptr;
    return stream;
}

std::unique_ptr<FileWriter> ShellFiles::write(const FilePath& file, Open open, quint64 from, FileError* error)
{
    auto stream = std::make_unique<Stream>(shared_from_this(), state_, file, from);
    QByteArray script = "p=" + quote(file) + '\n';
    if (open == Open::New)
        script += "[ ! -e \"$p\" ] && [ ! -L \"$p\" ] || exit 73; set -C\n";
    if (open == Open::Continue)
        script += "ls -Ld \"$p\" >/dev/null && dd of=\"$p\" bs=1 count=0 seek=" + QByteArray::number(from)
            + " </dev/null || exit; exec 3>>\"$p\" || exit\n";
    else
        script += "exec 3>\"$p\" || exit\n";
    // A channel window confirms receipt by sshd, not a write. Report the size
    // between groups of writes without waiting for a reply from the client.
    // Without notrunc the dd of uutils, which Ubuntu has, empties a file that is
    // open to append when there is nothing to write.
    script += "printf .; set -f; last=" + QByteArray::number(from) + "\n"
              "while :; do msg=$(dd bs=65536 count=128 conv=notrunc 2>&1 >&3) || { printf '%s\\n' \"${msg%%\n*}\" >&2; exit 1; }\n"
              "row=$(ls -ldnL \"$p\") || exit; set -- $row; [ \"$5\" != \"$last\" ] || break\n"
              "last=$5; printf '%s\\n' \"$last\"; done";
    if (!stream->opened(script, error))
        return nullptr;
    return stream;
}

bool ShellFiles::makeDirectory(const FilePath& path, FileError* error)
{
    return Command(state_).run("mkdir " + quote(path), error);
}

bool ShellFiles::makeLink(const FilePath& link, const FilePath& target, FileError* error)
{
    return Command(state_).run("p=" + quote(link) + "; [ ! -e \"$p\" ] && [ ! -L \"$p\" ] || exit 73; ln -s -- "
                               + word(target.bytes) + " \"$p\"", error);
}

bool ShellFiles::rename(const FilePath& from, const FilePath& to, bool replace, FileError* error)
{
    QByteArray script = "a=" + quote(from) + "; b=" + quote(to) + "; ";
    if (replace)
        script += "[ ! -d \"$b\" ] || exit 73; mv -f \"$a\" \"$b\"";
    else
        script += "[ ! -e \"$b\" ] && [ ! -L \"$b\" ] || exit 73; mv -i \"$a\" \"$b\" </dev/null || exit; "
                  "if [ -e \"$a\" ] || [ -L \"$a\" ]; then exit 73; fi";
    return Command(state_).run(script, error);
}

bool ShellFiles::remove(const FilePath& path, bool directory, FileError* error)
{
    return Command(state_).run((directory ? "rmdir " : "rm ") + quote(path), error);
}

bool ShellFiles::setPermissions(const FilePath& path, quint32 permissions, FileError* error)
{
    return Command(state_).run("chmod " + QByteArray::number(permissions, 8) + ' ' + quote(path), error);
}

bool ShellFiles::setOwner(const FilePath& path, const QString& user, const QString& group, FileError* error)
{
    return Command(state_).run("chown -- " + word((group.isEmpty() ? user : user + u':' + group).toUtf8()) + ' ' + quote(path), error);
}

bool ShellFiles::setModified(const FilePath& path, qint64 seconds, FileError* error)
{
    const auto stamp = QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::UTC).toString(QStringLiteral("yyyyMMddHHmm.ss"));
    return Command(state_).run("touch -c -m -t " + stamp.toLatin1() + ' ' + quote(path), error);
}

std::optional<quint64> ShellFiles::freeSpace(const FilePath& directory, FileError* error)
{
    QByteArray out;
    if (!Command(state_).run("df -Pk " + quote(directory), error, &out))
        return {};
    const auto fields = out.trimmed().split('\n').last().simplified().split(' ');
    for (qsizetype i = 4; i < fields.size(); ++i) {
        if (fields[i].endsWith('%')) {
            bool ok;
            const auto available = fields[i - 1].toULongLong(&ok);
            if (ok)
                return available * 1024;
        }
    }
    *error = FileSession::unsupported();
    return {};
}

} // namespace muxora
