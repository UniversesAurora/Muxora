#pragma once

#include "file_place.hpp"

namespace muxora {

// Those of this computer.
class LocalFiles : public FileSystem {
public:
    // As the system writes it, and back.
    [[nodiscard]] static FilePath path(const QString& name);
    [[nodiscard]] static QString native(const FilePath& path);

    // Whether "/" is above the drives, as with a server on Windows.
#ifdef Q_OS_WIN
    static constexpr bool hasDrives = true;
#else
    static constexpr bool hasDrives = false;
#endif
    // The drive or the shared folder with it in it, otherwise "/".
    [[nodiscard]] static FilePath root(const FilePath& path);

    [[nodiscard]] QByteArray nameFor(const QByteArray& name) const override;
    [[nodiscard]] QByteArray nameKey(const QByteArray& name) const override;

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
    std::optional<QByteArray> checksum(const FilePath& file, Checksum algorithm, const std::stop_token& stop, FileError* error) override;
    std::optional<quint64> freeSpace(const FilePath& directory, FileError* error) override;
    bool trash(const FilePath& path, FileError* error) override;
};

class LocalPlace final : public FilePlace {
public:
    static inline const QString localId = QStringLiteral("local");

    [[nodiscard]] QString id() const override { return localId; }
    [[nodiscard]] bool isServer() const override { return false; }
    [[nodiscard]] QString text(const FilePath& path) const override { return LocalFiles::native(path); }
    [[nodiscard]] FilePath path(const QString& text) const override { return LocalFiles::path(text); }
    std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override { return std::make_shared<LocalFiles>(); }
};

} // namespace muxora
