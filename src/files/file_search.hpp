#pragma once

#include "file_system.hpp"

#include <functional>
#include <optional>
#include <stop_token>

namespace muxora {

// Goes through everything below `directory`, but not through links. Tells the
// path of each from there, to hear whether to go into it when it is a folder,
// and when a folder is through. Returns how many
// folders may not be read, and nothing when it is stopped or `directory`
// itself cannot be read.
std::optional<quint64> searchFiles(FileSystem& files, const FilePath& directory,
                                   const std::function<bool(const QByteArray& path, const FileInfo& info)>& take,
                                   const std::function<void()>& folderDone, const std::stop_token& stop, FileError* error);

} // namespace muxora
