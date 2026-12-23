// SPDX-License-Identifier: MIT
// Part of every test program. What people set in their system is the same for
// all tests on every computer; a test about such a setting sets it itself.
#include "test_environment.hpp"

#include <QCoreApplication>
#include <QLocale>
#include <QStandardPaths>
#ifdef QT_GUI_LIB
#include <QAccessibilityHints>
#include <QFont>
#include <QGuiApplication>
#include <QStyleHints>
#include <private/qaccessibilityhints_p.h>
#endif

#ifdef QT_GUI_LIB
namespace {

// Qt only passes on what the system says. Its setter is not exported, so the
// value is reached the one way C++ allows from outside: explicit
// instantiation takes the address of a private member.
template<Qt::MotionPreference QAccessibilityHintsPrivate::* Member>
struct MotionPreferenceAccess {
    friend Qt::MotionPreference& motionPreferenceOf(QAccessibilityHintsPrivate& hints) { return hints.*Member; }
};
Qt::MotionPreference& motionPreferenceOf(QAccessibilityHintsPrivate& hints);
template struct MotionPreferenceAccess<&QAccessibilityHintsPrivate::m_motionPreference>;

} // namespace

void setSystemAnimations(bool enabled)
{
    auto* hints = const_cast<QAccessibilityHints*>(QGuiApplication::styleHints()->accessibility());
    motionPreferenceOf(*static_cast<QAccessibilityHintsPrivate*>(QObjectPrivate::get(hints)))
        = enabled ? Qt::MotionPreference::NoPreference : Qt::MotionPreference::ReducedMotion;
}
#endif

namespace {

void prepareTestEnvironment()
{
    // The user's own settings and layouts are neither read nor written.
    QStandardPaths::setTestModeEnabled(true);
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
#ifdef QT_GUI_LIB
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance()))
        return;
#ifdef Q_OS_WIN
    QGuiApplication::setFont(QFont(QStringLiteral("Segoe UI"), 9));
#endif
    auto* hints = QGuiApplication::styleHints();
    hints->setColorScheme(Qt::ColorScheme::Light);
    hints->setStartDragDistance(10);
    hints->setMouseDoubleClickInterval(400);
    hints->setWheelScrollLines(3);
    hints->setCursorFlashTime(1000);
    setSystemAnimations(false);
#endif
}

} // namespace

Q_COREAPP_STARTUP_FUNCTION(prepareTestEnvironment)
