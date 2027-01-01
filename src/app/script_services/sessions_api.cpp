// SPDX-License-Identifier: MIT
#include "sessions_api.hpp"

#include "service_arguments.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QPointer>
#include <utility>
#include <vector>

namespace muxora {
namespace {

using namespace Qt::StringLiterals;
using namespace window_system;
using lua_runtime::ScriptResult;

constexpr int defaultWaitMs = 30'000;
constexpr int maximumWaitMs = 30'000;

ScriptResult failure(QString message) { return {false, {}, std::move(message)}; }
ScriptResult success(QVariant value = true) { return {true, {std::move(value)}, {}}; }

QString idText(const QUuid &id) { return id.toString(QUuid::WithoutBraces); }
bool isText(const QVariant &value) { return value.metaType().id() == QMetaType::QString; }
bool isMap(const QVariant &value) { return value.metaType().id() == QMetaType::QVariantMap; }

ScriptResult badArgs(const QString &method, const QString &expected) {
    return failure(QCoreApplication::translate("Muxora", "%1 needs other arguments: %2").arg(method, expected));
}

QJsonObject sessionMapToJson(const QVariantMap &given, const SettingsRegistry &registry) {
    QJsonObject out;
    for (auto it = given.cbegin(); it != given.cend(); ++it) {
        const QString &key = it.key();
        const QVariant &val = it.value();
        if ((key == u"jumps" || key == u"options") && isMap(val) && val.toMap().isEmpty()) {
            out.insert(key, QJsonArray{});
        } else if (key == u"settings" && isMap(val)) {
            QJsonObject settings;
            const QVariantMap rawSettings = val.toMap();
            for (auto sit = rawSettings.cbegin(); sit != rawSettings.cend(); ++sit) {
                const SettingDefinition *def = registry.find(sit.key());
                const bool expectsList = def && (def->kind == SettingDefinition::Kind::StringList || def->defaultValue.isArray());
                settings.insert(sit.key(), (expectsList && isMap(sit.value()) && sit.value().toMap().isEmpty())
                                               ? QJsonValue(QJsonArray{})
                                               : QJsonValue::fromVariant(sit.value()));
            }
            out.insert(key, settings);
        } else {
            out.insert(key, QJsonValue::fromVariant(val));
        }
    }
    return out;
}

struct OpenOptions {
    OpenPlace place = OpenPlace::Tab;
    CommandContext context;
    QString directory;
    int timeoutMs = defaultWaitMs;
};

bool readOpenOptions(const QVariant &raw, const WindowManager &manager, const QVariantMap &sourceContext,
                     bool allowPlacement, OpenOptions *out, QString *error) {
    if (raw.isNull()) {
        const auto resolved = resolveOpenContext(manager, sourceContext.value(u"window"_s).toString(), {}, {}, {}, {}, error);
        if (!resolved)
            return false;
        out->context = *resolved;
        return true;
    }
    if (!isMap(raw))
        return false;
    const QVariantMap map = raw.toMap();
    const QStringList known = allowPlacement
        ? QStringList{u"place"_s, u"window"_s, u"group"_s, u"tab"_s, u"pane"_s, u"directory"_s, u"timeout_ms"_s}
        : QStringList{u"timeout_ms"_s};
    for (auto it = map.cbegin(); it != map.cend(); ++it) {
        if (!known.contains(it.key()))
            return false;
        if (it.key() == u"timeout_ms") {
            const auto ms = readTimeoutMs(it.value(), maximumWaitMs);
            if (!ms)
                return false;
            out->timeoutMs = *ms;
        } else if (!isText(it.value())) {
            return false;
        }
    }
    if (!allowPlacement)
        return true;
    const auto place = parseOpenPlace(map.value(u"place"_s).toString(), true, error);
    if (!place)
        return false;
    out->place = *place;
    out->directory = map.value(u"directory"_s).toString();
    const auto resolved = resolveOpenContext(manager, sourceContext.value(u"window"_s).toString(),
                                             map.value(u"window"_s).toString(), map.value(u"group"_s).toString(),
                                             map.value(u"tab"_s).toString(), map.value(u"pane"_s).toString(), error);
    if (!resolved)
        return false;
    out->context = *resolved;
    return true;
}

} // namespace

struct SessionsApi::Private {
    struct WatchedPane {
        std::vector<QMetaObject::Connection> connections;
        QString reference;
        TabId tab;
        GroupId group;
        WindowId window;
        bool opened = false;
    };

    struct PendingWait {
        PaneId pane;
        QPointer<SessionOpenWait> wait;
    };

