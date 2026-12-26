// SPDX-License-Identifier: MIT
// A complete Quick workspace in use: the manager, QuickWorkspace, menus,
// toolbars, status bar and tab surfaces, with plain host content.
// Measures submission cadence and step work on the GUI thread;
// not display photons, GPU execution time or input latency.
//
// Every submission is one step of the scene, except where noted:
//   far, near  activate another tab every 30 submissions: the first and last of
//              30 (the strip scrolls), or two of 6 visible ones
//   rows       expand or collapse the rows of 30 tabs every 30 submissions
//   divider    move a divider
//   drag       drag the first of 30 tabs
//   resize, resize-fades
//              change the window's size, with 6 tabs or with 30, which fade out
//              at the ends of the strip
//   two        two windows: one moves a divider, the other works like far
//   carry      take a floating window into and out of a strip; reports how long
//              the mouse move that enters the strip keeps the GUI thread
#include "../../glass-ui/src/items/tab_flow.hpp"
#include "quick/group_item.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QCommandLineParser>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMutex>
#include <QMutexLocker>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QScreen>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <vector>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <powrprof.h>
#endif

using namespace window_system;

namespace {
QJsonObject summary(QList<double> values)
{
    if (values.isEmpty()) return {{"count", 0}};
    std::sort(values.begin(), values.end());
    const auto rank = [&](double p) { return values.at(std::max(0, int(std::ceil(p * values.size())) - 1)); };
    double total = 0;
    for (const auto value : values) total += value;
    return {{"count", values.size()}, {"p50Ms", rank(.5)}, {"p95Ms", rank(.95)}, {"maxMs", values.last()}, {"totalMs", total}};
}
bool write(const QJsonObject& report, const QString& path)
{
    const auto json = QJsonDocument(report).toJson();
    if (path.isEmpty()) return std::fwrite(json.constData(), 1, json.size(), stdout) == size_t(json.size());
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.commit();
}

glass_ui::TabItem* findTabItem(QQuickItem* parent, int tabId)
{
    for (auto* child : parent->childItems()) {
        if (auto* tab = qobject_cast<glass_ui::TabItem*>(child); tab && tab->tabId() == tabId) return tab;
        if (auto* found = findTabItem(child, tabId)) return found;
    }
    return nullptr;
}

#ifdef Q_OS_WIN
bool displayOn()
{
    struct Report {
        std::atomic<DWORD> state = 0;
        HANDLE arrived = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    } report;
    DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS receiver{[](void* context, ULONG, void* setting) -> ULONG {
        auto* report = static_cast<Report*>(context);
        report->state = *reinterpret_cast<DWORD*>(static_cast<POWERBROADCAST_SETTING*>(setting)->Data);
        SetEvent(report->arrived);
        return 0;
    }, &report};
    // Reports the current state, but on another thread and at times only after
    // this one has gone on.
    HPOWERNOTIFY registration = nullptr;
    if (!PowerSettingRegisterNotification(&GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_CALLBACK, &receiver, &registration)) {
        WaitForSingleObject(report.arrived, 1000);
        PowerSettingUnregisterNotification(registration);
    }
    CloseHandle(report.arrived);
    return report.state == 1;
}
#endif

// How long the GUI thread is held by the move that brings a carried window
// over a strip, where the strip takes over its tabs and its content's picture.
int runCarry(QGuiApplication& app, WindowManager& manager, QuickWorkspace& workspace, const QCommandLineParser& parser)
{
    constexpr int rounds = 20;
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto targetId = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Target"), QSize(1600, 900)});
    manager.addTab(targetId, {QStringLiteral("Document"), QStringLiteral("benchmark"), {}});
    const auto carriedId = manager.createWindow(WindowKind::Floating, {QStringLiteral("Carried"), QSize(1600, 900)});
    manager.addTab(carriedId, {QStringLiteral("Carried"), QStringLiteral("benchmark"), {}});
    const auto settle = [&](int ms) {
        QElapsedTimer waited; waited.start();
        while (waited.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    };
    settle(1500);
    auto* target = workspace.window(targetId); auto* carried = workspace.window(carriedId);
    if (!target || !carried || !target->isExposed() || !carried->isExposed()) return 3;
    const auto send = [&](QQuickWindow* window, QEvent::Type type, QPoint global) {
        QMouseEvent event(type, QPointF(window->mapFromGlobal(global)), QPointF(global), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QElapsedTimer spent; spent.start();
        QCoreApplication::sendEvent(window, &event);
        return spent.nsecsElapsed() / 1.e6;
    };
    const auto* group = target->contentItem()->findChild<quick::GroupItem*>();
    const QRect bar = group ? group->barRectGlobal() : QRect{};
    if (!group || bar.isEmpty()) return 3;
    const auto inside = bar.center();
    const auto outside = inside + (bar.width() > bar.height() ? QPoint(0, 300) : QPoint(300, 0));
    QList<double> entries;
    const auto title = carried->mapToGlobal(QPoint(carried->width() / 2, 16));
    send(carried, QEvent::MouseButtonPress, title);
    send(carried, QEvent::MouseMove, title + QPoint(-30, 0));
    for (int round = 0; round < rounds; ++round) {
        send(target, QEvent::MouseMove, outside); settle(250);
        const auto spent = send(target, QEvent::MouseMove, inside);
        if (carried->opacity() != 0) { send(target, QEvent::MouseButtonRelease, outside); return 3; }
        entries.append(spent); settle(250);
    }
    send(target, QEvent::MouseMove, outside);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &escape);
    send(target, QEvent::MouseButtonRelease, outside);
    settle(100);
    Q_UNUSED(app);
    return write({{"commit", parser.value("commit")}, {"qt", qVersion()}, {"complete", true}, {"scene", "carry"},
        {"timing", "GUI thread wall time of the mouse move that brings a carried 1600x900 window over a strip"},
        {"refreshHz", target->screen()->refreshRate()}, {"dpr", target->effectiveDevicePixelRatio()},
        {"entry", summary(entries)}}, parser.value("out")) ? 0 : 2;
}
} // namespace

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"commit", "Measured source revision", "revision"});
    parser.addOption({"out", "Output JSON path", "file"});
    parser.addOption({"frames", "Measured submission intervals after 30 warm-up frames", "count", "240"});
    parser.addOption({"scene", "far: 30 tabs, first and last alternate (the strip scrolls); near: 6 visible tabs, first and third alternate; "
        "rows: 30 tabs in rows that expand and collapse; divider: a divider moves every frame; drag: the first of 30 tabs follows the pointer every frame; resize: the window with 6 tabs changes size every frame; resize-fades: the same with 30 tabs, which fade out at the ends of the strip; two: a divider moves every frame in one window while another alternates its first and last of 30 tabs; "
        "carry: a floating window dragged by its title into and out of a strip", "name", "far"});
    parser.addOption({"placement", "Central tab bar placement: top or left", "name", "top"});
    parser.addOption({"display-wait", "How long the display may take to come on", "seconds", "0"});
    parser.process(app);
    bool valid = false;
    const int count = parser.value("frames").toInt(&valid);
    const auto scene = parser.value("scene"), placement = parser.value("placement");
    if (!valid || count < 30 || count > 10000 || parser.value("commit").isEmpty()
        || !QStringList{"far", "near", "rows", "divider", "drag", "resize", "resize-fades", "two", "carry"}.contains(scene) || (placement != "top" && placement != "left")) return 2;

