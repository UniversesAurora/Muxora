#include "http_service.hpp"

#include "service_arguments.hpp"

#include <QCoreApplication>
#include <QHttpHeaders>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QTimer>
#include <QUrl>

namespace muxora {
namespace {

lua_runtime::ScriptResult failure(QString message) { return {false, {}, std::move(message)}; }

bool validHttpToken(QStringView token) {
    if (token.isEmpty() || token.size() > 128)
        return false;
    for (const QChar ch : token) {
        const ushort c = ch.unicode();
        const bool alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        const bool digit = c >= '0' && c <= '9';
        const bool symbol = QStringView(u"!#$%&'*+-.^_`|~").contains(ch);
        if (!alpha && !digit && !symbol)
            return false;
    }
    return true;
}

bool validHeaderValue(QStringView value) {
    for (const QChar ch : value) {
        const ushort c = ch.unicode();
        if (c == '\r' || c == '\n' || c == '\0')
            return false;
    }
    return true;
}

} // namespace

HttpService::HttpService(QObject *parent) : QObject(parent) {}

HttpService::~HttpService() {
    auto activeRequests = std::exchange(requests_, {});
    for (auto it = activeRequests.begin(); it != activeRequests.end(); ++it)
        disposeRequest(it.value(), true);
    delete std::exchange(manager_, nullptr);
}

void HttpService::setRuntime(lua_runtime::ScriptRuntime *runtime) {
    if (runtime_ == runtime)
        return;
    disconnect(cancelledConnection_);
    reset();
    runtime_ = runtime;
    if (runtime_)
        cancelledConnection_ =
            connect(runtime_, &lua_runtime::ScriptRuntime::hostCallCancelled, this, &HttpService::cancel);
}

void HttpService::disposeRequest(ActiveRequest &active, bool immediateDelete) {
    if (active.timer) {
        active.timer->stop();
        if (immediateDelete)
            delete active.timer;
        else
            active.timer->deleteLater();
        active.timer = nullptr;
    }
    if (active.reply) {
        disconnect(active.reply, nullptr, this, nullptr);
        if (active.reply->isRunning())
            active.reply->abort();
        if (immediateDelete)
            delete active.reply;
        else
            active.reply->deleteLater();
        active.reply = nullptr;
    }
}

lua_runtime::ScriptResult HttpService::invoke(const QString &method, const QVariantList &args) {
    if (method != QStringLiteral("http.request"))
        return failure(QCoreApplication::translate("Muxora", "Unknown script service: %1").arg(method));
    if (!runtime_ || runtime_->currentHostJob() == 0)
        return failure(QCoreApplication::translate("Muxora", "HTTP requests require an active Lua task."));
    if (args.isEmpty())
        return failure(QCoreApplication::translate("Muxora", "HTTP requests require a URL or request descriptor."));

    QVariantMap options;
    if (args[0].metaType().id() == QMetaType::QString) {
        options.insert(QStringLiteral("url"), args[0]);
    } else if (args[0].metaType().id() == QMetaType::QVariantMap) {
        options = args[0].toMap();
    } else {
        return failure(QCoreApplication::translate("Muxora", "HTTP requests require a URL or request descriptor."));
    }

    static const QSet<QString> allowedFields{
        QStringLiteral("method"), QStringLiteral("url"),        QStringLiteral("headers"),
        QStringLiteral("body"),   QStringLiteral("timeout_ms"),
    };
    for (auto it = options.cbegin(); it != options.cend(); ++it)
        if (!allowedFields.contains(it.key()))
            return failure(
                QCoreApplication::translate("Muxora", "Unsupported HTTP request option: %1.").arg(it.key()));

    const QVariant urlValue = options.value(QStringLiteral("url"));
    if (urlValue.metaType().id() != QMetaType::QString)
        return failure(QCoreApplication::translate("Muxora", "HTTP requests require a valid http or https URL."));
    const QUrl url(urlValue.toString(), QUrl::StrictMode);
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || (scheme != QStringLiteral("http") && scheme != QStringLiteral("https")) ||
        url.host().isEmpty())
        return failure(QCoreApplication::translate("Muxora", "HTTP requests require a valid http or https URL."));

