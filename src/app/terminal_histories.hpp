#pragma once

#include <window_system/layout_model.hpp>

#include <QHash>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QTimer>

namespace window_system {
class SettingsRegistry;
class WindowManager;
}

namespace muxora {

class TerminalPane;

// Keeps what terminals show in files, one for each pane, so that it is there
// again after a restart. Saves now and then what has changed, in case the
// application does not end as it should.
class TerminalHistories final : public QObject {
    Q_OBJECT

public:
    static void declareSettings(window_system::SettingsRegistry& settings);

    TerminalHistories(window_system::WindowManager& windows, QString directory, QObject* parent = nullptr);

    // Shows in a new terminal what the last one of this pane did.
    void follow(TerminalPane* terminal, window_system::PaneId pane);

private:
    void save(window_system::PaneId pane, bool atEnd);
    void saveDue();
    // Before the application closes its windows. Returns once all is on disk.
    void saveForExit();
    // Of panes that were closed without this knowing.
    void removeOthers();
    [[nodiscard]] bool wanted() const;
    [[nodiscard]] QString fileOf(window_system::PaneId pane) const;

    window_system::WindowManager& windows_;
    const QString directory_;
    QHash<window_system::PaneId, TerminalPane*> terminals_;
    QList<window_system::PaneId> due_;
    QTimer timer_;
    QThreadPool thread_; // A single one. Last: its destructor waits for it.
};

} // namespace muxora
