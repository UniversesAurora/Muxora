#pragma once

#include <terminal_core/terminal.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QObject>
#include <QPointer>

class QQmlEngine;

namespace muxora {

class TerminalPane;

// Going through the text of one terminal with keys, which are commands like all
// others, and the sign that says so. It lasts until the user types again.
class TerminalMarks final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode NOTIFY changed)
    Q_PROPERTY(QString note READ note NOTIFY changed)
    Q_PROPERTY(QString hint READ hint NOTIFY changed)

public:
    static constexpr int highestCount = 9999;

    // For every terminal of the workspace. After those of TerminalFind.
    static void addCommands(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, QQmlEngine& engine);

    TerminalMarks(TerminalPane& pane, window_system::WindowManager& windows, QQmlEngine& engine);
    ~TerminalMarks() override;

    [[nodiscard]] QString mode() const;
    // The count typed so far, what is waited for, or what has happened.
    [[nodiscard]] QString note() const;
    // The key that leads out of it.
    [[nodiscard]] QString hint() const;

    [[nodiscard]] bool hasCount() const { return count_ > 0; }
    // The key of a digit was pressed. How often the next command is done.
    void appendDigit(int digit);
    // What was typed, once.
    [[nodiscard]] int takeCount();
    // The kind that is on already ends the selection.
    void select(terminal_core::MarkSelection selection);
    bool copy();
    // Goes to the character of the next key.
    void moveToNextKey(bool forward, bool before, int count);
    bool moveToCharacterAgain(bool reverse, int count);
    // One step back: the count, then the selection, then all of it.
    void cancel();

signals:
    void changed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void setInput(int count, bool waiting);
    void say(const QString& note);
    void useCharacter(const QString& text);

    TerminalPane& pane_;
    window_system::WindowManager& windows_;
    QQuickItem* sign_ = nullptr;
    int count_ = 0;
    terminal_core::MarkCharacter wanted_; // The last one, or the one to come.
    int wantedCount_ = 1;
    bool waiting_ = false; // For it.
    QString note_;
};

} // namespace muxora
