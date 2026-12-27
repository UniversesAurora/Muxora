#pragma once

#include <QCryptographicHash>
#include <QByteArray>
#include <QList>
#include <QString>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>

namespace muxora {

inline constexpr qint64 sameTime = 2; // Seconds; as exact as FAT is.

// Where something is within one file system, with "/" between the names. The
// bytes are those the file system uses, which need not be UTF-8.
struct FilePath {
    QByteArray bytes;

    [[nodiscard]] QString text() const { return QString::fromUtf8(bytes); } // To show only.
    [[nodiscard]] FilePath child(const QByteArray& name) const;
    [[nodiscard]] FilePath parent() const; // Itself at the top.
    [[nodiscard]] QByteArray name() const;
    // To save and to get back exactly.
    [[nodiscard]] QString encoded() const { return QString::fromLatin1(bytes.toPercentEncoding("/ ")); }
    [[nodiscard]] static FilePath decoded(const QString& text) { return {QByteArray::fromPercentEncoding(text.toLatin1())}; }

    bool operator==(const FilePath&) const = default;
    friend size_t qHash(const FilePath& path, size_t seed = 0) { return qHash(path.bytes, seed); }
};

struct FileInfo {
    enum class Kind { File, Directory, Link, Other };
    QByteArray name;
    Kind kind = Kind::File;
    bool leadsToDirectory = false; // A link that does. Known after stat(), not in a list.
    bool hidden = false; // Told by lists only: as Windows marks files, and elsewhere by the "." of the name.
    quint64 size = 0;
    std::optional<qint64> modified; // Seconds since 1970, UTC.
    std::optional<quint32> permissions; // As chmod has them. None on Windows.
    std::optional<quint32> user;
    std::optional<quint32> group;
    QString userName; // Empty where only the number is known.
    QString groupName;
};

struct FileError {
    enum class Kind { NotFound, Denied, Exists, Unsupported, Full, Lost, Other }; // Lost: the connection.
    Kind kind = Kind::Other;
    QString text; // For the user to read.
};

// The content of a file from some place on, in order.
class FileReader {
public:
    virtual ~FileReader() = default;
    // Nothing is asked for from there on; the caller sees to it that the size
    // is still that.
    std::optional<quint64> expectedEnd;
    // Fills as much as it has, at least one byte. 0 at the end, -1 for an error.
    virtual qint64 read(std::span<char> to, FileError* error) = 0;
    // Of the file that is open, now.
    virtual std::optional<FileInfo> info(FileError* error) = 0;
};

class FileWriter {
public:
    virtual ~FileWriter() = default; // Closes the file, with whatever is in it.
    // May return before the data is there.
    virtual bool write(std::span<const char> from, FileError* error) = 0;
    virtual std::optional<FileInfo> info(FileError* error) = 0;
    // Waits until everything is there and closes the file.
    virtual bool finish(FileError* error) = 0;
    // Up to where the file is there for certain, whatever happened after.
    [[nodiscard]] virtual quint64 written() const = 0;
};

// The files of this computer or of a server. Calls wait for the result, so
// they are for other threads than that of the interface, any number at a time.
class FileSystem {
public:
    enum class Open { New, Replace, Continue }; // New: must not exist. Continue: must exist; from a place on.
    using Checksum = QCryptographicHash::Algorithm; // Of Md5, Sha1, Sha256 and Sha512.

    virtual ~FileSystem() = default;

    // What to call something here that has this name elsewhere.
    [[nodiscard]] virtual QByteArray nameFor(const QByteArray& name) const { return name; }
    // Two names with the same key are the same file here.
    [[nodiscard]] virtual QByteArray nameKey(const QByteArray& name) const { return name; }
    // Where relative paths start.
    virtual std::optional<FilePath> home(FileError* error) = 0;
    // Without "." and "..", links resolved.
    virtual std::optional<FilePath> resolve(const FilePath& path, FileError* error) = 0;
    // In parts, without "." and "..", in no order. Stops when `take` returns false.
    virtual bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) = 0;
    // `follow`: what a link leads to, not the link.
    virtual std::optional<FileInfo> stat(const FilePath& path, bool follow, FileError* error) = 0;
    virtual std::optional<FilePath> linkTarget(const FilePath& link, FileError* error) = 0;

    virtual std::unique_ptr<FileReader> read(const FilePath& file, quint64 from, FileError* error) = 0;
    // `from` only with Continue; what was there after it is gone.
    virtual std::unique_ptr<FileWriter> write(const FilePath& file, Open open, quint64 from, FileError* error) = 0;

    // Fills `to`, which is there, from the same place on, and stops when
    // `reached` returns false. For a server that can do it by itself: what goes
    // through here would travel twice. Returns false when it did not get to
    // the end.
    virtual bool copy(const FilePath&, const FilePath&, quint64 /*at*/, quint64 /*size*/, const std::function<bool(quint64)>& /*reached*/) { return false; }

    virtual bool makeDirectory(const FilePath& path, FileError* error) = 0;
    virtual bool makeLink(const FilePath& link, const FilePath& target, FileError* error) = 0;
    // `replace`: takes the place of a file that is there, at once. Unsupported
    // when it cannot do that.
    virtual bool rename(const FilePath& from, const FilePath& to, bool replace, FileError* error) = 0;
    // A file or a link, or a directory that is empty.
    virtual bool remove(const FilePath& path, bool directory, FileError* error) = 0;
    // To where the user can get it back from, with all that is in it.
    virtual bool trash(const FilePath&, FileError* error)
    {
        *error = {FileError::Kind::Unsupported, {}};
        return false;
    }
    virtual bool setPermissions(const FilePath& path, quint32 permissions, FileError* error) = 0;
    // By name or number; what is empty stays.
    virtual bool setOwner(const FilePath&, const QString&, const QString&, FileError* error)
    {
        *error = {FileError::Kind::Unsupported, {}};
        return false;
    }
    virtual bool setModified(const FilePath& path, qint64 seconds, FileError* error) = 0;
    // In hexadecimal digits. Never by reading a file of a server from here.
    virtual std::optional<QByteArray> checksum(const FilePath&, Checksum, const std::stop_token&, FileError* error)
    {
        *error = {FileError::Kind::Unsupported, {}};
        return {};
    }
    // Both, as far as it may be done.
    virtual void keepAttributes(const FilePath& path, std::optional<quint32> permissions, std::optional<qint64> modified)
    {
        FileError ignored;
        if (permissions)
            setPermissions(path, *permissions, &ignored);
        if (modified)
            setModified(path, *modified, &ignored);
    }
    virtual std::optional<quint64> freeSpace(const FilePath& directory, FileError* error) = 0;

    // Whoever waits gets an error soon, and it is of no use any more.
    virtual void abort() {}
    // To be called every few seconds while nobody uses it, or else a server
    // may think that nobody is there. Does not wait.
    virtual void idle() {}
};

} // namespace muxora
