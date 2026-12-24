// SPDX-License-Identifier: MIT
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTimer>
#include <glass_ui/glass_ui.hpp>

int main(int argc, char* argv[])
{
    QGuiApplication application(argc, argv);
    QCommandLineParser options;
    options.setApplicationDescription("Shows every material and control of GlassUi.");
    options.addHelpOption();
    options.addOptions({
        {"page", "The page to open.", "name", "materials"},
        {"dark", "Starts in dark mode."},
        {"save", "Saves a picture of the window and quits.", "file"},
    });
    options.process(application);

    glass_ui::registerModule();
    QQmlApplicationEngine engine;
    engine.setInitialProperties({{"page", options.value("page")}, {"dark", options.isSet("dark")}});
    engine.loadFromModule("GlassGallery", "Gallery");
    if (engine.rootObjects().isEmpty())
        return 1;
    if (options.isSet("save")) {
        // Long enough for everything that moves on opening to come to rest.
        QTimer::singleShot(1000, &application, [&] {
            auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
            QCoreApplication::exit(window->grabWindow().save(options.value("save")) ? 0 : 1);
        });
    }
    return application.exec();
}
