#include "local_files.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStorageInfo>
#include <chrono>
#include <filesystem>
#ifdef Q_OS_WIN
#include "platform/windows/file_attributes.hpp"
#endif

namespace muxora {
namespace {

namespace fs = std::filesystem;
using namespace Qt::StringLiterals;
using Kind = FileInfo::Kind;
using Error = FileError::Kind;

fs::path disk(const FilePath& path)
{
#ifdef Q_OS_WIN
    QString name = LocalFiles::native(path);
    if (name.size() >= 248 && QDir::isAbsolutePath(name)) // Longer ones only work like this.
        name = name.startsWith(u"\\\\"_s) ? u"\\\\?\\UNC\\"_s + name.mid(2) : u"\\\\?\\"_s + name;
    return name.toStdWString();
#else
    return path.bytes.toStdString();
#endif
}

bool result(std::error_code code, FileError* error)
{
    if (!code)
        return true;
    Error kind = Error::Other;
    if (code == std::errc::no_such_file_or_directory || code == std::errc::not_a_directory)
        kind = Error::NotFound;
    else if (code == std::errc::file_exists)
        kind = Error::Exists;
    else if (code == std::errc::permission_denied || code == std::errc::operation_not_permitted)
        kind = Error::Denied;
    else if (code == std::errc::no_space_on_device)
        kind = Error::Full;
    else if (code == std::errc::operation_not_supported || code == std::errc::not_supported || code == std::errc::cross_device_link)
        kind = Error::Unsupported;
#ifdef Q_OS_WIN
    if (code.category() == std::system_category() && code.value() == 1314) // ERROR_PRIVILEGE_NOT_HELD
        kind = Error::Denied;
#endif
    *error = {kind, QString::fromLocal8Bit(code.message().c_str())};
    return false;
}

void failed(QFile& file, FileError* error, bool exclusive = false)
{
    std::error_code code;
    const auto status = fs::symlink_status(disk(LocalFiles::path(file.fileName())), code);
    if (exclusive && fs::exists(status))
        code = std::make_error_code(std::errc::file_exists);
    else if (file.error() == QFile::PermissionsError || (file.error() == QFile::OpenError && fs::exists(status)))
        code = std::make_error_code(std::errc::permission_denied);
    else if (file.error() == QFile::ResourceError
             || (file.error() == QFile::WriteError && QStorageInfo(file.fileName()).bytesAvailable() == 0))
        code = std::make_error_code(std::errc::no_space_on_device);
    result(code ? code : std::make_error_code(std::errc::io_error), error);
    error->text = file.errorString();
}

FileInfo opened(QFile& file)
{
    FileInfo info{LocalFiles::path(file.fileName()).name()};
    info.size = quint64(file.size());
    info.modified = file.fileTime(QFile::FileModificationTime).toSecsSinceEpoch();
    return info;
}

// Windows gives all of it together with the list, except for links.
FileInfo describe(const fs::directory_entry& entry, bool follow, std::error_code& code)
{
#ifdef Q_OS_WIN
    FileInfo info{QString::fromStdWString(entry.path().filename().native()).toUtf8()};
#else
    FileInfo info{QByteArray::fromStdString(entry.path().filename().native())};
#endif
    const fs::file_status status = follow ? entry.status(code) : entry.symlink_status(code);
    if (!code && !fs::exists(status))
        code = std::make_error_code(std::errc::no_such_file_or_directory);
    if (code)
        return info;
    std::error_code unknown; // Such as for a file that vanishes meanwhile.
    if (fs::is_directory(status))
        info.kind = Kind::Directory;
    else if (fs::is_regular_file(status))
        info.size = entry.file_size(unknown);
#ifdef Q_OS_WIN
    else if (status.type() == fs::file_type::junction)
        info.kind = Kind::Link;
#endif
    else
        info.kind = fs::is_symlink(status) ? Kind::Link : Kind::Other;
    if (const auto time = entry.last_write_time(unknown); !unknown)
        info.modified = floor<std::chrono::seconds>(std::chrono::clock_cast<std::chrono::system_clock>(time)).time_since_epoch().count();
#ifndef Q_OS_WIN
    const QFileInfo owned(QFile::decodeName(entry.path().c_str()));
    info.permissions = quint32(status.permissions()) & 07777;
    info.user = owned.ownerId();
    info.group = owned.groupId();
    info.userName = owned.owner();
    info.groupName = owned.group();
    info.hidden = owned.isHidden();
#endif
    return info;
}

class Reader final : public FileReader {
public:
    QFile file;
    qint64 read(std::span<char> to, FileError* error) override
    {
        const auto count = file.read(to.data(), qint64(to.size()));
        if (count < 0)
            failed(file, error);
        return count;
    }
    std::optional<FileInfo> info(FileError*) override { return opened(file); }
};

class Writer final : public FileWriter {
public:
    explicit Writer(quint64 from) : written_(from) {}
    QFile file;
    bool write(std::span<const char> from, FileError* error) override
    {
        while (!from.empty()) {
            const auto count = file.write(from.data(), qint64(from.size()));
            if (count <= 0) {
                failed(file, error);
                return false;
            }
            written_ += quint64(count);
            from = from.subspan(size_t(count));
        }
        return true;
    }
    std::optional<FileInfo> info(FileError*) override { return opened(file); }
    bool finish(FileError* error) override
    {
        file.close();
        if (file.error() == QFile::NoError)
            return true;
        failed(file, error);
        return false;
    }
    quint64 written() const override { return written_; }

private:
    quint64 written_;
};

} // namespace

FilePath LocalFiles::path(const QString& name)
{
    QString path = QDir::fromNativeSeparators(name);
#ifdef Q_OS_WIN
    if (path.size() > 1 && path[1] == u':')
        path.prepend(u'/');
#endif
    while (path.size() > 1 && path.endsWith(u'/'))
        path.chop(1);
    return {path.toUtf8()};
}

QString LocalFiles::native(const FilePath& path)
{
    QString name = path.text();
#ifdef Q_OS_WIN
    if (name.size() > 2 && name[0] == u'/' && name[2] == u':')
        name.remove(0, 1);
    if (name.size() == 2 && name[1] == u':')
        name += u'/'; // Without it, it is where some program is on that drive.
#endif
    return QDir::toNativeSeparators(name);
}

FilePath LocalFiles::root(const FilePath& path)
{
    if (!hasDrives || path.bytes == "/")
        return {"/"};
    qsizetype end = path.bytes.indexOf('/', path.bytes.startsWith("//") ? 2 : 1);
    if (end > 0 && path.bytes.startsWith("//")) // The computer, then the folder.
        end = path.bytes.indexOf('/', end + 1);
    return {end < 0 ? path.bytes : path.bytes.first(end)};
}

QByteArray LocalFiles::nameFor(const QByteArray& name) const
{
#ifdef Q_OS_WIN
    static const QRegularExpression device(u"^(con|prn|aux|nul|com[0-9¹²³]|lpt[0-9¹²³])(\\.|$)"_s, QRegularExpression::CaseInsensitiveOption);
    const auto escaped = [](char character) { return '%' + QByteArray(1, character).toHex().toUpper(); };
    const bool text = name.isValidUtf8();
    QByteArray result;
    for (const char character : name) {
        if (uchar(character) < 32 || (!text && uchar(character) > 126) || strchr("<>:\"/\\|?*", character))
            result += escaped(character);
        else
            result += character;
    }
    if (result.endsWith('.') || result.endsWith(' '))
        result.replace(result.size() - 1, 1, escaped(result.back()));
    if (device.match(QString::fromUtf8(result)).hasMatch())
        result.replace(0, 1, escaped(result.front()));
    return result;
#else
    return name;
#endif
}

std::optional<FilePath> LocalFiles::home(FileError*)
{
    return path(QDir::homePath());
}

std::optional<FilePath> LocalFiles::resolve(const FilePath& file, FileError* error)
{
    if (hasDrives && file.bytes == "/")
        return file;
    const auto canonical = QFileInfo(native(file)).canonicalFilePath();
    if (!canonical.isEmpty())
        return path(canonical);
    std::error_code code;
    std::ignore = fs::canonical(disk(file), code);
    result(code ? code : std::make_error_code(std::errc::io_error), error);
    return {};
}

bool LocalFiles::list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error)
{
    QList<FileInfo> batch;
    if (hasDrives && directory.bytes == "/") {
        for (const auto& drive : QDir::drives())
            batch.append(FileInfo{path(drive.path()).name(), Kind::Directory});
        take(std::move(batch));
        return true;
    }
    // QDirListing does not tell an error from the end.
#ifdef Q_OS_WIN
    const auto hidden = windows::hiddenNames(disk(directory));
#endif
    std::error_code code;
    for (fs::directory_iterator it(disk(directory), code); !code && it != fs::directory_iterator(); it.increment(code)) {
        std::error_code unknown; // Its name is still worth showing.
        batch.append(describe(*it, false, unknown));
#ifdef Q_OS_WIN
        batch.last().hidden = hidden.contains(it->path().filename().native());
#endif
        if (batch.size() == 512 && !take(std::exchange(batch, {})))
            return true;
    }
    if (!code && !batch.isEmpty())
        take(std::move(batch));
    return result(code, error);
}

