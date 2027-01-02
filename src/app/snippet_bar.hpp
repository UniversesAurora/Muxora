// SPDX-License-Identifier: MIT
#pragma once

#include "terminal/snippets.hpp"

#include <window_system/window_manager.hpp>

#include <QObject>
#include <QVariantList>

namespace muxora {

class TerminalSnippets;

// What the bar of snippets in a window shows, which follows the terminal in
// front there.
class SnippetBar final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList groups READ groups NOTIFY changed) // The empty one has all.
    Q_PROPERTY(QString group READ group WRITE setGroup NOTIFY changed)
    Q_PROPERTY(QVariantList snippets READ snippets NOTIFY changed) // path, name, text, tip and keys
    Q_PROPERTY(bool hasTerminal READ hasTerminal NOTIFY changed) // In front.

public:
    // The group that the user has chosen, in all windows.
    static inline const QString groupSetting = QStringLiteral("terminal.snippetBar.group");

    SnippetBar(window_system::WindowManager& windows, TerminalSnippets& snippets, window_system::WindowId window);

    [[nodiscard]] const QStringList& groups() const { return groups_; }
    [[nodiscard]] const QString& group() const { return group_; }
    void setGroup(const QString& group);
    [[nodiscard]] const QVariantList& snippets() const { return rows_; }
    [[nodiscard]] bool hasTerminal() const { return hasTerminal_; }
    [[nodiscard]] qsizetype count() const { return shown_.size(); }

    // By path, and only if it is still there: what a menu was opened for may
    // have another place by now, or the terminal in front be another one.
    Q_INVOKABLE void send(const QString& path, bool enter = true);
    Q_INVOKABLE void edit(const QString& path);
    Q_INVOKABLE void remove(const QString& path);
    Q_INVOKABLE void add();
    bool sendPlace(int number); // From 1.

signals:
    void changed();

private:
    void refresh();
    [[nodiscard]] const Snippet* shown(const QString& path) const;

    window_system::WindowManager& windows_;
    TerminalSnippets& snippets_;
    window_system::WindowId window_;
    QStringList groups_;
    QString group_;
    QList<Snippet> shown_;
    QVariantList rows_;
    bool hasTerminal_ = false;
};

} // namespace muxora
