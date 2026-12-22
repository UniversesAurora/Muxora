// SPDX-License-Identifier: MIT
#include "json_file_writer.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMutexLocker>
#include <QSaveFile>
#include <utility>

namespace muxora {

JsonFileWriter::JsonFileWriter(QString path, QObject* parent) : QObject(parent), path_(std::move(path))
{
    thread_.setMaxThreadCount(1);
}

void JsonFileWriter::writeLater(QJsonObject contents)
{
    const QMutexLocker lock(&mutex_);
    waiting_ = std::move(contents);
    if (std::exchange(writing_, true)) return;
    thread_.start([this] { writeWaiting(); });
}

bool JsonFileWriter::writeNow(const QJsonObject& contents)
{
    {
        const QMutexLocker lock(&mutex_);
        waiting_.reset();
    }
    thread_.waitForDone();
    return write(contents).isEmpty();
}

void JsonFileWriter::writeWaiting()
{
    for (;;) {
        std::optional<QJsonObject> contents;
        {
            const QMutexLocker lock(&mutex_);
            contents = std::exchange(waiting_, std::nullopt);
            if (!contents) { writing_ = false; return; }
        }
        if (const auto error = write(*contents); !error.isEmpty()) emit failed(error);
    }
}

QString JsonFileWriter::write(const QJsonObject& contents) const
{
    QDir().mkpath(QFileInfo(path_).path());
    QSaveFile file(path_);
    if (!file.open(QIODevice::WriteOnly)) return file.errorString();
    file.write(QJsonDocument(contents).toJson(QJsonDocument::Compact));
    return file.commit() ? QString() : file.errorString(); // Reports a failed write too.
}

} // namespace muxora
