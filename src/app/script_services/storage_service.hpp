#pragma once

#include <lua_runtime/script_runtime.hpp>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

namespace muxora {

class StorageService final : public QObject {
    Q_OBJECT
  public:
    static constexpr qint64 maximumStorageBytes = 10 * 1024 * 1024;

    explicit StorageService(QObject *parent = nullptr);
    ~StorageService() override;

    void setUserDirectory(QString directory);
    lua_runtime::ScriptResult invoke(const QString &method, const QVariantList &args);
    void flush();
    void reset();

  signals:
    void saveFailed(QString message);

  private:
    struct ScriptStore {
        QString path;
        QJsonObject object;
        qsizetype bytes = 0; // Of the file with what is in object.
        bool dirty = false;
    };

    ScriptStore *load(const QString &caller, QString &error);
    static QString scriptName(const QString &caller, const QString &userDirectory);
    static qsizetype entryBytes(const ScriptStore &store, const QString &key);
    void changed(ScriptStore &store);

    QString userDirectory_;
    QHash<QString, ScriptStore> stores_;
    QTimer saveTimer_;
};

} // namespace muxora
