// SPDX-License-Identifier: MIT
#pragma once

#include <lua_runtime/script_runtime.hpp>
#include <QObject>
#include <memory>

namespace window_system {
class QuickWorkspace;
class WindowManager;
} // namespace window_system

namespace muxora {

// What scripts read from terminals, write to them and hear from them.
class TerminalApi final : public QObject {
    Q_OBJECT

  public:
    static constexpr int maximumLines = 10'000; // Of one read, and matches of one search.
    static constexpr int maximumSubscriptions = 256;

    explicit TerminalApi(window_system::WindowManager &manager, QObject *parent = nullptr);
    ~TerminalApi() override;

    void setWorkspace(window_system::QuickWorkspace *workspace);
    void setRuntime(lua_runtime::ScriptRuntime *runtime);
    lua_runtime::ScriptResult invoke(const QString &method, QVariantList args, const QVariantMap &context);
    void stop();
    [[nodiscard]] int activeCount() const;

  signals:
    void scriptError(QString message);

  private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace muxora
