#include "storage_service.hpp"

#include "common/save_file.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>

namespace muxora {
namespace {

lua_runtime::ScriptResult failure(QString message) { return {false, {}, std::move(message)}; }

bool validKey(const QVariant &value, QString &key) {
    if (value.metaType().id() != QMetaType::QString)
        return false;
    key = value.toString();
    return !key.isEmpty();
}

// With the comma after it.
qsizetype encodedBytes(const QString &key, const QJsonValue &value) {
    return QJsonDocument(QJsonObject{{key, value}}).toJson(QJsonDocument::Compact).size() - 1;
}

} // namespace

StorageService::StorageService(QObject *parent) : QObject(parent) {
    saveTimer_.setSingleShot(true);
    saveTimer_.setInterval(0);
    connect(&saveTimer_, &QTimer::timeout, this, &StorageService::flush);
}

StorageService::~StorageService() { flush(); }

void StorageService::setUserDirectory(QString directory) {
    if (userDirectory_ == directory)
        return;
    reset();
    userDirectory_ = std::move(directory);
}

QString StorageService::scriptName(const QString &caller, const QString &userDirectory) {
    QString source = caller.trimmed();
    if (source.startsWith(QLatin1Char('@')) || source.startsWith(QLatin1Char('=')))
        source.remove(0, 1);
    QString name;
    if (!source.isEmpty()) {
        const QFileInfo file(source);
        name = file.completeBaseName();
        if (name == QLatin1String("init")) {
            const QString parent = file.path();
            if (!parent.isEmpty() && parent != QLatin1String(".") &&
                (userDirectory.isEmpty() || QFileInfo(file.absolutePath()) != QFileInfo(userDirectory))) {
                if (const QString folder = QFileInfo(parent).fileName(); !folder.isEmpty())
                    name = folder;
            }
        }
    }
    for (QChar &ch : name)
        if (ch.unicode() < 0x20 || QStringView(u"<>:\"/\\|?*").contains(ch))
            ch = QLatin1Char('_');
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
        name.chop(1);
    return name.isEmpty() ? QStringLiteral("init") : name;
}

qsizetype StorageService::entryBytes(const ScriptStore &store, const QString &key) {
    const auto entry = store.object.constFind(key);
    if (entry == store.object.constEnd())
        return 0;
    return encodedBytes(key, *entry);
}

void StorageService::changed(ScriptStore &store) {
    store.dirty = true;
    if (!saveTimer_.isActive())
        saveTimer_.start();
}

StorageService::ScriptStore *StorageService::load(const QString &caller, QString &error) {
    if (userDirectory_.isEmpty()) {
        error = QCoreApplication::translate("Muxora", "Script storage directory is not configured.");
        return nullptr;
    }
    const QString name = scriptName(caller, userDirectory_);
    if (const auto existing = stores_.find(name); existing != stores_.end())
        return &existing.value();
    const QString path = QDir(userDirectory_).filePath(QStringLiteral("lua-storage/%1.json").arg(name));
    if (!QFileInfo::exists(path)) {
        auto inserted = stores_.insert(name, ScriptStore{path, {}, 1});
        return &inserted.value();
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return nullptr;
    }
    const QByteArray bytes = file.read(maximumStorageBytes + 1);
    if (bytes.size() > maximumStorageBytes) {
        error = QCoreApplication::translate("Muxora", "Script storage exceeds the 10 MiB limit.");
        return nullptr;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        error = QCoreApplication::translate("Muxora", "Script storage file does not contain a valid JSON object.");
        return nullptr;
    }
    auto inserted = stores_.insert(name, ScriptStore{path, document.object(), bytes.size()});
    return &inserted.value();
}

lua_runtime::ScriptResult StorageService::invoke(const QString &method, const QVariantList &args) {
    if (method == QStringLiteral("storage.get")) {
        QString key;
        if (!validKey(args.value(0), key))
            return failure(QCoreApplication::translate("Muxora", "Storage keys must be non-empty strings."));
        QString error;
        auto *store = load(args.value(2).toString(), error);
        if (!store)
            return failure(error);
        if (store->object.contains(key))
            return {true, {store->object.value(key).toVariant()}, {}};
        if (args.size() >= 2 && args[1].isValid())
            return {true, {args[1]}, {}};
        return {true, {}, {}};
    }
    if (method == QStringLiteral("storage.set")) {
        QString key;
        if (!validKey(args.value(0), key))
            return failure(QCoreApplication::translate("Muxora", "Storage keys must be non-empty strings."));
        if (!args.value(1).isValid())
            return failure(QCoreApplication::translate(
                "Muxora", "Storage values cannot be nil; use storage.remove to delete a key."));
        const QJsonValue jsonValue = QJsonValue::fromVariant(args[1]);
        QString error;
        auto *store = load(args.value(2).toString(), error);
        if (!store)
            return failure(error);
        const qsizetype bytes = store->bytes - entryBytes(*store, key) + encodedBytes(key, jsonValue);
        if (bytes > maximumStorageBytes)
            return failure(QCoreApplication::translate("Muxora", "Script storage exceeds the 10 MiB limit."));
        store->object.insert(key, jsonValue);
        store->bytes = bytes;
        changed(*store);
        return {true, {true}, {}};
    }
    if (method == QStringLiteral("storage.remove")) {
        QString key;
        if (!validKey(args.value(0), key))
            return failure(QCoreApplication::translate("Muxora", "Storage keys must be non-empty strings."));
        QString error;
        auto *store = load(args.value(1).toString(), error);
        if (!store)
            return failure(error);
        if (!store->object.contains(key))
            return {true, {false}, {}};
        store->bytes -= entryBytes(*store, key);
        store->object.remove(key);
        changed(*store);
        return {true, {true}, {}};
    }
    if (method == QStringLiteral("storage.keys")) {
        QString error;
        auto *store = load(args.value(0).toString(), error);
        if (!store)
            return failure(error);
        QVariantList keys;
        const auto names = store->object.keys();
        keys.reserve(names.size());
        for (const auto &name : names)
            keys.append(name);
        return {true, {QVariant(keys)}, {}};
    }
    return failure(QCoreApplication::translate("Muxora", "Unknown script service: %1").arg(method));
}

void StorageService::flush() {
    saveTimer_.stop();
    for (auto it = stores_.begin(); it != stores_.end(); ++it) {
        if (!it->dirty)
            continue;
        it->dirty = false;
        const QByteArray bytes = QJsonDocument(it->object).toJson(QJsonDocument::Compact);
        if (const QString error = saveFile(it->path, bytes); !error.isEmpty())
            emit saveFailed(error);
    }
}

void StorageService::reset() {
    flush();
    stores_.clear();
}

} // namespace muxora
