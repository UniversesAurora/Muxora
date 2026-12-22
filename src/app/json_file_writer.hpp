// SPDX-License-Identifier: MIT
#pragma once

#include <QJsonObject>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <optional>

namespace muxora {

// Writes one JSON file, replacing it only once the new contents are complete.
class JsonFileWriter final : public QObject {
    Q_OBJECT
public:
    explicit JsonFileWriter(QString path, QObject* parent = nullptr);

    // Encodes and writes on a worker thread. Contents that arrive while an
    // earlier write is running replace any still waiting: only the newest
    // matter. Destroying the writer finishes what is waiting.
    void writeLater(QJsonObject contents);
    // Returns once the contents are on disk; nothing older can follow them.
    [[nodiscard]] bool writeNow(const QJsonObject& contents);

signals:
    // A writeLater() failed.
    void failed(const QString& error);

private:
    void writeWaiting();
    [[nodiscard]] QString write(const QJsonObject& contents) const;

    const QString path_;
    QMutex mutex_;
    std::optional<QJsonObject> waiting_;
    bool writing_ = false;
    QThreadPool thread_; // Last: its destructor waits for writeWaiting().
};

} // namespace muxora
