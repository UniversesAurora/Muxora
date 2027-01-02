// SPDX-License-Identifier: MIT
#pragma once

#include "control/file_control.hpp"

#include <lua_runtime/script_runtime.hpp>
#include <QObject>
#include <functional>
#include <memory>

namespace muxora {

struct SftpServiceSources {
    TransferQueue* transfers = nullptr;
    FilePlaceLookup place = {};
    std::function<QString(const QString&)> questionAbout = {};
    std::function<void(const QString&, const std::optional<FilePath>&)> refresh = {};
};

// What is published when transfers go on.
inline const auto sftpProgressEvent = QStringLiteral("sftp.progress");

class SftpApi final : public QObject {
    Q_OBJECT

public:
    explicit SftpApi(window_system::WindowManager& manager, QObject* parent = nullptr);
    ~SftpApi() override;

    void setWorkspace(window_system::QuickWorkspace* workspace);
    void setSources(SftpServiceSources sources);
    void setRuntime(lua_runtime::ScriptRuntime* runtime);
    void placeAsks(const QString& place);
    void publishProgress(); // From now on, until stop().

    lua_runtime::ScriptResult invoke(const QString& method, QVariantList args, const QVariantMap& context);
    void stop();
    void reset();
    [[nodiscard]] int activeCount() const;

signals:
    void eventPublished(QString name, QVariant payload, QVariantMap context);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace muxora
