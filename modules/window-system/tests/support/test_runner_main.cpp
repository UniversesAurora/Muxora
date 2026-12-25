// SPDX-License-Identifier: MIT
// Runs one of the suites in this program: --suite <name> [QTest arguments].
// What it does before is what QTEST_MAIN and the like do in qtest.h of Qt 6.12.
#include "support/test_main.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace window_system_tests {
namespace {

struct Suite {
    AppKind kind;
    const char* file;
    QObject* (*create)();
};

std::map<std::string, Suite>& suites()
{
    static std::map<std::string, Suite> all;
    return all;
}

template <typename Application>
std::unique_ptr<QCoreApplication> application(const std::string& suite, int& count, char** arguments)
{
    // Its own, as suites that run at the same time would share a cache folder.
    QCoreApplication::setApplicationName(QStringLiteral("window-system-%1-test").arg(QString::fromStdString(suite)));
    auto app = std::make_unique<Application>(count, arguments);
    app->setAttribute(Qt::AA_Use96Dpi, true);
    return app;
}

} // namespace

bool registerSuite(const char* name, AppKind kind, const char* file, QObject* (*create)())
{
    return suites().insert({name, {kind, file, create}}).second;
}

} // namespace window_system_tests

int main(int argc, char** argv)
{
    using namespace window_system_tests;
    const std::string name = argc > 2 && argv[1] == std::string("--suite") ? argv[2] : "";
    const auto suite = suites().find(name);
    if (suite == suites().end()) {
        std::fprintf(stderr, "Usage: %s --suite <name> [QTest arguments]\n", argv[0]);
        for (const auto& known : suites()) std::fprintf(stderr, "  %s\n", known.first.c_str());
        return 2;
    }
    std::vector<char*> arguments(argv + 2, argv + argc + 1); // With the null at the end.
    arguments[0] = argv[0];
    int count = argc - 2;
    std::unique_ptr<QCoreApplication> app;
    if (suite->second.kind == AppKind::Gui) app = application<QGuiApplication>(name, count, arguments.data());
    if (suite->second.kind == AppKind::Core) app = application<QCoreApplication>(name, count, arguments.data());
    const std::unique_ptr<QObject> test(suite->second.create());
    QTest::setMainSourcePath(suite->second.file, QT_TESTCASE_BUILDDIR);
    return QTest::qExec(test.get(), count, arguments.data());
}
