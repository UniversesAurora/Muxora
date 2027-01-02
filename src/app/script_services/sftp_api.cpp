// SPDX-License-Identifier: MIT
#include "sftp_api.hpp"

#include "service_arguments.hpp"
#include "files/file_operations.hpp"
#include "files/local_files.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <limits>
#include <utility>
#include <vector>

namespace muxora {
namespace {

using namespace Qt::StringLiterals;
using namespace window_system;
using lua_runtime::ScriptResult;

constexpr int maximumListLimit = 10'000;

ScriptResult failure(QString message) { return {false, {}, std::move(message)}; }
ScriptResult success(QVariant value = true) { return {true, {std::move(value)}, {}}; }

QString idText(const QUuid& id) { return id.toString(QUuid::WithoutBraces); }
bool isText(const QVariant& value) { return value.metaType().id() == QMetaType::QString; }
bool isMap(const QVariant& value) { return value.metaType().id() == QMetaType::QVariantMap; }
bool isBool(const QVariant& value) { return value.metaType().id() == QMetaType::Bool; }

bool readOptionalText(const QVariant& value, QString* out)
{
    if (!value.isValid() || value.isNull()) {
        *out = {};
        return true;
    }
    if (!isText(value))
        return false;
    const QString text = value.toString();
    if (text.contains(QChar::Null))
        return false;
    *out = text;
    return true;
}

bool readRequiredPath(const QVariant& value, QString* out)
{
    if (!isText(value))
        return false;
    const QString text = value.toString();
    if (text.trimmed().isEmpty() || text.contains(QChar::Null))
        return false;
    *out = text;
    return true;
}

std::optional<QStringList> readPathList(const QVariant& value)
{
    QString single;
    if (readRequiredPath(value, &single))
        return QStringList{single};
    if (value.metaType().id() != QMetaType::QVariantList && value.metaType().id() != QMetaType::QStringList)
        return std::nullopt;
    const QVariantList raw = value.toList();
    if (raw.isEmpty())
        return std::nullopt;
    QStringList paths;
    paths.reserve(raw.size());
    for (const QVariant& item : raw) {
        QString path;
        if (!readRequiredPath(item, &path))
            return std::nullopt;
        paths.append(path);
    }
    return paths;
}

bool parseMaskText(const QString& raw, std::optional<FileMasks>* out, QString* error)
{
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        *out = std::nullopt;
        return true;
    }
    QString maskError;
    const auto masks = FileMasks::parse(trimmed, &maskError);
    if (!masks) {
        *error = QCoreApplication::translate("Muxora", "Invalid file mask \"%1\": %2").arg(trimmed, maskError);
        return false;
    }
    *out = *masks;
    return true;
}

ScriptResult badArgs(const QString& method, const QString& expected)
{
    return failure(QCoreApplication::translate("Muxora", "%1 needs other arguments: %2").arg(method, expected));
}

QString loginRequiredError(const QString& title)
{
    return QCoreApplication::translate("Muxora", "Waiting for the user to log in (%1).").arg(title);
}

QVariantMap whereMap(const ResolvedFilePlace& where, const FilePath& path)
{
    QVariantMap out{{u"place"_s, where.place->id()}, {u"path"_s, where.place->text(path)}};
    if (!where.pane.isNull())
        out.insert(u"pane"_s, idText(where.pane));
    return out;
}

QVariantMap cancelled(quint64 transfer)
{
    return {{u"id"_s, qint64(transfer)}, {u"state"_s, u"cancelled"_s}};
}

} // namespace

struct SftpApi::Private {
    Private(SftpApi* api, WindowManager& windows)
        : q(api),
          manager(windows),
          runner([this](const QString& place) {
              return sources.questionAbout ? sources.questionAbout(place) : QString();
          },
                 api) {}

    SftpApi* q;
    WindowManager& manager;
    QPointer<QuickWorkspace> workspace;
    QPointer<lua_runtime::ScriptRuntime> runtime;
    SftpServiceSources sources;
    FileRunner runner;
    QHash<quint64, QPointer<QObject>> jobs;
    QHash<quint64, quint64> waits;
    std::vector<QMetaObject::Connection> watchConnections;
    QHash<quint64, QVariantMap> told; // What scripts know of each transfer.
    bool watching = false;

    std::optional<PaneId> currentPane(const QVariantMap& context) const
    {
        const WindowId window(context.value(u"window"_s).toString());
        if (!window.isNull() && !manager.model().window(window))
            return std::nullopt;
        return manager.context(window).pane;
    }