    Private(SessionsApi *api, WindowManager &windows) : q(api), manager(windows) {}

    SessionsApi *q;
    WindowManager &manager;
    QPointer<QuickWorkspace> workspace;
    QPointer<lua_runtime::ScriptRuntime> runtime;
    SessionServiceSources sources;
    QHash<quint64, PendingWait> waits;
    QHash<PaneId, std::shared_ptr<WatchedPane>> watchedPanes;
    bool watching = false;

    std::optional<PaneId> currentPane(const QVariantMap &context) const {
        const WindowId window(context.value(u"window"_s).toString());
        if (!window.isNull() && !manager.model().window(window))
            return std::nullopt;
        return manager.context(window).pane;
    }

    void refreshLocation(PaneId paneId, WatchedPane &watched) const {
        const LayoutModel &model = manager.model();
        const TabId tab = model.tabForPane(paneId);
        if (tab.isNull())
            return;
        watched.tab = tab;
        watched.group = model.groupForTab(tab);
        if (const auto *record = model.group(watched.group))
            watched.window = record->windowId;
        if (const QString ref = remoteSessionReference(manager.paneOptions(paneId)); !ref.isEmpty())
            watched.reference = ref;
    }

    void publish(const QString &name, PaneId paneId, WatchedPane &watched, QVariantMap extra = {}) {
        refreshLocation(paneId, watched);
        extra.insert(u"pane"_s, idText(paneId));
        if (!watched.tab.isNull()) extra.insert(u"tab"_s, idText(watched.tab));
        if (!watched.window.isNull()) extra.insert(u"window"_s, idText(watched.window));
        if (!watched.reference.isEmpty()) extra.insert(u"reference"_s, watched.reference);
        QVariantMap ctx{{u"pane"_s, idText(paneId)}};
        if (!watched.tab.isNull()) ctx.insert(u"tab"_s, idText(watched.tab));
        if (!watched.group.isNull()) ctx.insert(u"group"_s, idText(watched.group));
        if (!watched.window.isNull()) ctx.insert(u"window"_s, idText(watched.window));
        emit q->eventPublished(name, extra, ctx);
    }

    void watchPane(TerminalPane *terminal, PaneId paneId) {
        if (!watching || !terminal || watchedPanes.contains(paneId))
            return;
        const QString ref = remoteSessionReference(manager.paneOptions(paneId));
        if (ref.isEmpty())
            return;
        const auto watched = std::make_shared<WatchedPane>();
        watched->reference = ref;
        watched->opened = terminal->session().running() && !terminal->session().connecting();
        refreshLocation(paneId, *watched);
        watchedPanes.insert(paneId, watched);

        TerminalSession &session = terminal->session();
        watched->connections.push_back(connect(&session, &TerminalSession::started, q, [this, paneId, watched] {
            if (std::exchange(watched->opened, false))
                publish(u"session.disconnected"_s, paneId, *watched, {{u"retrying"_s, false}});
        }));
        watched->connections.push_back(connect(&session, &TerminalSession::opened, q, [this, paneId, watched] {
            watched->opened = true;
            publish(u"session.connected"_s, paneId, *watched);
        }));
        watched->connections.push_back(connect(&session, &TerminalSession::ended, q, [this, paneId, watched](const TransportEnd &end) {
            if (std::exchange(watched->opened, false) || end.hungUp) {
                QVariantMap info{{u"retrying"_s, false}};
                if (end.exitCode) info.insert(u"exit_code"_s, *end.exitCode);
                if (!end.hungUp && !end.error.isEmpty()) info.insert(u"error"_s, end.error.trimmed());
                publish(u"session.disconnected"_s, paneId, *watched, std::move(info));
            } else {
                publish(u"session.failed"_s, paneId, *watched, {{u"error"_s, end.text()}, {u"retrying"_s, false}});
            }
        }));
        watched->connections.push_back(connect(&session, &TerminalSession::retryScheduled, q, [this, paneId, watched](const TransportEnd &end) {
            if (std::exchange(watched->opened, false))
                publish(u"session.disconnected"_s, paneId, *watched, {{u"error"_s, end.text()}, {u"retrying"_s, true}});
            else
                publish(u"session.failed"_s, paneId, *watched, {{u"error"_s, end.text()}, {u"retrying"_s, true}});
        }));
        watched->connections.push_back(connect(terminal, &QObject::destroyed, q, [this, paneId, watched] {
            const bool wasOpen = std::exchange(watched->opened, false);
            watchedPanes.remove(paneId);
            if (wasOpen)
                publish(u"session.disconnected"_s, paneId, *watched, {{u"closed"_s, true}, {u"retrying"_s, false}});
        }));
    }