std::optional<FileInfo> LocalFiles::stat(const FilePath& file, bool follow, FileError* error)
{
    if (hasDrives && file.bytes == "/")
        return FileInfo{{}, Kind::Directory};
    std::error_code code;
    const fs::directory_entry entry(disk(file), code);
    if (!result(code, error))
        return {};
    FileInfo info = describe(entry, follow, code);
    if (!result(code, error))
        return {};
    info.name = file.name();
    info.leadsToDirectory = info.kind == Kind::Link && fs::is_directory(disk(file), code);
    return info;
}

std::optional<FilePath> LocalFiles::linkTarget(const FilePath& link, FileError* error)
{
    std::error_code code;
    const auto target = fs::read_symlink(disk(link), code);
    if (!result(code, error))
        return {};
    return path(QFileInfo(target).filePath());
}

std::unique_ptr<FileReader> LocalFiles::read(const FilePath& file, quint64 from, FileError* error)
{
    auto reader = std::make_unique<Reader>();
    reader->file.setFileName(native(file));
    if (!reader->file.open(QIODevice::ReadOnly) || (from && !reader->file.seek(qint64(from)))) {
        failed(reader->file, error);
        return {};
    }
    return reader;
}

std::unique_ptr<FileWriter> LocalFiles::write(const FilePath& file, Open open, quint64 from, FileError* error)
{
    auto writer = std::make_unique<Writer>(from);
    auto& out = writer->file;
    out.setFileName(native(file));
    auto mode = QIODevice::WriteOnly | QIODevice::Unbuffered;
    if (open == Open::New)
        mode |= QIODevice::NewOnly;
    if (open == Open::Continue)
        mode |= QIODevice::ExistingOnly | QIODevice::ReadOnly; // WriteOnly implies Truncate.
    if (!out.open(mode) || (open == Open::Continue && (!out.resize(qint64(from)) || !out.seek(qint64(from))))) {
        failed(out, error, open == Open::New);
        return {};
    }
    return writer;
}

