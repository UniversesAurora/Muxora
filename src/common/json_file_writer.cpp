#include "json_file_writer.hpp"

#include "save_file.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QMutexLocker>
#include <utility>

namespace muxora {

JsonFileWriter::JsonFileWriter(QString path, QObject* parent)
    : QObject(parent)
    , path_(std::move(path))
{
    thread_.setMaxThreadCount(1);
}

void JsonFileWriter::writeLater(QJsonObject contents)
{
    writeLater([contents = std::move(contents)] { return contents; });
}

void JsonFileWriter::writeLater(std::function<QJsonObject()> contents)
{
    schedule(std::move(contents));
}

void JsonFileWriter::removeLater()
{
    schedule(Remove{});
}

void JsonFileWriter::schedule(Action action)
{
    const QMutexLocker lock(&mutex_);
    waiting_ = std::move(action);
    if (std::exchange(running_, true))
        return;
    thread_.start([this] { runWaiting(); });
}

bool JsonFileWriter::writeNow(const QJsonObject& contents)
{
    {
        const QMutexLocker lock(&mutex_);
        waiting_ = {};
    }
    thread_.waitForDone();
    return remember(write(contents));
}

void JsonFileWriter::finish()
{
    thread_.waitForDone();
}

QString JsonFileWriter::lastError() const
{
    const QMutexLocker lock(&mutex_);
    return lastError_;
}

void JsonFileWriter::runWaiting()
{
    for (;;) {
        Action action;
        {
            const QMutexLocker lock(&mutex_);
            action = std::exchange(waiting_, {});
            if (std::holds_alternative<std::monostate>(action)) {
                running_ = false;
                return;
            }
        }
        const QString error = std::holds_alternative<Producer>(action)
            ? write(std::get<Producer>(action)())
            : remove();
        if (!remember(error))
            emit failed(error);
    }
}

QString JsonFileWriter::write(const QJsonObject& contents) const
{
    return saveFile(path_, QJsonDocument(contents).toJson(QJsonDocument::Compact));
}

QString JsonFileWriter::remove() const
{
    QFile file(path_);
    return !file.exists() || file.remove() ? QString() : file.errorString();
}

bool JsonFileWriter::remember(const QString& error)
{
    const QMutexLocker lock(&mutex_);
    lastError_ = error;
    return error.isEmpty();
}

} // namespace muxora