    void ensureWatching() {
        if (watching || !workspace)
            return;
        watching = true;
        const LayoutModel &model = manager.model();
        for (const WindowId window : model.windowOrder())
            for (const TabId tab : model.orderedTabs(window))
                for (const PaneId pane : model.panes(tab))
                    watchPane(qobject_cast<TerminalPane *>(workspace->content(pane)), pane);
    }

    ScriptResult waitForOpen(PaneId paneId, int timeoutMs) {
        const quint64 job = runtime->currentHostJob();
        auto *wait = new SessionOpenWait(
            paneId, manager, *workspace, std::chrono::milliseconds(timeoutMs),
            [this, job, paneId](const SessionOpenWait::Result &result) {
                waits.remove(job);
                if (!runtime)
                    return;
                const auto facts = workspace ? sessionOpenFacts(paneId, result, manager, *workspace) : std::nullopt;
                runtime->reply(job, facts ? success(facts->toVariantMap())
                                          : failure(QCoreApplication::translate("Muxora", "The terminal was closed.")));
            },
            q);
        waits.insert(job, {paneId, wait});
        return ScriptResult::interactive();
    }
};

SessionsApi::SessionsApi(WindowManager &manager, QObject *parent)
    : QObject(parent), d(std::make_unique<Private>(this, manager)) {}

SessionsApi::~SessionsApi() { reset(); }

void SessionsApi::setWorkspace(QuickWorkspace *workspace) { d->workspace = workspace; }

void SessionsApi::setSources(SessionServiceSources sources) { d->sources = std::move(sources); }

void SessionsApi::setRuntime(lua_runtime::ScriptRuntime *runtime) {
    reset();
    if (d->runtime)
        disconnect(d->runtime, nullptr, this, nullptr);
    d->runtime = runtime;
    if (!runtime)
        return;
    connect(runtime, &lua_runtime::ScriptRuntime::runningChanged, this, [this](bool running) {
        if (running) d->ensureWatching();
    });
    connect(runtime, &lua_runtime::ScriptRuntime::hostCallCancelled, this, [this](quint64 job) {
        delete d->waits.take(job).wait;
    });
}

void SessionsApi::terminalCreated(TerminalPane *terminal, PaneId pane) {
    d->watchPane(terminal, pane);
    for (const auto &entry : std::as_const(d->waits)) {
        if (entry.pane == pane && entry.wait)
            entry.wait->attach(*terminal);
    }
}

void SessionsApi::loginWaits(PaneId pane) {
    if (d->watching) {
        if (const auto watched = d->watchedPanes.value(pane))
            d->publish(u"session.login_required"_s, pane, *watched);
    }
    for (const auto &entry : std::as_const(d->waits)) {
        if (entry.wait)
            entry.wait->loginWaits(pane);
    }
}

ScriptResult SessionsApi::invoke(const QString &method, QVariantList args, const QVariantMap &context) {
    if (!d->runtime || !d->workspace || !d->sources.catalog || !d->sources.profiles)
        return failure(QCoreApplication::translate("Muxora", "Script services have been closed."));
    d->ensureWatching();

    if (method == u"sessions.list") {
        QVariantList items;
        for (const SessionEntry &entry : listSessions(*d->sources.catalog))
            items.append(sessionEntryToJson(entry).toVariantMap());
        return success(items);
    }
    if (method == u"sessions.get") {
        if (!isText(args.value(0)))
            return badArgs(method, u"reference"_s);
        QString error;
        const auto detail = readSessionDetails(*d->sources.catalog, nullptr, d->manager.settings(), args[0].toString(), &error);
        return detail ? success(detail->toVariantMap()) : failure(error);
    }
    if (method == u"sessions.new") {
        if (!isMap(args.value(0)))
            return badArgs(method, u"session"_s);
        QString error;
        const auto saved = createOrUpdateSession(*d->sources.catalog, d->sources.profiles, d->manager, {},
                                                 sessionMapToJson(args[0].toMap(), d->manager.settings()),
                                                 d->sources.saveHost, &error);
        return saved ? ScriptResult{true, {saved->reference, saved->saved}, {}} : failure(error);
    }
    if (method == u"sessions.update") {
        if (!isText(args.value(0)) || !isMap(args.value(1)))
            return badArgs(method, u"reference"_s);
        QString error;
        const auto saved = createOrUpdateSession(*d->sources.catalog, d->sources.profiles, d->manager, args[0].toString(),
                                                 sessionMapToJson(args[1].toMap(), d->manager.settings()),
                                                 d->sources.saveHost, &error);
        return saved ? success(saved->saved) : failure(error);
    }
    if (method == u"sessions.delete") {
        if (!isText(args.value(0)))
            return badArgs(method, u"reference"_s);
        QString error;
        const auto removed = removeSessionOrHost(*d->sources.catalog, d->sources.profiles, d->manager.settings(),
                                                 args[0].toString(), d->sources.removeHost, &error);
        return removed ? success(removed->deleted) : failure(error);
    }
    if (method == u"sessions.connect") {
        if (!isText(args.value(0)))
            return badArgs(method, u"reference"_s);
        OpenOptions opts;
        QString error;
        if (!readOpenOptions(args.value(1), d->manager, context, true, &opts, &error))
            return error.isEmpty() ? badArgs(method, u"options"_s) : failure(error);
        const OpenedSessionPane opened = openSessionPane(*d->sources.catalog, nullptr, d->manager, args[0].toString(),
                                                         opts.place, opts.context, opts.directory, &error);
        if (opened.pane.isNull())
            return failure(error);
        if (!opened.serverReference.isEmpty() && d->sources.rememberServer)
            d->sources.rememberServer(opened.serverReference);
        return d->waitForOpen(opened.pane, opts.timeoutMs);
    }
    if (method == u"sessions.disconnect" || method == u"sessions.reconnect") {
        const bool reconnect = method == u"sessions.reconnect";
        QVariant paneArg = args.value(0);
        QVariant optArg = args.value(1);
        if (reconnect && isMap(paneArg) && optArg.isNull())
            std::swap(paneArg, optArg);
        if (!paneArg.isNull() && !isText(paneArg))
            return badArgs(method, u"pane"_s);
        const std::optional<PaneId> paneId = paneArg.isNull() ? d->currentPane(context) : std::optional(PaneId(paneArg.toString()));
        if (!paneId)
            return failure(QCoreApplication::translate("Muxora", "Source window no longer exists."));
        QString error;
        if (!reconnect) {
            bool disconnected = false;
            return disconnectRemoteSession(d->manager, *d->workspace, *paneId, &disconnected, &error)
                ? success(disconnected)
                : failure(error);
        }
        OpenOptions opts;
        if (!readOpenOptions(optArg, d->manager, context, false, &opts, &error))
            return badArgs(method, u"options"_s);
        TerminalPane *pane = remoteSessionPane(d->manager, *d->workspace, *paneId, &error);
        if (!pane)
            return failure(error);
        ScriptResult waiting = d->waitForOpen(*paneId, opts.timeoutMs);
        pane->restart();
        return waiting;
    }
    if (method == u"local_terminals.list") {
        QVariantList items;
        const TerminalProfile *preferred = d->sources.profiles->preferred();
        for (const TerminalProfile &profile : d->sources.profiles->profiles())
            items.append(localProfileToJson(profile, preferred && preferred->id == profile.id, "id"_L1).toVariantMap());
        return success(items);
    }
    if (method == u"local_terminals.open") {
        QVariant profileArg = args.value(0);
        QVariant optArg = args.value(1);
        if (isMap(profileArg) && optArg.isNull())
            std::swap(profileArg, optArg);
        if (!profileArg.isNull() && !isText(profileArg))
            return badArgs(method, u"profile"_s);
        OpenOptions opts;
        QString error;
        if (!readOpenOptions(optArg, d->manager, context, true, &opts, &error))
            return error.isEmpty() ? badArgs(method, u"options"_s) : failure(error);
        const PaneId pane = openLocalTerminalPane(*d->sources.profiles, d->manager, profileArg.toString(),
                                                  opts.place, opts.context, opts.directory, &error);
        return pane.isNull() ? failure(error) : d->waitForOpen(pane, opts.timeoutMs);
    }
    return failure(QCoreApplication::translate("Muxora", "Unknown script service: %1").arg(method));
}

void SessionsApi::stop() {
    for (const auto &entry : std::exchange(d->waits, {}))
        delete entry.wait;
}

void SessionsApi::reset() {
    stop();
    for (const auto &watched : std::exchange(d->watchedPanes, {})) {
        for (const auto &connection : watched->connections)
            disconnect(connection);
    }
    d->watching = false;
}

int SessionsApi::activeCount() const { return int(d->waits.size()); }

} // namespace muxora