    std::optional<ResolvedFilePlace> resolvePlace(const QString& written, const QVariantMap& context,
                                                  QString* error) const
    {
        const QString wanted = written.trimmed();
        PaneId defaultPane;
        if (wanted.isEmpty()) {
            const auto current = currentPane(context);
            if (!current) {
                *error = QCoreApplication::translate("Muxora", "Source window no longer exists.");
                return std::nullopt;
            }
            defaultPane = *current;
        }
        FilePlaceError problem = FilePlaceError::None;
        const ResolvedFilePlace resolved = resolveFilePlace(
            wanted, wanted.isEmpty() ? PaneId{} : PaneId(wanted), defaultPane, manager, *workspace,
            sources.place, &problem);
        if (problem == FilePlaceError::NoFilesInPane) {
            *error = QCoreApplication::translate("Muxora", "Pane \"%1\" has no files.").arg(idText(resolved.pane));
            return std::nullopt;
        }
        if (problem == FilePlaceError::UnknownPlace || !resolved.place) {
            *error = QCoreApplication::translate("Muxora", "Unknown place \"%1\".").arg(wanted);
            return std::nullopt;
        }
        return resolved;
    }

    void ensureWatching()
    {
        if (watching || !sources.transfers)
            return;
        watching = true;
        for (const TransferQueue::Status& status : sources.transfers->list())
            told.insert(status.id, describe(status));
        // The queue tells of its changes only a few times a second, so each can be passed on.
        watchConnections.push_back(connect(sources.transfers, &TransferQueue::changed, q, [this] {
            checkWaits();
            publishProgress();
        }));
        watchConnections.push_back(connect(sources.transfers, &TransferQueue::finished, q, [this] { checkWaits(); }));
    }

    void stopWatching()
    {
        watching = false;
        for (const auto& connection : std::exchange(watchConnections, {}))
            disconnect(connection);
        told.clear();
    }

    QVariantMap describe(const TransferQueue::Status& status) const
    {
        return describeTransferVariant(status, *sources.transfers, sources.place);
    }

    void publishProgress()
    {
        QVariantList news;
        QHash<quint64, QVariantMap> now;
        for (const TransferQueue::Status& status : sources.transfers->list()) {
            const QVariantMap before = told.take(status.id);
            const QVariantMap& shown = *now.insert(status.id, describe(status));
            if (shown != before)
                news.append(shown);
        }
        // Those that are over leave the list when the user clears it.
        for (const QVariantMap& gone : std::as_const(told)) {
            const QString state = gone.value(u"state"_s).toString();
            if (state != u"done" && state != u"failed")
                news.append(cancelled(gone.value(u"id"_s).toULongLong()));
        }
        told = std::move(now);
        for (const QVariant& transfer : std::as_const(news))
            emit q->eventPublished(u"sftp.progress"_s, transfer, {});
    }

    ScriptResult transferOutcome(quint64 transferId) const
    {
        const auto status = sources.transfers ? sources.transfers->status(transferId) : std::nullopt;
        if (!status)
            return success(cancelled(transferId));
        if (const QString question = transferLoginQuestion(*status, sources.questionAbout); !question.isEmpty())
            return failure(loginRequiredError(question));
        return success(describe(*status));
    }

    void checkWaits()
    {
        if (waits.isEmpty() || !sources.transfers)
            return;
        for (auto it = waits.begin(); it != waits.end();) {
            const quint64 jobId = it.key();
            const quint64 transferId = it.value();
            if (!isTransferStopped(*sources.transfers, transferId, sources.questionAbout)) {
                ++it;
                continue;
            }
            it = waits.erase(it);
            if (runtime)
                runtime->reply(jobId, transferOutcome(transferId));
        }
    }

    // `start` gets what owns the work and what takes the result, which may come at once.
    template <typename Start>
    ScriptResult runJob(ScriptResult waiting, Start&& start)
    {
        const quint64 job = runtime->currentHostJob();
        auto* owner = new QObject(q);
        jobs.insert(job, owner);
        const auto starting = std::make_shared<bool>(true);
        const auto atOnce = std::make_shared<std::optional<ScriptResult>>();
        start(*owner, [this, job, starting, atOnce](ScriptResult result) {
            delete jobs.take(job);
            if (*starting)
                *atOnce = std::move(result);
            else if (runtime)
                runtime->reply(job, std::move(result));
        });
        *starting = false;
        return atOnce->value_or(std::move(waiting));
    }

