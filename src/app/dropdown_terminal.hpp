#pragma once

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QObject>
#include <QVariantAnimation>

class QQuickWindow;

namespace muxora {

class TerminalSetup;

// A window with terminals that a hotkey brings down from the upper edge of the
// screen, and hides again. What runs in it goes on.
class DropdownTerminal final : public QObject {
public:
    static void declareSettings(window_system::SettingsRegistry& settings);

    DropdownTerminal(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, TerminalSetup& terminals);

private:
    bool toggle();
    [[nodiscard]] bool exists() const;
    [[nodiscard]] QQuickWindow* window() const; // Null when there is none, or none yet.
    [[nodiscard]] bool create();
    void show(QQuickWindow& window);
    void hide(QQuickWindow& window);
    void slide(QVariantAnimation::Direction direction);
    void hideWithoutFocus();
    [[nodiscard]] bool setting(QLatin1StringView id) const;

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    TerminalSetup& terminals_;
    window_system::WindowId id_;
    bool open_ = false; // Or about to be.
    double height_ = 0.5; // As a share of the screen.
    QVariantAnimation slide_; // From nothing to the whole window.
};

} // namespace muxora