#ifdef Q_OS_WIN
    // Windows stops the refresh signal and slows programs down while the display
    // is off; nothing measured then says how the application runs in use.
    const QDeadlineTimer latest(std::chrono::seconds(parser.value("display-wait").toInt()));
    while (!displayOn()) {
        if (latest.hasExpired()) return 4;
        Sleep(200);
    }
    // The timer window-system-test-desktop sets instead of the signal keeps one
    // busy window at the display's rate, but not two.
    qunsetenv("QT_D3D_NO_VBLANK_THREAD");
#endif

    WindowManager manager;
    auto appearance = manager.tabAppearance();
    appearance.centralPlacement = placement == "top" ? TabBarPlacement::Top : TabBarPlacement::Left;
    if (scene == "rows") { appearance.multiline = true; appearance.showAllRows = false; }
    manager.setTabAppearance(appearance);
    QuickWorkspace workspace(manager);
    if (scene == "carry") return runCarry(app, manager, workspace, parser);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const bool two = scene == "two", divided = two || scene == "divider";
    const QSize size(two ? 945 : 1600, 900);
    const auto windowId = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Benchmark"), size});
    QVector<TabId> tabs;
    const int tabCount = scene == "near" || scene == "resize" ? 6 : 30;
    for (int index = 0; index < tabCount; ++index)
        tabs.append(manager.addTab(windowId, {QStringLiteral("Document %1").arg(index + 1), QStringLiteral("benchmark"), {}}));
    const TabId first = tabs.first(), second = scene == "near" ? tabs.at(2) : tabs.last();
    manager.activateTab(first);
    WindowId dividedId = windowId;
    if (two) dividedId = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Divided"), size});
    if (divided) {
        const auto left = manager.addTab(dividedId, {QStringLiteral("Left"), QStringLiteral("benchmark"), {}});
        manager.addTabToNewGroup(dividedId, {QStringLiteral("Right"), QStringLiteral("benchmark"), {}},
                                 manager.model().groupForTab(left), Placement::Right);
    }
    // The workspace builds and shows its windows from queued notifications.
    const auto exposed = [&](WindowId id) { const auto* window = workspace.window(id); return window && window->isExposed(); };
    QElapsedTimer started; started.start();
    while (!exposed(windowId) || (two && !exposed(dividedId))) {
        if (started.elapsed() > 10000) return 3;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    auto* mainWindow = workspace.window(windowId);
    quick::GroupItem* group = nullptr;
    glass_ui::TabFlow* flow = nullptr;
    glass_ui::TabItem* firstTab = nullptr;
    while (!flow || !firstTab || !firstTab->isVisible()) {
        group = mainWindow->contentItem()->findChild<quick::GroupItem*>();
        flow = group ? group->findChild<glass_ui::TabFlow*>() : nullptr;
        firstTab = flow ? findTabItem(flow, group->tabs()->number(first)) : nullptr;
        if (flow && firstTab && firstTab->isVisible()) break;
        if (started.elapsed() > 10000) return 3;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    // The first window paces the run; the other one updates on its own.
    QVector<QQuickWindow*> windows{mainWindow};
    if (two) {
        windows.prepend(workspace.window(dividedId));
        const auto corner = windows.first()->screen()->availableGeometry().topLeft();
        windows.first()->setPosition(corner); windows.last()->setPosition(corner + QPoint(size.width(), 0));
    }
    QQuickItem* strip = nullptr;
    if (scene == "rows") {
        strip = group->findChild<QQuickItem*>(QStringLiteral("TabStrip"));
        if (!strip || !strip->property("more").toBool()) return 3;
    }
    // Pressed on the first tab once the strip is laid out.
    const bool dragging = scene == "drag", everyFrame = divided || dragging || scene.startsWith("resize");
    const bool column = flow->arrangement() == glass_ui::TabFlow::Column;
    const auto stepOffset = [column](int distance) { return column ? QPoint(0, distance) : QPoint(distance, 0); };
    QPoint pressed;
    const auto pointer = [&](QEvent::Type type, QPoint local) {
        QMouseEvent event(type, QPointF(local), QPointF(windows.first()->mapToGlobal(local)), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(windows.first(), &event);
    };
    if (dragging) {
        pressed = firstTab->mapToScene(QPointF(firstTab->width() / 2, firstTab->height() / 2)).toPoint();
        pointer(QEvent::MouseButtonPress, pressed);
        pointer(QEvent::MouseMove, pressed + stepOffset(8));
        if (!flow->dragging()) return 3;
    }
    const auto split = divided ? manager.model().window(dividedId)->central->id : QUuid{};

    constexpr int warmUp = 30;
    struct Track { QList<double> swaps; qint64 previous = 0; int seen = 0; };
    QElapsedTimer clock; clock.start();
    QMutex mutex;
    std::vector<Track> tracks(size_t(windows.size()));
    QList<double> steps;
    bool warmed = false;
    for (qsizetype index = 0; index < windows.size(); ++index)
        QObject::connect(windows[index], &QQuickWindow::frameSwapped, windows[index], [&, index] {
            QMutexLocker lock(&mutex);
            auto& track = tracks[size_t(index)];
            const auto now = clock.nsecsElapsed();
            if (track.seen >= warmUp && track.swaps.size() < count) track.swaps.append((now - track.previous) / 1.e6);
            track.previous = now;
            ++track.seen;
        }, Qt::DirectConnection);
    bool failed = false;
    int frame = 0;
    bool stepping = false;
    QObject::connect(windows.first(), &QQuickWindow::frameSwapped, windows.first(), [&] {
        bool complete;
        {
            QMutexLocker lock(&mutex);
            complete = std::all_of(tracks.cbegin(), tracks.cend(), [&](const Track& track) { return track.swaps.size() >= count; });
            if (tracks.front().seen >= warmUp) warmed = true;
        }
        // quit() asks the windows to close first; the workspace hands closing to
        // the manager and refuses, which would cancel quitting.
        if (complete) { app.exit(0); return; }
        // A step sends queued events, a finished frame among them; it asks for
        // the next frame itself.
        if (stepping) return;
        const QScopedValueRollback guard(stepping, true);
        const bool turn = ++frame % 30 == 0;
        const QSize before = windows.first()->size();
        if (turn || everyFrame) {
            QElapsedTimer spent; spent.start();
            if (divided) manager.execute(QStringLiteral("layout.setRatio"), {{"node", split}, {"ratio", 0.5 + 0.2 * std::sin(frame / 20.)}}, dividedId);
            if (dragging) pointer(QEvent::MouseMove, pressed + stepOffset(qRound(300 * (1 - std::cos(frame / 40.)))));
            else if (scene.startsWith("resize")) windows.first()->resize(size - QSize(qRound(150 * (1 - std::cos(frame / 40.))), qRound(100 * (1 - std::cos(frame / 40.)))));
            else if (turn && strip) strip->setProperty("open", !strip->property("open").toBool());
            else if (turn && scene != "divider") manager.activateTab(frame / 30 % 2 ? second : first);
            QCoreApplication::sendPostedEvents();
            if (warmed) steps.append(spent.nsecsElapsed() / 1.e6);
        }
        // A new size brings its own frame, as when the user drags the edge.
        if (windows.first()->size() == before) windows.first()->update();
    }, Qt::QueuedConnection);
    if (two) QObject::connect(windows.last(), &QQuickWindow::frameSwapped, windows.last(), [&] { windows.last()->update(); }, Qt::QueuedConnection);
    QTimer::singleShot(60000, &app, [&] { failed = true; app.exit(3); });
    windows.first()->requestActivate();
    // The first frames went out while waiting; start the continuous cadence.
    for (auto* window : windows) window->update();
    const int result = app.exec();
    QMutexLocker lock(&mutex);
    const bool complete = !failed && !result;
    const qreal refresh = windows.first()->screen()->refreshRate();
    const double cycle = refresh > 0 ? 1000. / refresh : 0;
    const auto overTwo = [&](const Track& track) {
        return qint64(std::count_if(track.swaps.cbegin(), track.swaps.cend(), [&](double interval) { return cycle > 0 && interval > 2 * cycle; }));
    };
    // Refreshes that passed without new content. A resize submits the same
    // content more than once, so where every frame has a step, steps count.
    const auto shown = everyFrame ? std::min(steps.size(), tracks.front().swaps.size()) : tracks.front().swaps.size();
    const auto missed = [&](const Track& track, qsizetype frames) {
        const double total = std::accumulate(track.swaps.cbegin(), track.swaps.cend(), 0.);
        return cycle > 0 ? std::max<qint64>(0, qRound64(total / cycle) - frames) : 0;
    };
    QJsonObject report{
        {"commit", parser.value("commit")}, {"qt", qVersion()}, {"complete", complete}, {"exitCode", result}, {"timedOut", failed},
        {"scene", scene}, {"placement", placement}, {"tabs", tabCount},
        {"scope", "WindowManager and QuickWorkspace with menus, toolbars, status bar and plain QQuickItem content; the scene's step runs every 30 submissions (a divider, a drag or a resize every submission) while every frame is requested"},
        {"timing", "frameSwapped submission intervals and wall time of a step with its first queued work on the GUI thread; not compositor presentation, GPU execution or input latency"},
        {"refreshHz", refresh}, {"dpr", windows.first()->effectiveDevicePixelRatio()},
        {"logicalSize", QJsonArray{windows.first()->width(), windows.first()->height()}},
        {"submissionInterval", summary(tracks.front().swaps)}, {"overTwoRefreshCycles", overTwo(tracks.front())},
        {"shownFrames", shown}, {"missedRefreshes", missed(tracks.front(), shown)},
        {"stepWork", summary(steps)}};
    if (two) {
        report.insert("otherSubmissionInterval", summary(tracks.back().swaps));
        report.insert("otherMissedRefreshes", missed(tracks.back(), tracks.back().swaps.size()));
        report.insert("otherOverTwoRefreshCycles", overTwo(tracks.back()));
    }
    lock.unlock();
    if (!write(report, parser.value("out"))) return 2;
    return complete ? 0 : 3;
}
