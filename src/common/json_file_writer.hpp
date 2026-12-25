#pragma once

#include <QJsonObject>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <functional>
#include <variant>

namespace muxora {

// Writes or removes one JSON file, replacing it only once the new contents are
// complete.
class JsonFileWriter final : public QObject {
    Q_OBJECT
public:
    explicit JsonFileWriter(QString path, QObject* parent = nullptr);

    // Encodes and writes on a worker thread. An action that arrives while an
    // earlier one is running replaces any still waiting: only the newest
    // matters. Destroying the writer finishes what is waiting.
    void writeLater(QJsonObject contents);
    void writeLater(std::function<QJsonObject()> contents);
    void removeLater();

    // Returns once the contents are on disk; nothing older can follow them.
    [[nodiscard]] bool writeNow(const QJsonObject& contents);
    void finish(); // What is waiting.

    [[nodiscard]] QString lastError() const; // Of the last action, empty if it worked.

signals:
    // A writeLater() or removeLater() failed.
    void failed(const QString& error);

private:
    struct Remove {};
    using Producer = std::function<QJsonObject()>;
    using Action = std::variant<std::monostate, Producer, Remove>;

    void schedule(Action action);
    void runWaiting();
    [[nodiscard]] QString write(const QJsonObject& contents) const;
    [[nodiscard]] QString remove() const;
    [[nodiscard]] bool remember(const QString& error);

    const QString path_;
    mutable QMutex mutex_;
    Action waiting_;
    QString lastError_;
    bool running_ = false;
    QThreadPool thread_; // Last: its destructor waits for runWaiting().
};

} // namespace muxora
