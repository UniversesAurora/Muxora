#include "file_bookmarks.hpp"

#include <QJsonObject>

using namespace Qt::StringLiterals;

namespace muxora {

QList<FileBookmark> FileBookmark::fromJson(const QJsonArray& array)
{
    QList<FileBookmark> result;
    for (const QJsonValue& value : array) {
        if (!value.isObject())
            continue;
        const QJsonObject object = value.toObject();
        const QString place = object.value(u"place"_s).toString();
        if (place.isEmpty())
            continue;
        FileBookmark item;
        item.name = object.value(u"name"_s).toString().trimmed();
        item.place = place;
        item.folder = FilePath::decoded(object.value(u"folder"_s).toString());
        const QString otherPlace = object.value(u"otherPlace"_s).toString();
        if (!otherPlace.isEmpty()) {
            item.otherPlace = otherPlace;
            item.otherFolder = FilePath::decoded(object.value(u"otherFolder"_s).toString());
        }
        result.append(std::move(item));
    }
    return result;
}

QJsonArray FileBookmark::toJson(const QList<FileBookmark>& bookmarks)
{
    QJsonArray array;
    for (const FileBookmark& item : bookmarks) {
        QJsonObject object{
            {u"name"_s, item.name.trimmed()},
            {u"place"_s, item.place},
            {u"folder"_s, item.folder.encoded()},
        };
        if (item.isPaired()) {
            object.insert(u"otherPlace"_s, item.otherPlace);
            object.insert(u"otherFolder"_s, item.otherFolder.encoded());
        }
        array.append(object);
    }
    return array;
}

} // namespace muxora
