// SPDX-License-Identifier: MIT
#pragma once

#include "common/json_file_writer.hpp"
#include "layout_file.hpp"

#include <QObject>
#include <QScopedValueRollback>
#include <QTimer>

namespace muxora {

// Keeps the workspace layout in its file: restores it at startup, saves it
// shortly after changes and before the last window closes.
class LayoutStore final : public QObject {
    Q_OBJECT
public:
    LayoutStore(window_system::WindowManager& windows, QString path, QObject* parent = nullptr);

    [[nodiscard]] LayoutFileRestore restore();
    // Saves changes from now on.
    void start();
    // Returns once the layout is on disk. Without windows there is nothing to keep.
    bool save();

    // While the application closes its windows one by one, the layout saved
    // before the first of them must stay.
    [[nodiscard]] QScopedValueRollback<bool> keepSaved() { return QScopedValueRollback<bool>(kept_, true); }
    [[nodiscard]] bool keepsSaved() const { return kept_; }

private:
    window_system::WindowManager& windows_;
    const QString path_;
    JsonFileWriter writer_;
    QTimer timer_;
    bool kept_ = false;
};

} // namespace muxora
