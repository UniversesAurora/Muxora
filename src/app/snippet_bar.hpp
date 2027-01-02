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
    Q_PROPERTY(QVariantList snippets READ snippets NOTIFY changed) // name, text, tip and keys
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

    Q_INVOKABLE bool send(int index);
    Q_INVOKABLE bool insert(int index);
    Q_INVOKABLE void edit(int index);
    Q_INVOKABLE void remove(int index);
    Q_INVOKABLE void add();

signals:
    void changed();

private:
    void refresh();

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