    // Passes the value on, or tells the script why there is none.
    template <typename T, typename Finish, typename Use>
    static auto orFail(Finish finish, Use use)
    {
        return [finish = std::move(finish), use = std::move(use)](std::optional<T> value, const QString& asksUser,
                                                                 const FileError& error) {
            if (!asksUser.isEmpty())
                finish(failure(loginRequiredError(asksUser)));
            else if (!value)
                finish(failure(fileErrorText(error)));
            else
                use(std::move(*value));
        };
    }

    template <typename T, typename Work, typename BuildResult>
    ScriptResult runFileOp(const std::shared_ptr<FilePlace>& place, Work work, BuildResult build)
    {
        return runJob(ScriptResult::deferred(), [&](QObject& owner, auto finish) {
            runner.run<T>(owner, place, std::move(work), orFail<T>(finish, [finish, build = std::move(build)](T value) {
                finish(build(std::move(value)));
            }));
        });
    }

    ScriptResult startTransfer(const ResolvedFilePlace& source, const ResolvedFilePlace& target,
                               const QStringList& fromTexts, const QString& toText,
                               WhenExists whenExists, const QString& mask, bool wait)
    {
        const quint64 job = runtime->currentHostJob();
        return runJob(wait ? ScriptResult::interactive() : ScriptResult::deferred(), [&](QObject& owner, auto finish) {
            const auto add = [=, this](const QList<FilePath>& from, const ResolvedTransferDestination& to) {
                const quint64 transfer = sources.transfers->add({
                    .source = source.place,
                    .target = target.place,
                    .from = from,
                    .to = to.folder,
                    .as = to.as,
                    .whenExists = whenExists,
                    .keepTimes = manager.settings().value(u"files.keepTimes"_s).toBool(),
                    .mask = mask,
                });
                if (!wait || isTransferStopped(*sources.transfers, transfer, sources.questionAbout))
                    return finish(transferOutcome(transfer));
                delete jobs.take(job);
                waits.insert(job, transfer);
            };
            const auto resolveTarget = [=, this, &owner](const QList<FilePath>& from) {
                runner.run<ResolvedTransferDestination>(
                    owner, target.place,
                    [target, toText, count = from.size()](FileSystem& files, const std::stop_token&, FileError* error) {
                        return resolveTransferDestination(*target.place, files, toText, target.current, count, error);
                    },
                    orFail<ResolvedTransferDestination>(finish, [add, from](const ResolvedTransferDestination& to) { add(from, to); }));
            };
            runner.run<QList<FilePath>>(
                owner, source.place,
                [source, fromTexts](FileSystem& files, const std::stop_token& stop, FileError* error) {
                    return resolveTransferSources(*source.place, files, fromTexts, source.current, stop, error);
                },
                orFail<QList<FilePath>>(finish, resolveTarget));
        });
    }
};

SftpApi::SftpApi(WindowManager& manager, QObject* parent)
    : QObject(parent), d(std::make_unique<Private>(this, manager)) {}

SftpApi::~SftpApi() { reset(); }

void SftpApi::setWorkspace(QuickWorkspace* workspace) { d->workspace = workspace; }

void SftpApi::setSources(SftpServiceSources sources)
{
    d->stopWatching();
    d->sources = std::move(sources);
}

void SftpApi::setRuntime(lua_runtime::ScriptRuntime* runtime)
{
    reset();
    if (d->runtime)
        disconnect(d->runtime, nullptr, this, nullptr);
    d->runtime = runtime;
    if (!runtime)
        return;
    connect(runtime, &lua_runtime::ScriptRuntime::runningChanged, this, [this](bool running) {
        if (running)
            d->ensureWatching();
    });
    connect(runtime, &lua_runtime::ScriptRuntime::hostCallCancelled, this, [this](quint64 job) {
        delete d->jobs.take(job);
        d->waits.remove(job);
    });
}

void SftpApi::placeAsks(const QString& place)
{
    emit d->runner.placeAsks(place);
    d->checkWaits();
}

