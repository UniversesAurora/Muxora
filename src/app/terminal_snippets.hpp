// SPDX-License-Identifier: MIT
#pragma once

#include "terminal/snippets.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QHash>
#include <QKeySequence>
#include <QObject>
#include <QPointer>
#include <functional>
#include <optional>

class QQmlEngine;

namespace muxora {

class SnippetBar;
class TerminalPane;

// The snippets of the user: the command that sends one, windows to write them,
// and the bar with a button for each. Before the first window is there.
class TerminalSnippets final : public QObject {
    Q_OBJECT

public:
    struct Place {
        QStringList names; // What the user may call it in `hosts` of a snippet.
        QString host;
    };
    using PlaceOf = std::function<Place(const TerminalPane&)>;

    static void declareSettings(window_system::SettingsRegistry& settings);

    TerminalSnippets(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, QQmlEngine& engine,
                     const QString& userDirectory, PlaceOf placeOf, QObject* parent = nullptr);

    [[nodiscard]] bool hasTerminal(window_system::WindowId window) const; // In front.
    // For the terminal in front of a window, or all where there is none.
    [[nodiscard]] QList<Snippet> snippetsFor(window_system::WindowId window) const;
    [[nodiscard]] QList<Snippet> snippetsFor(const TerminalPane& terminal) const;
    // Asks for what has to be filled in first. Without `enter` it is only put
    // at the cursor, in place of so many characters before it.
    bool send(window_system::PaneId pane, const Snippet& snippet, bool enter, qsizetype replaced = 0);
    // One without a name is new.
    void edit(window_system::WindowId window, const Snippet& snippet);
    void askToRemove(window_system::WindowId window, const Snippet& snippet);
    // The keys that send it, or those of its place in the bar.
    [[nodiscard]] QKeySequence keysOf(const Snippet& snippet) const;
    [[nodiscard]] QKeySequence keysOfPlace(int number) const;

signals:
    void changed();

private:
    void addCommands();
    QQuickItem* createBar(window_system::WindowId window);
    bool choose(const window_system::CommandContext& context);
    bool chooseToEdit(window_system::WindowId window);
    bool openFile(window_system::WindowId window);
    void sendFilled(window_system::PaneId pane, const Snippet& snippet, const QHash<QString, QString>& values, bool enter,
                    qsizetype replaced);
    [[nodiscard]] QHash<QString, QString> knownValues(const TerminalPane& terminal, const QString& text) const;
    void store(window_system::WindowId window, const Snippet& before, const Snippet& after, const QKeySequence& keys);
    // Empty `after` takes the keys of the snippet away.
    void moveKeys(const Snippet& before, const std::optional<Snippet>& after, const QKeySequence& keys);
    void reportProblems();

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    QQmlEngine& engine_;
    PlaceOf placeOf_;
    SnippetStore store_;
    QHash<window_system::WindowId, QPointer<SnippetBar>> bars_;
};

} // namespace muxora
