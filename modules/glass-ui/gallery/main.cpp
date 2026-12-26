// SPDX-License-Identifier: MIT
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QImage>
#include <QMouseEvent>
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
        {"page", "The page to open: controls, materials, table or tabs.", "name", "controls"},
        {"open", "Opens a popup of the controls: menu, popover, alert, window-alert, sheet, combo, tooltip, window, window-menu or drop.", "name"},
        {"scroll", "Scrolls the table by so much.", "length", "0"},
        {"look", "The tab bar to show, from 0 on.", "number", "0"},
        {"dark", "Starts in dark mode."},
        {"tinted", "Starts with the glass at its most opaque."},
        {"hold", "Keeps the mouse button down at this place, given as x,y.", "place"},
        {"on-top", "Keeps the windows above those of other programs."},
        {"after", "When to save it, after the start.", "milliseconds", "2000"},
        {"save", "Saves a picture of the window opened last and quits.", "file"},
    });
    options.process(application);
    // While the screen is off, frames that wait for it are hardly drawn, and what
    // moves goes on by one step a frame. For a picture it has to follow the clock.
    if (options.isSet("save")) {
        qputenv("QSG_NO_VSYNC", "1");
        qputenv("QSG_USE_SIMPLE_ANIMATION_DRIVER", "1");
    }

    glass_ui::registerModule();
    QQmlApplicationEngine engine;
    auto* theme = engine.singletonInstance<QObject*>("GlassUi", "GlassTheme");
    theme->setProperty("dark", options.isSet("dark"));
    theme->setProperty("opaqueness", options.isSet("tinted") ? 1 : 0);
    engine.setInitialProperties({{"page", options.value("page")}, {"open", options.value("open")}, {"onTop", options.isSet("on-top")}, {"scroll", options.value("scroll").toDouble()}, {"look", options.value("look").toInt()}});
    engine.loadFromModule("GlassGallery", "Gallery");
    if (engine.rootObjects().isEmpty())
        return 1;
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
    if (options.isSet("hold")) {
        const QStringList place = options.value("hold").split(',');
        const QPointF point(place.value(0).toDouble(), place.value(1).toDouble());
        QTimer::singleShot(200, window, [window, point] {
            QMouseEvent press(QEvent::MouseButtonPress, point, window->mapToGlobal(point), Qt::LeftButton, Qt::LeftButton, {});
            QCoreApplication::sendEvent(window, &press);
        });
    }
    if (options.isSet("save")) {
        // By default long enough for everything that moves on opening to come to
        // rest, and for a tool tip to come.
        QTimer::singleShot(options.value("after").toInt(), window, [&, window] {
            QQuickWindow* shown = window;
            for (QWindow* other : QGuiApplication::allWindows()) {
                if (other->isVisible() && other->transientParent() == window)
                    shown = qobject_cast<QQuickWindow*>(other);
            }
            QCoreApplication::exit(shown->grabWindow().save(options.value("save")) ? 0 : 1);
        });
    }
    return application.exec();
}
