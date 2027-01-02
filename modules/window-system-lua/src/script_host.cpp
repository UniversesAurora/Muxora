// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "api_catalog.hpp"
#include "script_host_p.hpp"
#include <QDir>
#include <QSignalBlocker>
#include <QRegularExpression>

namespace window_system_lua {
namespace {
QString luaString(const QString &value) {
    QString literal = QStringLiteral("\"");
    for (const auto byte : value.toUtf8())
        literal += QStringLiteral("\\%1").arg(uint(static_cast<unsigned char>(byte)), 3, 10, QLatin1Char('0'));
    return literal + QLatin1Char('"');
}
// Small Lua adapters keep callbacks in the VM. All effects still pass through
// the same typed host handlers as commands, without exposing C++ object graphs.
const char bootstrap[] = R"lua(
local host, callback, release = muxora._host, muxora._callback, muxora._release
local function registerCallback(fn, register)
  local id = callback(fn)
  local ok, value = pcall(register,id)
  if not ok or value == false then release(id) end
  if not ok then error(value,2) end
  return value
end
local function api(prefix, names)
  local t = {}
  for name in names:gmatch('%S+') do t[name] = function(...) return host(prefix..'.'..name, ...) end end
  return t
end
muxora.context = function() return host('context') end
muxora.call = host
muxora.version = { api = 1, lua = _VERSION }
for _, group in ipairs(apiGroups) do muxora[group[1]] = api(group[1], group[2]) end
function muxora.commands.register(spec, fn)
  assert(type(spec)=='table' and type(fn)=='function', registrationError)
  return registerCallback(fn,function(id) return host('commands.register',spec,id) end)
end
function muxora.keymap.set(keys, target, options)
  options = options or {}
  if type(target)=='function' then
    local label = type(keys)=='table' and table.concat(keys,'_') or keys
    local command = options.id or ('user.key.'..label:gsub('[^%w]','_'))
    muxora.commands.register({id=command,title=options.title or label}, target)
    local ok, value=pcall(host,'keymap.set',keys,command,options)
    if not ok or value==false then host('commands.remove',command) end
    if not ok then error(value,2) end
    return value
  end
  return host('keymap.set',keys,target,options)
end
function muxora.events.on(name, fn) return registerCallback(fn,function(id)return host('events.on',name,id)end) end
function muxora.timers.after(ms, fn) return registerCallback(fn,function(id)return host('timers.create',ms,id,false)end) end
function muxora.timers.every(ms, fn) return registerCallback(fn,function(id)return host('timers.create',ms,id,true)end) end
function muxora.files.watch(path, fn) return registerCallback(fn,function(id)return host('files.watch',path,id)end) end
local function subscribeTerminal(method, pane, fn, options)
  if type(pane)=='function' then pane, fn, options = nil, pane, fn end
  assert(type(fn)=='function', registrationError)
  return registerCallback(function(ctx, event) return fn(event, ctx) end,
    function(id) return host(method, pane, id, options) end)
end
function muxora.terminal.on_output(pane, fn, options) return subscribeTerminal('terminal.on_output', pane, fn, options) end
function muxora.terminal.on_command(pane, fn) return subscribeTerminal('terminal.on_command', pane, fn) end
function muxora.terminal.on_title(pane, fn) return subscribeTerminal('terminal.on_title', pane, fn) end
function muxora.terminal.on_cwd(pane, fn) return subscribeTerminal('terminal.on_cwd', pane, fn) end
function muxora.terminal.on_bell(pane, fn) return subscribeTerminal('terminal.on_bell', pane, fn) end
function muxora.terminal.on_exit(pane, fn) return subscribeTerminal('terminal.on_exit', pane, fn) end
function muxora.terminal.add_completion_provider(spec)
  assert(type(spec)=='table' and type(spec.complete)=='function', registrationError)
  local copy = {}
  for k, v in pairs(spec) do if k ~= 'complete' then copy[k] = v end end
  return registerCallback(function(ctx, req) return spec.complete(req, ctx) end,
    function(id) return host('terminal.add_completion_provider', copy, id) end)
end
do
  local getinfo = debug.getinfo
  local function caller()
    for level = 3, 16 do
      local info = getinfo(level, 'S')
      if not info then break end
      local s = info.source
      if s ~= '@muxora/api' and s ~= '=[C]' and s ~= '=runtime/protected-calls' then return s end
    end
    return ''
  end
  function muxora.settings.register(spec) return host('settings.register', spec, caller()) end
  function muxora.storage.get(key, default) return host('storage.get', key, default, caller()) end
  function muxora.storage.set(key, value) return host('storage.set', key, value, caller()) end
  function muxora.storage.remove(key) return host('storage.remove', key, caller()) end
  function muxora.storage.keys() return host('storage.keys', caller()) end
end
if moduleDirectory ~= '' then
  package.path = moduleDirectory..'/?.lua;'..moduleDirectory..'/?/init.lua;'..package.path
end
package.cpath = ''
do
  -- The standard require cannot yield, so a module that calls the host while
  -- it loads needs this one. It keeps the standard searchers and cache.
  local modulePackage, loaded = package, package.loaded
  local kind, raw, raise, concat = type, rawget, error, table.concat
  local function findLoader(name)
    local searchers = modulePackage.searchers
    if kind(searchers) ~= 'table' then raise("'package.searchers' must be a table",3) end
    local messages, index = {}, 1
    while true do
      local searcher = raw(searchers,index) -- As the standard loader reads it.
      if searcher == nil then
        raise("module '"..name.."' not found:"..concat(messages),3)
      end
      local loader, data = searcher(name)
      local loaderKind = kind(loader)
      if loaderKind == 'function' then return loader,data end
      if loaderKind == 'string' or loaderKind == 'number' then
        messages[#messages+1] = '\n\t'..loader
      end
      index = index+1
    end
  end
  require = function(name)
    if kind(name) == 'number' then name = name..'' end
    if kind(name) ~= 'string' then
      raise("bad argument #1 to 'require' (string expected, got "..kind(name)..")",2)
    end
    local value = loaded[name]
    if value then return value end
    local loader, data = findLoader(name)
    local result = loader(name,data)
    if result ~= nil then loaded[name] = result end
    value = loaded[name]
    if value == nil then value = true; loaded[name] = value end
    return value,data
  end
end
os.exit = function() return host('app.exit') end
)lua";
} // namespace
ScriptHost::Private::Private(ScriptHost *owner, window_system::WindowManager *windows)
    : q(owner), manager(windows), engine(new lua_runtime::ScriptRuntime(owner)) {
    idleTimer.setSingleShot(true);
    idleTimer.setInterval(std::chrono::minutes(5));
    QObject::connect(&idleTimer, &QTimer::timeout, owner, [this] {
        engine->releaseIfIdle();
        isReady = isReady && engine->isLoaded();
    });
    installWindowApi();
    installHierarchyApi();
    installScriptApi();
}
QString ScriptHost::Private::bootstrapSource() const {
    const auto directory = QDir::fromNativeSeparators(moduleDirectory);
    return QStringLiteral("local moduleDirectory = %1; local registrationError = %2\n")
               .arg(luaString(directory), luaString(QCoreApplication::translate(
                   "WindowSystem", "register expects a descriptor and function"))) +
           QString::fromUtf8(luaBootstrapGroups()) + QString::fromUtf8(bootstrap);
}
bool ScriptHost::Private::ensureReady() {
    if (!isReady && !initializing && !unloading)
        isReady = engine->execute(bootstrapSource(), QStringLiteral("@muxora/api")) != 0;
    return isReady;
}
// Begins again with each result, as there may have been the last callback.
void ScriptHost::Private::waitForIdle() {
    if (!keepsLoaded && !initializing)
        idleTimer.start();
}
window_system::CommandContext ScriptHost::Private::current(const Context &source) const {
    if (!manager)
        throw std::runtime_error(QCoreApplication::translate("WindowSystem", "Window host is no longer available").toUtf8().constData());
    const QUuid window(source.value("window").toString());
    if (!window.isNull() && !manager->model().window(window))
        throw std::runtime_error(QCoreApplication::translate("WindowSystem", "Source window no longer exists").toUtf8().constData());
    return manager->context(window);
}
Reply ScriptHost::Private::dispatch(QString method, Args args, Context context) {
    if (unloading || !manager)
        return failure(QCoreApplication::translate("WindowSystem", "Script host is unavailable"));
    try {
        const auto it = handlers.constFind(method);
        if (it != handlers.cend()) {
            const auto handler = it.value();
            return handler(args, context);
        }
        const auto extension = componentServices.constFind(method);
        if (extension != componentServices.cend()) {
            const auto handler = extension->handler;
            return handler(std::move(method), std::move(args), std::move(context));
        }
        return services ? services(std::move(method), std::move(args), std::move(context))
                        : failure(QCoreApplication::translate("WindowSystem", "Unknown Lua host method: %1").arg(method));
    } catch (const std::exception &error) {
        return failure(QString::fromUtf8(error.what()));
    }
}
void ScriptHost::Private::clearResources(bool preserveChrome) {
    unloading = true;
    for (auto *timer : std::as_const(timers))
        delete timer;
    timers.clear();
    timerCallbacks.clear();
    subscriptions.clear();
    eventBacklogs.clear();
    retiredEventCallbacks.clear();
    eventBacklogBytes = 0;
    deferredEvents = 0;
    callbackJobs.clear();
    pendingResources.clear();
    // Detach ownership before notifications. A host listener is allowed to
    // destroy this adapter or the manager synchronously during unregistration.
    auto toolbars = std::exchange(ownedToolbars, {});
    auto status = std::exchange(ownedStatusItems, {});
    toolbars.unite(std::exchange(retainedToolbars, {}));
    status.unite(std::exchange(retainedStatusItems, {}));
    if (preserveChrome) {
        retainedToolbars = std::exchange(toolbars, {});
        retainedStatusItems = std::exchange(status, {});
    }
    const auto settings = std::exchange(ownedSettings, {});
    const auto bindings = std::exchange(previousBindings, {});
    const auto commands = std::exchange(commandCallbacks, {});
    const QPointer<ScriptHost> owner(q);
    const auto windows = manager;
    for (const auto &id : toolbars)
        if (windows)
            windows->removeToolbar(id);
    for (const auto &id : status)
        if (windows)
            windows->removeStatusItem(id);
    for (auto it = bindings.cbegin(); it != bindings.cend(); ++it)
        if (windows && windows->commands().find(it.key()))
            windows->commands().setBindings(it.key(), it.value());
    for (const auto &id : commands.keys())
        if (windows)
            windows->commands().remove(id);
    for (const auto &id : settings)
        if (windows)
            windows->settings().remove(id);
    if (owner)
        owner->d->unloading = false;
}
void ScriptHost::Private::finishInitialization(bool ok, QString error) {
    initializing = false;
    isReady = ok;
    keepsLoaded = keepsLoaded && ok;
    waitForIdle();
    const QPointer<ScriptHost> owner(q);
    if (!ok) {
        clearResources();
        if (owner)
            engine->reset();
    } else {
        const auto unusedToolbars = std::exchange(retainedToolbars, {});
        const auto unusedStatus = std::exchange(retainedStatusItems, {});
        const auto windows = manager;
        for (const auto &id : unusedToolbars)
            if (windows)
                windows->removeToolbar(id);
        for (const auto &id : unusedStatus)
            if (windows)
                windows->removeStatusItem(id);
        if (!owner)
            return;
        for (auto *timer : std::as_const(timers))
            timer->start();
        if (manager)
            emit manager->commandsChanged();
    }
    if (owner)
        emit owner->initialized(ok, std::move(error));
}
ScriptHost::ScriptHost(window_system::WindowManager *manager, QObject *parent)
    : QObject(parent), d(std::make_unique<Private>(this, manager)) {
    d->engine->setHostHandler([this](QString method, Args args, Context context) {
        return d->dispatch(std::move(method), std::move(args), std::move(context));
    });
    connect(d->engine, &lua_runtime::ScriptRuntime::logMessage, this, [this](quint64, const QString &message) { emit logMessage(message); });
    connect(d->engine, &lua_runtime::ScriptRuntime::resetFinished, this, [this] {
        if (!d->initializing) {
            d->waitForIdle();
            return;
        }
        d->bootstrapJob = d->engine->execute(d->bootstrapSource(), QStringLiteral("@muxora/api"));
        if (!d->bootstrapJob)
            d->finishInitialization(false, QCoreApplication::translate("WindowSystem", "Lua runtime is overloaded"));
    });
    connect(d->engine, &lua_runtime::ScriptRuntime::finished, this, [this](quint64 job, const Reply &reply) {
        const QPointer<ScriptHost> owner(this);
        d->waitForIdle();
        const auto resource = d->callbackJobs.take(job);
        if (!resource.isEmpty())
            d->pendingResources.remove(resource);
        if (const auto retired = d->retiredEventCallbacks.take(resource); !retired.isEmpty())
            d->engine->releaseCallback(retired);
        if (!reply.ok && !resource.isEmpty()) {
            if (auto *timer = d->timers.take(resource)) {
                timer->stop();
                timer->deleteLater();
            }
            d->removeSubscription(resource);
        }
        if (reply.ok && d->subscriptions.contains(resource)) {
            const auto queued = d->eventBacklogs.find(resource);
            if (queued != d->eventBacklogs.end() && !queued->isEmpty()) {
                auto next = queued->dequeue();
                --d->deferredEvents;
                d->eventBacklogBytes -= next.bytes;
                if (queued->isEmpty())
                    d->eventBacklogs.erase(queued);
                d->scheduleResource(resource, d->subscriptions.value(resource).callback,
                                    std::move(next.context), std::move(next.value));
                if (!owner)
                    return;
            }
        }
        if (!resource.isEmpty() && !d->timers.contains(resource) && d->timerCallbacks.contains(resource))
            d->engine->releaseCallback(d->timerCallbacks.take(resource));
        if (d->initializing && job == d->bootstrapJob) {
            if (!reply.ok) {
                d->finishInitialization(false, reply.error);
                return;
            }
            d->initializeJob = d->engine->execute(std::exchange(d->pendingSource, {}), std::exchange(d->pendingName, {}));
            if (!d->initializeJob)
                d->finishInitialization(false, QCoreApplication::translate("WindowSystem", "Lua runtime is overloaded"));
            return;
        }
        if (d->initializing && job == d->initializeJob) {
            d->finishInitialization(reply.ok, reply.error);
            return;
        }
        if (!reply.ok && !reply.cancelled && !d->unloading && d->isReady)
            emit scriptError(reply.error);
    });
    if (manager) {
        connect(manager, &window_system::WindowManager::layoutChanged, this,
                [this] { publishEvent("layout.changed"); });
        connect(manager, &window_system::WindowManager::commandFailed, this, [this](const QString &message) {
            publishEvent("command.failed", QVariantMap{{"message", message}});
        });
    }
}
ScriptHost::~ScriptHost() {
    d->isReady = false;
    d->engine->setHostHandler({});
    d->engine->cancelAll();
    const auto windows = d->manager;
    {
        const QSignalBlocker block(windows.data());
        d->clearResources();
    }
    if (windows)
        QTimer::singleShot(0, windows, [windows] {
            if (windows)
                emit windows->commandsChanged();
        });
}
void ScriptHost::setServiceHandler(ServiceHandler handler) { d->services = std::move(handler); }
bool ScriptHost::registerService(QString method, ServiceHandler handler, QObject *owner) {
    static const QRegularExpression syntax(QStringLiteral("^[a-z][a-z0-9_]*(?:\\.[a-z][a-z0-9_]*)+$"));
    const auto group = method.section('.', 0, 0);
    const auto isOwn = [&](const LuaApiFunction &function) { return group == QLatin1StringView(function.group); };
    if (!handler || method.size() > 128 || !syntax.match(method).hasMatch() || d->handlers.contains(method) ||
        d->componentServices.contains(method) || group == QLatin1StringView("module") || std::ranges::any_of(luaApiCatalog(), isOwn) ||
        d->componentServices.size() >= 128 || (owner && owner->thread() != thread()))
        return false;
    const auto token = ++d->nextResource;
    QMetaObject::Connection destroyed;
    if (owner)
        destroyed = connect(owner, &QObject::destroyed, this, [this, method, token] {
            const auto found = d->componentServices.constFind(method);
            if (found != d->componentServices.cend() && found->token == token)
                removeService(method);
        });
    d->componentServices.insert(std::move(method), {std::move(handler), destroyed, token});
    return true;
}
bool ScriptHost::removeService(const QString &method) {
    const auto found = d->componentServices.find(method);
    if (found == d->componentServices.end())
        return false;
    disconnect(found->destroyed);
    d->componentServices.erase(found);
    return true;
}
void ScriptHost::setModuleDirectory(QString directory) { d->moduleDirectory = std::move(directory); }
void ScriptHost::setIdleTimeout(std::chrono::milliseconds timeout) { d->idleTimer.setInterval(timeout); }
void ScriptHost::initialize(QString source, QString name) {
    const QPointer<ScriptHost> owner(this);
    d->idleTimer.stop();
    d->keepsLoaded = !source.isEmpty();
    const bool preserveChrome = !d->initializing;
    d->isReady = false;
    d->initializing = false;
    d->clearResources(preserveChrome);
    if (!owner)
        return;
    d->pendingSource = std::move(source);
    d->pendingName = std::move(name);
    d->bootstrapJob = 0;
    d->initializeJob = 0;
    d->initializing = true;
    d->engine->reset();
}
void ScriptHost::unload() {
    const QPointer<ScriptHost> owner(this);
    d->isReady = false;
    d->initializing = false;
    d->keepsLoaded = false;
    d->clearResources();
    if (owner && d->engine->isLoaded())
        d->engine->reset();
}
quint64 ScriptHost::run(const QString &source, const QString &name, window_system::CommandContext context) {
    if (!d->ensureReady())
        return 0;
    if (context.window.isNull() && d->manager)
        context = d->manager->context();
    return d->engine->execute(source, name, contextMap(context));
}
bool ScriptHost::invokeCommand(const QString &command, const window_system::CommandContext &context) {
    const auto callback = d->commandCallbacks.value(command);
    if (!d->isReady || callback.isEmpty())
        return false;
    return d->engine->invoke(callback, contextMap(context)) != 0;
}
void ScriptHost::publishEvent(QString name, QVariant payload, QVariantMap context) {
    if (!d->isReady || d->unloading)
        return;
    if (context.isEmpty() && d->manager)
        context = contextMap(d->manager->context());
    const auto subscriptions = d->subscriptions;
    const QPointer<ScriptHost> owner(this);
    const QVariant event = QVariantMap{{"name", name}, {"data", payload}};
    for (auto it = subscriptions.cbegin(); it != subscriptions.cend(); ++it)
        if (it->event == name && d->subscriptions.contains(it.key())) {
            if (!d->pendingResources.contains(it.key())) {
                d->scheduleResource(it.key(), it->callback, context, event);
                if (!owner)
                    return;
                continue;
            }
            if (name == QStringLiteral("layout.changed"))
                continue;
            quint64 bytes = 0;
            QString error;
            const auto limits = d->engine->limits();
            if (!d->engine->measureValue(QVariantList{context, event}, bytes, error) ||
                d->deferredEvents >= limits.maximumPendingJobs ||
                bytes > limits.maximumQueuedBytes - d->eventBacklogBytes) {
                d->removeSubscription(it.key());
                emit scriptError(
                    QCoreApplication::translate("WindowSystem", "Event subscription %1 (%2) stopped: %3")
                        .arg(it.key(), name,
                             error.isEmpty() ? QCoreApplication::translate("WindowSystem", "event backlog limit exceeded") : error));
                if (!owner)
                    return;
                continue;
            }
            d->eventBacklogs[it.key()].enqueue({event, context, bytes});
            d->eventBacklogBytes += bytes;
            ++d->deferredEvents;
        }
}
void ScriptHost::endSubscriptions(const QString &event) {
    const auto subscriptions = d->subscriptions;
    for (auto it = subscriptions.cbegin(); it != subscriptions.cend(); ++it)
        if (it->event == event)
            d->removeSubscription(it.key());
}
bool ScriptHost::Private::removeSubscription(const QString &id) {
    const auto subscription = subscriptions.find(id);
    if (subscription == subscriptions.end())
        return false;
    const auto callback = subscription->callback;
    subscriptions.erase(subscription);
    const auto queued = eventBacklogs.take(id);
    for (const auto &event : queued) {
        --deferredEvents;
        eventBacklogBytes -= event.bytes;
    }
    if (pendingResources.contains(id))
        retiredEventCallbacks.insert(id, callback);
    else
        engine->releaseCallback(callback);
    return true;
}
void ScriptHost::Private::invokeTracked(const QString &resource, const QString &callback, QVariant event) {
    if (!isReady || pendingResources.contains(resource) || !manager)
        return;
    scheduleResource(resource, callback, contextMap(manager->context()), std::move(event));
}
bool ScriptHost::Private::scheduleResource(const QString &resource, const QString &callback, Context context,
                                           QVariant event) {
    const auto job = engine->invoke(callback, std::move(context), std::move(event));
    if (job) {
        pendingResources.insert(resource);
        callbackJobs.insert(job, resource);
        return true;
    }
    if (auto *timer = timers.take(resource)) {
        timer->stop();
        timer->deleteLater();
    }
    if (const auto timerCallback = timerCallbacks.take(resource); !timerCallback.isEmpty())
        engine->releaseCallback(timerCallback);
    removeSubscription(resource);
    emit q->scriptError(QCoreApplication::translate("WindowSystem", "Lua runtime is overloaded; stopped resource %1").arg(resource));
    return false;
}
bool ScriptHost::ready() const { return d->isReady; }
QVariantMap ScriptHost::resourceCounts() const {
    return {{"commands", d->commandCallbacks.size()},
            {"bindings", d->previousBindings.size()},
            {"timers", d->timers.size()},
            {"subscriptions", d->subscriptions.size()},
            {"deferred_events", d->deferredEvents},
            {"event_backlog_bytes", QVariant::fromValue(d->eventBacklogBytes)},
            {"toolbars", d->ownedToolbars.size() + d->retainedToolbars.size()},
            {"status_items", d->ownedStatusItems.size() + d->retainedStatusItems.size()}};
}
lua_runtime::ScriptRuntime *ScriptHost::runtime() const { return d->engine; }
} // namespace window_system_lua