ScriptResult SftpApi::invoke(const QString& method, QVariantList args, const QVariantMap& context)
{
    if (!d->runtime || d->runtime->currentHostJob() == 0 || !d->workspace || !d->sources.transfers || !d->sources.place)
        return failure(QCoreApplication::translate("Muxora", "Script services have been closed."));
    d->ensureWatching();

    if (method == u"sftp.list") {
        if (args.size() > 3)
            return badArgs(method, u"place"_s);
        QVariant placeArg, pathArg, optArg;
        if (args.size() == 1 && isMap(args[0])) {
            optArg = args[0];
        } else if (args.size() == 2 && isMap(args[1])) {
            placeArg = args[0];
            optArg = args[1];
        } else {
            placeArg = args.value(0);
            pathArg = args.value(1);
            optArg = args.value(2);
        }
        QString placeText, pathText;
        if (!readOptionalText(placeArg, &placeText) || !readOptionalText(pathArg, &pathText))
            return badArgs(method, u"place"_s);
        int from = 0;
        int limit = maximumListLimit;
        std::optional<FileMasks> masks;
        if (!optArg.isNull()) {
            if (!isMap(optArg))
                return badArgs(method, u"options"_s);
            const QVariantMap opts = optArg.toMap();
            for (auto it = opts.cbegin(); it != opts.cend(); ++it) {
                if (it.key() == u"mask") {
                    if (!isText(it.value()))
                        return badArgs(method, u"mask"_s);
                    QString maskError;
                    if (!parseMaskText(it.value().toString(), &masks, &maskError))
                        return failure(maskError);
                } else if (it.key() == u"from") {
                    const auto parsed = readWhole(it.value(), 0, std::numeric_limits<int>::max());
                    if (!parsed)
                        return badArgs(method, u"from"_s);
                    from = *parsed;
                } else if (it.key() == u"limit") {
                    const auto parsed = readWhole(it.value(), 1, maximumListLimit);
                    if (!parsed)
                        return badArgs(method, u"limit"_s);
                    limit = *parsed;
                } else {
                    return badArgs(method, u"options"_s);
                }
            }
        }
        QString placeError;
        const auto where = d->resolvePlace(placeText, context, &placeError);
        if (!where)
            return failure(placeError);

        return d->runFileOp<DirectorySlice>(
            where->place,
            [place = where->place, current = where->current, pathText, masks, from, limit](
                FileSystem& files, const std::stop_token& stop, FileError* error) {
                return listDirectory(*place, files, pathText, current, masks, from, limit, stop, error);
            },
            [where = *where, from](const DirectorySlice& slice) {
                QVariantMap out = whereMap(where, slice.folder);
                QVariantList items;
                items.reserve(slice.entries.size());
                for (const FileInfo& entry : slice.entries)
                    items.append(describeFileEntryVariant(entry));
                out.insert(u"files"_s, items);
                out.insert(u"total"_s, qint64(slice.total));
                if (from > 0)
                    out.insert(u"from"_s, from);
                return success(std::move(out));
            });
    }

    if (method == u"sftp.make_folder") {
        QString placeText, pathText;
        if (args.size() != 2 || !readOptionalText(args[0], &placeText) || !readRequiredPath(args[1], &pathText))
            return badArgs(method, u"path"_s);
        QString placeError;
        const auto where = d->resolvePlace(placeText, context, &placeError);
        if (!where)
            return failure(placeError);

        return d->runFileOp<FilePath>(
            where->place,
            [place = where->place, current = where->current, pathText](
                FileSystem& files, const std::stop_token&, FileError* error) -> std::optional<FilePath> {
                const auto resolved = resolvePath(*place, files, pathText, current, false, error);
                return resolved && makeDirectories(files, *resolved, error) ? resolved : std::nullopt;
            },
            [this, where = *where](const FilePath& created) {
                if (d->sources.refresh)
                    d->sources.refresh(where.place->id(), {});
                return success(whereMap(where, created));
            });
    }

    if (method == u"sftp.rename") {
        QString placeText, pathText, toText;
        if (args.size() != 3 || !readOptionalText(args[0], &placeText) || !readRequiredPath(args[1], &pathText)
            || !readRequiredPath(args[2], &toText))
            return badArgs(method, u"to"_s);
        QString placeError;
        const auto where = d->resolvePlace(placeText, context, &placeError);
        if (!where)
            return failure(placeError);

        using Renamed = std::pair<FilePath, FilePath>;
        return d->runFileOp<Renamed>(
            where->place,
            [place = where->place, current = where->current, pathText, toText](
                FileSystem& files, const std::stop_token&, FileError* error) -> std::optional<Renamed> {
                const auto from = resolveEntry(*place, files, pathText, current, error);
                if (!from)
                    return std::nullopt;
                const auto moved = moveEntry(*place, files, *from, toText, current, error);
                return moved ? std::optional(Renamed{*from, *moved}) : std::nullopt;
            },
            [this, where = *where](const Renamed& renamed) {
                if (d->sources.refresh)
                    d->sources.refresh(where.place->id(), {});
                QVariantMap out = whereMap(where, renamed.first);
                out.insert(u"to"_s, where.place->text(renamed.second));
                return success(std::move(out));
            });
    }

    if (method == u"sftp.delete") {
        QString placeText, pathText;
        if (args.size() != 2 || !readOptionalText(args[0], &placeText) || !readRequiredPath(args[1], &pathText))
            return badArgs(method, u"path"_s);
        QString placeError;
        const auto where = d->resolvePlace(placeText, context, &placeError);
        if (!where)
            return failure(placeError);

        using Deleted = std::pair<FilePath, DeleteOutcome>;
        return d->runFileOp<Deleted>(
            where->place,
            [place = where->place, current = where->current, pathText](
                FileSystem& files, const std::stop_token& stop, FileError* error) -> std::optional<Deleted> {
                const auto target = resolveEntry(*place, files, pathText, current, error);
                if (!target)
                    return std::nullopt;
                const DeleteOutcome outcome = deleteEntry(*place, files, *target, stop, error);
                return outcome != DeleteOutcome::Failed ? std::optional(Deleted{*target, outcome}) : std::nullopt;
            },
            [this, where = *where](const Deleted& deleted) {
                if (d->sources.refresh)
                    d->sources.refresh(where.place->id(), {});
                QVariantMap out = whereMap(where, deleted.first);
                out.insert(u"recoverable"_s, deleted.second == DeleteOutcome::Trashed);
                return success(std::move(out));
            });
    }

    if (method == u"sftp.upload" || method == u"sftp.download") {
        if (args.size() < 2 || args.size() > 4)
            return badArgs(method, u"from"_s);
        QString placeText, toText;
        if (!readOptionalText(args[0], &placeText))
            return badArgs(method, u"place"_s);
        const auto fromList = readPathList(args[1]);
        if (!fromList)
            return badArgs(method, u"from"_s);
        QVariant toArg, optArg;
        if (args.size() == 3 && isMap(args[2])) {
            optArg = args[2];
        } else {
            toArg = args.value(2);
            optArg = args.value(3);
        }
        if (!readOptionalText(toArg, &toText))
            return badArgs(method, u"to"_s);

        WhenExists whenExists = defaultWhenExists(d->manager.settings());
        QString mask = defaultTransferMask(d->manager.settings());
        bool wait = true;
        if (!optArg.isNull()) {
            if (!isMap(optArg))
                return badArgs(method, u"options"_s);
            const QVariantMap opts = optArg.toMap();
            for (auto it = opts.cbegin(); it != opts.cend(); ++it) {
                if (it.key() == u"when_exists") {
                    if (!isText(it.value()) || it.value().toString().isEmpty())
                        return badArgs(method, u"when_exists"_s);
                    const auto parsed = parseWhenExists(it.value().toString());
                    if (!parsed)
                        return badArgs(method, u"when_exists"_s);
                    whenExists = *parsed;
                } else if (it.key() == u"mask") {
                    if (!isText(it.value()))
                        return badArgs(method, u"mask"_s);
                    const QString rawMask = it.value().toString().trimmed();
                    std::optional<FileMasks> validated;
                    QString maskError;
                    if (!parseMaskText(rawMask, &validated, &maskError))
                        return failure(maskError);
                    mask = rawMask;
                } else if (it.key() == u"wait") {
                    if (!isBool(it.value()))
                        return badArgs(method, u"wait"_s);
                    wait = it.value().toBool();
                } else {
                    return badArgs(method, u"options"_s);
                }
            }
        }

        QString placeError;
        const auto remote = d->resolvePlace(placeText, context, &placeError);
        if (!remote)
            return failure(placeError);
        const auto localPlace = d->sources.place(LocalPlace::localId);
        if (!localPlace)
            return failure(QCoreApplication::translate("Muxora", "Script services have been closed."));
        const ResolvedFilePlace local{localPlace, {}, {}};
        const bool uploading = method == u"sftp.upload";
        return d->startTransfer(uploading ? local : *remote, uploading ? *remote : local,
                                *fromList, toText, whenExists, mask, wait);
    }

    return failure(QCoreApplication::translate("Muxora", "Unknown script service: %1").arg(method));
}

void SftpApi::stop()
{
    for (const auto& scope : std::exchange(d->jobs, {}))
        delete scope;
    d->waits.clear();
    d->stopWatching();
}

void SftpApi::reset()
{
    stop();
    d->runner.clear();
}

int SftpApi::activeCount() const
{
    return int(d->jobs.size() + d->waits.size());
}

} // namespace muxora
