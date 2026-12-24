#pragma once

#include "file_place.hpp"

#include <functional>

namespace muxora {

// Files for other programs, which fetch them once they are let go or pasted
// there: those of a server need not be copied before that.
struct OfferedFiles {
    std::shared_ptr<FilePlace> place;
    FilePath folder;
    QList<FileInfo> files; // Of it, as it was listed.
    QString type; // The same as this program says it to itself.
    QByteArray data;
    std::function<void(const QString&)> failed; // On any thread.
};

// Until the mouse button is let go.
void dragFiles(OfferedFiles files);
void filesToClipboard(OfferedFiles files);

} // namespace muxora
