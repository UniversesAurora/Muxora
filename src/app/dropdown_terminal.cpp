#include "dropdown_terminal.hpp"

#include "dropdown_window.hpp"
#include "terminal_setup.hpp"

#include <QAccessibilityHints>
#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QScreen>
#include <QStyleHints>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

constexpr auto hideOnFocusLoss = "terminal.dropdown.hideOnFocusLoss"_L1;
constexpr auto alwaysOnTop = "terminal.dropdown.alwaysOnTop"_L1;

} // namespace

void DropdownTerminal::declareSettings(SettingsRegistry& settings)
{
    const QString category = u"terminal/dropdown"_s;
    settings.addCategory({.id = category,
                          .title = QCoreApplication::translate("Muxora", "Drop-down terminal"),
                          .description = QCoreApplication::translate("Muxora", "Comes with the shortcut of the command \"Drop-down terminal\", also while another program is in front. It has none until you choose one in the keyboard shortcuts.")});
    settings.add({.category = category,
                  .id = hideOnFocusLoss,
                  .title = QCoreApplication::translate("Muxora", "Hide when it loses focus"),
                  .defaultValue = true});
    settings.add({.category = category,
                  .id = alwaysOnTop,
                  .title = QCoreApplication::translate("Muxora", "Always on top"),
                  .defaultValue = true});
}

DropdownTerminal::DropdownTerminal(WindowManager& windows, QuickWorkspace& workspace, TerminalSetup& terminals)
    : QObject(&workspace), windows_(windows), workspace_(workspace), terminals_(terminals)
{
    windows_.commands().add({.id = u"terminal.dropdown"_s,
                             .title = QCoreApplication::translate("Muxora", "Drop-down terminal"),
                             .category = u"terminal"_s,
                             .execute = [this](const CommandContext&) { return toggle(); },
                             .menuPath = {u"terminal"_s},
                             .menuOrder = 95,
                             .global = true});
    slide_.setStartValue(0.0);
    slide_.setEndValue(1.0);
    slide_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&slide_, &QVariantAnimation::valueChanged, this, [this](const QVariant& share) {
        if (QQuickWindow* shown = window())
            showUpperPart(*shown, share.toDouble());
    });
    connect(&slide_, &QVariantAnimation::finished, this, [this] {
        QQuickWindow* shown = window();
        if (!shown || open_)
            return;
        hideAndReturnFocus(*shown);
    });
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &DropdownTerminal::hideWithoutFocus);
}

bool DropdownTerminal::setting(QLatin1StringView id) const
{
    return windows_.settings().value(id).toBool();
}

QQuickWindow* DropdownTerminal::window() const
{
    return exists() ? workspace_.window(id_) : nullptr;
}

bool DropdownTerminal::exists() const
{
    return windows_.model().isIndependent(id_); // The user may have closed it.
}

bool DropdownTerminal::toggle()
{
    if (!exists())
        return create();
    if (QQuickWindow* existing = window()) {
        if (open_ && hasFocus(*existing))
            hide(*existing);
        else
            show(*existing);
    }
    return true;
}

bool DropdownTerminal::create()
{
    open_ = false;
    id_ = windows_.createWindow(WindowKind::Floating, {.title = QCoreApplication::translate("Muxora", "Drop-down terminal"), .independent = true});
    if (!terminals_.open(id_, {}, {})) {
        windows_.requestCloseWindow(id_);
        return false;
    }
    // The workspace makes the window when it gets to it.
    QMetaObject::invokeMethod(this, [this] {
        QQuickWindow* created = window();
        if (!created)
            return;
        connect(created, &QWindow::windowStateChanged, this, [this, created](Qt::WindowState state) {
            if (state == Qt::WindowMinimized && open_)
                hide(*created);
        }, Qt::QueuedConnection); // What minimizes it shows it after that.
        show(*created);
    }, Qt::QueuedConnection);
    return true;
}

void DropdownTerminal::show(QQuickWindow& window)
{
    const QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    const QRect area = (screen ? screen : QGuiApplication::primaryScreen())->availableGeometry();
    // Shown again, it is on the virtual desktop that the user looks at.
    window.hide();
    window.setWindowStates(Qt::WindowNoState);
    // Only its lower edge can be moved.
    window.setMinimumWidth(0);
    window.setMaximumWidth(area.width());
    window.setMinimumWidth(area.width());
    window.setGeometry({area.topLeft(), QSize(area.width(), qRound(area.height() * height_))});
    open_ = true;
    slide(QVariantAnimation::Forward);
    showUpperPart(window, slide_.currentValue().toDouble());
    windows_.activateWindow(id_);
    setAlwaysOnTop(window, setting(alwaysOnTop));
}

void DropdownTerminal::hide(QQuickWindow& window)
{
    if (window.windowState() == Qt::WindowNoState)
        height_ = double(window.height()) / window.screen()->availableGeometry().height();
    open_ = false;
    slide(QVariantAnimation::Backward);
    if (windows_.context().window != id_)
        return;
    // What uses the current window is to find one that can be seen.
    for (const WindowId other : windows_.model().windowOrder()) {
        if (!windows_.model().isIndependent(other)) {
            windows_.activateTab(windows_.context(other).tab);
            break;
        }
    }
}

void DropdownTerminal::slide(QVariantAnimation::Direction direction)
{
    const bool still = QGuiApplication::styleHints()->accessibility()->motionPreference() == Qt::MotionPreference::ReducedMotion;
    slide_.setDuration(still ? 0 : 180);
    slide_.setDirection(direction);
    if (slide_.state() != QAbstractAnimation::Running)
        slide_.start();
}

void DropdownTerminal::hideWithoutFocus()
{
    QQuickWindow* shown = window();
    if (shown && open_ && setting(hideOnFocusLoss) && !hasFocus(*shown))
        hide(*shown);
}

} // namespace muxora
