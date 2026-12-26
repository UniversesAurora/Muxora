#pragma once

#include <lua_runtime/script_runtime.hpp>
#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QPointer>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace muxora {

class HttpService final : public QObject {
    Q_OBJECT
  public:
    static constexpr int maximumConcurrentRequests = 16;
    static constexpr qint64 maximumResponseBytes = 16 * 1024 * 1024;
    static constexpr int defaultTimeoutMs = 30'000;

    explicit HttpService(QObject *parent = nullptr);
    ~HttpService() override;

    void setRuntime(lua_runtime::ScriptRuntime *runtime);
    lua_runtime::ScriptResult invoke(const QString &method, const QVariantList &args);
    void cancel(quint64 jobId);
    void stop();
    void reset();
    [[nodiscard]] int pendingCount() const { return int(requests_.size()); }

  private:
    struct ActiveRequest {
        QNetworkReply *reply = nullptr;
        QTimer *timer = nullptr;
        QByteArray body;
    };

    void readAvailable(quint64 jobId);
    void checkContentLength(quint64 jobId);
    void finishRequest(quint64 jobId);
    void failRequest(quint64 jobId, QString message);
    void disposeRequest(ActiveRequest &active, bool immediateDelete = false);

    QPointer<lua_runtime::ScriptRuntime> runtime_;
    QMetaObject::Connection cancelledConnection_;
    QNetworkAccessManager *manager_ = nullptr;
    QHash<quint64, ActiveRequest> requests_;
};

} // namespace muxora
