#pragma once

#include "file_system.hpp"

#include <QJsonArray>
#include <QList>
#include <QString>

namespace muxora {

// One saved folder location, or a pair of left and right folders. A "/" in the
// name groups bookmarks when listed alphabetically.
struct FileBookmark {
    QString name;
    QString place;
    FilePath folder;
    QString otherPlace;
    FilePath otherFolder;

    [[nodiscard]] bool isPaired() const { return !otherPlace.isEmpty(); }
    bool operator==(const FileBookmark&) const = default;

    [[nodiscard]] static QList<FileBookmark> fromJson(const QJsonArray& array);
    [[nodiscard]] static QJsonArray toJson(const QList<FileBookmark>& bookmarks);
};

} // namespace muxora