    const QVariant methodValue = options.value(QStringLiteral("method"), QStringLiteral("GET"));
    if (methodValue.metaType().id() != QMetaType::QString)
        return failure(QCoreApplication::translate("Muxora", "HTTP method must be a valid token string."));
    const QString verbText = methodValue.toString().trimmed().toUpper();
    if (verbText.size() > 32 || !validHttpToken(verbText))
        return failure(QCoreApplication::translate("Muxora", "HTTP method must be a valid token string."));

    QHttpHeaders headers;
    if (options.contains(QStringLiteral("headers"))) {
        const QVariant headersValue = options.value(QStringLiteral("headers"));
        const bool emptyList =
            headersValue.metaType().id() == QMetaType::QVariantList && headersValue.toList().isEmpty();
        if (!emptyList) {
            if (headersValue.metaType().id() != QMetaType::QVariantMap)
                return failure(QCoreApplication::translate("Muxora", "HTTP headers must be a string-to-string table."));
            const QVariantMap headerMap = headersValue.toMap();
            if (headerMap.size() > 128)
                return failure(QCoreApplication::translate("Muxora", "HTTP request exceeds the header count limit."));
            for (auto it = headerMap.cbegin(); it != headerMap.cend(); ++it) {
                if (it.value().metaType().id() != QMetaType::QString)
                    return failure(
                        QCoreApplication::translate("Muxora", "HTTP headers must be a string-to-string table."));
                const QString value = it.value().toString();
                if (!validHttpToken(it.key()) || !validHeaderValue(value) ||
                    !headers.append(it.key().toUtf8(), value.toUtf8()))
                    return failure(QCoreApplication::translate("Muxora", "Invalid HTTP header: %1.").arg(it.key()));
            }
        }
    }

    QByteArray requestBody;
    const bool hasBody = options.contains(QStringLiteral("body"));
    if (hasBody) {
        const QVariant bodyValue = options.value(QStringLiteral("body"));
        if (bodyValue.metaType().id() != QMetaType::QString)
            return failure(QCoreApplication::translate("Muxora", "HTTP request body must be a string."));
        requestBody = bodyValue.toString().toUtf8();
        if (requestBody.size() > maximumResponseBytes)
            return failure(QCoreApplication::translate("Muxora", "HTTP request body exceeds the 16 MiB limit."));
    }

    const int maximumTimeoutMs = qMax(1, runtime_->limits().hostReplyTimeoutMs);
    int timeoutMs = qMin(defaultTimeoutMs, maximumTimeoutMs);
    if (const QVariant value = options.value(QStringLiteral("timeout_ms")); value.isValid()) {
        const auto timeout = readTimeoutMs(value, maximumTimeoutMs);
        if (!timeout)
            return failure(QCoreApplication::translate("Muxora", "HTTP timeout_ms must be between 1 and %1.")
                               .arg(maximumTimeoutMs));
        timeoutMs = *timeout;
    }

    if (requests_.size() >= maximumConcurrentRequests)
        return failure(QCoreApplication::translate("Muxora", "At most 16 HTTP requests may run at once."));

    if (!manager_)
        manager_ = new QNetworkAccessManager(this);

    QNetworkRequest request(url);
    request.setHeaders(std::move(headers));

    const QByteArray verb = verbText.toLatin1();
    QNetworkReply *reply = nullptr;
    if (verb == QByteArrayLiteral("GET") && !hasBody)
        reply = manager_->get(request);
    else if (verb == QByteArrayLiteral("HEAD") && !hasBody)
        reply = manager_->head(request);
    else if (verb == QByteArrayLiteral("POST"))
        reply = manager_->post(request, requestBody);
    else if (verb == QByteArrayLiteral("PUT"))
        reply = manager_->put(request, requestBody);
    else if (verb == QByteArrayLiteral("DELETE") && !hasBody)
        reply = manager_->deleteResource(request);
    else if (hasBody)
        reply = manager_->sendCustomRequest(request, verb, requestBody);
    else
        reply = manager_->sendCustomRequest(request, verb);

    const quint64 jobId = runtime_->currentHostJob();
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    requests_.insert(jobId, ActiveRequest{reply, timer, {}});

