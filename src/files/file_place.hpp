#pragma once

#include "file_system.hpp"

#include <stop_token>

namespace muxora {

// This computer, or a server that may have to be connected first.
class FilePlace {
public:
    virtual ~FilePlace() = default;
    // Finds it again after a restart.
    [[nodiscard]] virtual QString id() const = 0;
    [[nodiscard]] virtual bool isServer() const = 0;
    // For the user to read and type.
    [[nodiscard]] virtual QString text(const FilePath& path) const { return path.text(); }
    [[nodiscard]] virtual FilePath path(const QString& text) const { return {text.toUtf8()}; }

    // To look at and change files. Waits, as long as the login takes.
    virtual std::shared_ptr<FileSystem> open(const std::stop_token& stop, FileError* error) = 0;
    // For one that moves a lot, so that the others need not wait for it.
    virtual std::shared_ptr<FileSystem> openForTransfer(const std::stop_token& stop, FileError* error) { return open(stop, error); }
};

} // namespace muxora
