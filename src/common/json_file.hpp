#pragma once

#include <QByteArray>
#include <QJsonValue>
#include <QString>

namespace muxora {

// A file of the user's, in JSON with comments. One that does not exist has no
// bytes and an undefined value.
struct JsonFile {
    QByteArray bytes;
    QString text;
    QJsonValue value{QJsonValue::Undefined};

    // False with an error when it cannot be read or is not valid; the bytes
    // are there as far as they could be read.
    [[nodiscard]] bool read(const QString& path, QString* error);
    // Replaces the file as a whole, and makes its directory when needed.
    [[nodiscard]] static bool write(const QString& path, const QByteArray& bytes, QString* error);

    static constexpr qint64 maximumBytes = 1024 * 1024;
};

} // namespace muxora