    connect(reply, &QNetworkReply::metaDataChanged, this, [this, jobId] { checkContentLength(jobId); });
    connect(reply, &QNetworkReply::readyRead, this, [this, jobId] { readAvailable(jobId); });
    connect(reply, &QNetworkReply::finished, this, [this, jobId] { finishRequest(jobId); });
    connect(timer, &QTimer::timeout, this, [this, jobId] {
        failRequest(jobId, QCoreApplication::translate("Muxora", "HTTP request timed out."));
    });
    timer->start(timeoutMs);
    return lua_runtime::ScriptResult::deferred();
}

void HttpService::checkContentLength(quint64 jobId) {
    const auto found = requests_.find(jobId);
    if (found == requests_.end() || !found->reply)
        return;
    if (const auto length = found->reply->headers().intValue(QHttpHeaders::WellKnownHeader::ContentLength);
        length && *length > maximumResponseBytes)
        failRequest(jobId, QCoreApplication::translate("Muxora", "HTTP response exceeds the 16 MiB limit."));
}

void HttpService::readAvailable(quint64 jobId) {
    const auto found = requests_.find(jobId);
    if (found == requests_.end() || !found->reply)
        return;
    while (found->reply->bytesAvailable() > 0) {
        const qint64 limit = maximumResponseBytes + 1 - found->body.size();
        const QByteArray chunk = found->reply->read(qMax<qint64>(1, limit));
        if (chunk.isEmpty())
            break;
        found->body.append(chunk);
        if (found->body.size() > maximumResponseBytes) {
            failRequest(jobId, QCoreApplication::translate("Muxora", "HTTP response exceeds the 16 MiB limit."));
            return;
        }
    }
}

void HttpService::finishRequest(quint64 jobId) {
    readAvailable(jobId);
    const auto found = requests_.find(jobId);
    if (found == requests_.end())
        return;
    ActiveRequest active = requests_.take(jobId);
    QNetworkReply *reply = active.reply;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString statusText = reply->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toString();
    const auto error = reply->error();
    // HTTP 4xx and 5xx responses populate Content* (201..299) or Server*
    // (401..499) error codes while still delivering status, headers and body.
    const bool transportFailure =
        error != QNetworkReply::NoError && (status <= 0 || error < 200 || (error >= 300 && error < 400));
    const QString errorMessage = reply->errorString();
    const QUrl finalUrl = reply->url();
    const QHttpHeaders replyHeaders = reply->headers();
    disposeRequest(active);

    if (!runtime_)
        return;
    if (transportFailure) {
        runtime_->reply(jobId, failure(errorMessage));
        return;
    }

    QVariantMap headerMap;
    for (qsizetype i = 0; i < replyHeaders.size(); ++i) {
        const QString name = QString::fromLatin1(replyHeaders.nameAt(i));
        if (!headerMap.contains(name))
            headerMap.insert(name, QString::fromUtf8(replyHeaders.combinedValue(replyHeaders.nameAt(i))));
    }
    QVariantMap response{
        {QStringLiteral("ok"), status >= 200 && status < 300},
        {QStringLiteral("status"), status},
        {QStringLiteral("status_text"), statusText},
        {QStringLiteral("url"), finalUrl.toString()},
        {QStringLiteral("headers"), headerMap},
        {QStringLiteral("body"), QString::fromUtf8(active.body)},
    };
    runtime_->reply(jobId, {true, {std::move(response)}, {}});
}

void HttpService::failRequest(quint64 jobId, QString message) {
    const auto found = requests_.find(jobId);
    if (found == requests_.end())
        return;
    ActiveRequest active = requests_.take(jobId);
    disposeRequest(active);
    if (runtime_)
        runtime_->reply(jobId, failure(std::move(message)));
}

void HttpService::cancel(quint64 jobId) {
    const auto found = requests_.find(jobId);
    if (found == requests_.end())
        return;
    ActiveRequest active = requests_.take(jobId);
    disposeRequest(active);
}

void HttpService::stop() {
    auto activeRequests = std::exchange(requests_, {});
    for (auto it = activeRequests.begin(); it != activeRequests.end(); ++it)
        disposeRequest(it.value());
}

void HttpService::reset() {
    stop();
    if (auto *manager = std::exchange(manager_, nullptr))
        manager->deleteLater();
}

} // namespace muxora
