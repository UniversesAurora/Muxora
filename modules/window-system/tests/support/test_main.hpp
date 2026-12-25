// SPDX-License-Identifier: MIT
#pragma once

#include <QTest>

namespace window_system_tests {

enum class AppKind { Gui, Core, None };
bool registerSuite(const char* name, AppKind kind, const char* file, QObject* (*create)());

} // namespace window_system_tests

// In place of QTEST_MAIN, QTEST_GUILESS_MAIN and QTEST_APPLESS_MAIN, as many
// suites share a program. The name is the one CTest has without "window-system.".
#define WINDOW_SYSTEM_TEST_MAIN(Class, Name, Kind) \
    [[maybe_unused]] static const bool Class##_registered = window_system_tests::registerSuite( \
        Name, window_system_tests::AppKind::Kind, __FILE__, []() -> QObject* { return new Class; });
