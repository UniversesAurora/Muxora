#include "json_file.hpp"

#include "save_file.hpp"

#include <jsonc/jsonc.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringDecoder>

namespace muxora {

bool JsonFile::read(const QString& path, QString* error)
{
    *this = {};
    if (!QFileInfo::exists(path))
        return true;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return false;
    }
    bytes = file.read(maximumBytes + 1);
    if (bytes.size() > maximumBytes) {
        *error = QCoreApplication::translate("Muxora", "The configuration file exceeds the 1 MiB limit.");
        return false;
    }
    QStringDecoder decode(QStringDecoder::Utf8);
    text = decode(bytes);
    if (decode.hasError()) {
        *error = QCoreApplication::translate("Muxora", "The configuration file is not UTF-8 text.");
        return false;
    }
    const auto parsed = jsonc::parse(text);
    if (!parsed.ok()) {
        *error = QCoreApplication::translate("Muxora", "Invalid JSON at line %1, column %2.")
                     .arg(parsed.errorLine)
                     .arg(parsed.errorColumn);
        return false;
    }
    value = parsed.value;
    return true;
}

bool JsonFile::write(const QString& path, const QByteArray& bytes, QString* error)
{
    if (bytes.size() > maximumBytes) {
        *error = QCoreApplication::translate("Muxora", "The configuration file exceeds the 1 MiB limit.");
        return false;
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        *error = QCoreApplication::translate("Muxora", "Cannot create the user configuration directory.");
        return false;
    }
    const QString problem = saveFile(path, bytes);
    if (!problem.isEmpty())
        *error = problem;
    return problem.isEmpty();
}

} // namespace muxora
