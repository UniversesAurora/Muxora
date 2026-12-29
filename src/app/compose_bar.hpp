#pragma once

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QList>
#include <QObject>
#include <QSet>
#include <QStringList>

namespace muxora {

class TerminalPane;

// Sends what is written in the compose bar of a window to one or more
// terminals.
class ComposeBar final : public QObject {
    Q_OBJECT
    Q_PROPERTY(Target target READ target WRITE setTarget NOTIFY targetChanged)
    Q_PROPERTY(int receiverCount READ receiverCount NOTIFY receiverCountChanged)

public:
    enum Target { Current, Group, Ssh, All };
    Q_ENUM(Target)

    // `sent` is what the bars of all windows sent, the newest last. It is only
    // in memory: there may be passwords in it.
    ComposeBar(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace,
               window_system::WindowId window, QStringList& sent, QObject* parent = nullptr);

    [[nodiscard]] Target target() const { return target_; }
    void setTarget(Target target);
    [[nodiscard]] int receiverCount() const { return receiverCount_; }

    [[nodiscard]] Q_INVOKABLE int count(Target target) const;
    // False when no terminal got it.
    Q_INVOKABLE bool send(const QString& text);
    // Through what was sent, from `current` and back to it. There is `current`
    // itself when there is nothing further that way.
    [[nodiscard]] Q_INVOKABLE QString older(const QString& current);
    [[nodiscard]] Q_INVOKABLE QString newer(const QString& current);
    // Back to the content of the window.
    Q_INVOKABLE void leave();

signals:
    void targetChanged();
    void receiverCountChanged();

private:
    void refresh();
    void queueRefresh();
    void watchTerminals();
    [[nodiscard]] QList<TerminalPane*> receivers(Target target) const;

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    window_system::WindowId window_;
    QStringList& sent_;
    Target target_ = Current;
    int receiverCount_ = 0;
    bool refreshQueued_ = false;
    QSet<TerminalPane*> watched_;
    QString draft_;
    qsizetype shown_ = -1; // Of sent_; the draft is shown otherwise.
};

} // namespace muxora