bool LocalFiles::makeDirectory(const FilePath& file, FileError* error)
{
    std::error_code code;
    if (!fs::create_directory(disk(file), code) && !code)
        code = std::make_error_code(std::errc::file_exists);
    return result(code, error);
}

bool LocalFiles::makeLink(const FilePath& link, const FilePath& target, FileError* error)
{
    std::error_code code;
    if (QFileInfo(QFileInfo(native(link)).dir(), native(target)).isDir())
        fs::create_directory_symlink(disk(target), disk(link), code);
    else
        fs::create_symlink(disk(target), disk(link), code);
    return result(code, error);
}

bool LocalFiles::rename(const FilePath& from, const FilePath& to, bool replace, FileError* error)
{
    // Both ways would copy the file, for as long as that takes.
    if (from.parent() != to.parent() && QStorageInfo(native(from.parent())) != QStorageInfo(native(to.parent())))
        return result(std::make_error_code(std::errc::cross_device_link), error);
    if (replace) {
        std::error_code code;
        fs::rename(disk(from), disk(to), code);
        return result(code, error);
    }
    QFile file(native(from));
    if (file.rename(native(to)))
        return true;
    if (QFileInfo::exists(native(to)))
        return result(std::make_error_code(std::errc::file_exists), error);
    failed(file, error);
    return false;
}

bool LocalFiles::remove(const FilePath& file, bool directory, FileError* error)
{
    const auto info = stat(file, false, error);
    if (!info)
        return false;
    if (directory != (info->kind == Kind::Directory))
        return result(std::make_error_code(directory ? std::errc::not_a_directory : std::errc::is_a_directory), error);
    std::error_code code;
    if (!fs::remove(disk(file), code) && !code)
        code = std::make_error_code(std::errc::no_such_file_or_directory);
    return result(code, error);
}

bool LocalFiles::setPermissions(const FilePath& file, quint32 permissions, FileError* error)
{
#ifdef Q_OS_WIN
    Q_UNUSED(file)
    Q_UNUSED(permissions)
    return result(std::make_error_code(std::errc::operation_not_supported), error);
#else
    std::error_code code;
    fs::permissions(disk(file), fs::perms(permissions), code);
    return result(code, error);
#endif
}

bool LocalFiles::setModified(const FilePath& file, qint64 seconds, FileError* error)
{
    using namespace std::chrono;
    std::error_code code;
    fs::last_write_time(disk(file), clock_cast<file_clock>(sys_seconds{std::chrono::seconds(seconds)}), code);
    return result(code, error);
}

std::optional<QByteArray> LocalFiles::checksum(const FilePath& file, Checksum algorithm, const std::stop_token& stop, FileError* error)
{
    QFile input(native(file));
    if (!input.open(QIODevice::ReadOnly)) {
        failed(input, error);
        return {};
    }
    QCryptographicHash hash(algorithm);
    QByteArray part(256 * 1024, Qt::Uninitialized);
    while (!stop.stop_requested()) {
        const qint64 count = input.read(part.data(), part.size());
        if (count < 0) {
            failed(input, error);
            return {};
        }
        if (count == 0)
            return hash.result().toHex();
        hash.addData(QByteArrayView(part).first(count));
    }
    return {};
}

QByteArray LocalFiles::nameKey(const QByteArray& name) const
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return QString::fromUtf8(name).toCaseFolded().toUtf8();
#else
    return name;
#endif
}

bool LocalFiles::trash(const FilePath& path, FileError* error)
{
    QFile file(native(path));
    if (file.moveToTrash())
        return true;
    failed(file, error);
    return false;
}

std::optional<quint64> LocalFiles::freeSpace(const FilePath& directory, FileError* error)
{
    std::error_code code;
    const auto space = fs::space(disk(directory), code);
    if (!result(code, error))
        return {};
    return space.available;
}

} // namespace muxora
