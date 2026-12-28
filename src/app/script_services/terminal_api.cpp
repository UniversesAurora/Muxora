// SPDX-License-Identifier: MIT
#include "terminal_api.hpp"

#include "service_arguments.hpp"
#include "terminal/terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system_lua/script_host.hpp>

#include <QCoreApplication>
#include <QHash>
#include <QKeySequence>
#include <QPointer>
#include <QQueue>
#include <QThreadPool>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <utility>
#include <vector>

namespace muxora {
namespace {

using namespace Qt::StringLiterals;
using namespace window_system;
using lua_runtime::ScriptResult;
using terminal_core::Cell;
using terminal_core::KeyInput;
using terminal_core::Terminal;

// Output comes in batches, or many terminals that write at once would keep the
// scripts from anything else: 200 in a second, and 10 of one terminal.
constexpr int batchIntervalMs = 100;
constexpr int batchesAtOnce = 20;
constexpr int maximumHeldLines = 4096; // Of a terminal while its batch waits.
constexpr int maximumHeldEvents = 64;
constexpr int defaultWaitMs = 10'000;
constexpr int maximumWaitMs = 30'000;

ScriptResult failure(QString message) { return {false, {}, std::move(message)}; }
ScriptResult success(QVariant value = true) { return {true, {std::move(value)}, {}}; }

QString idText(const QUuid &id) { return id.toString(QUuid::WithoutBraces); }

bool isText(const QVariant &value) { return value.metaType().id() == QMetaType::QString; }

// Lua gives numbers of either kind.
std::optional<qint64> integer(const QVariant &value) {
    constexpr double most = 1LL << 53; // Up to there each one has its own double.
    const int type = value.metaType().id();
    if (type != QMetaType::Int && type != QMetaType::LongLong && type != QMetaType::Double)
        return std::nullopt;
    const double number = value.toDouble();
    if (!(number >= -most && number <= most) || number != std::floor(number))
        return std::nullopt;
    return qint64(number);
}

// A table with options, all of which are known. An empty one for nil.
std::optional<QVariantMap> options(const QVariant &value, const QStringList &known) {
    if (value.isNull())
        return QVariantMap();
    const QVariantMap map = value.toMap();
    const auto names = map.keys();
    if (value.metaType().id() != QMetaType::QVariantMap
        || !std::ranges::all_of(names, [&](const QString &name) { return known.contains(name); }))
        return std::nullopt;
    return map;
}

QVariantList values(const QStringList &texts) { return QVariantList(texts.cbegin(), texts.cend()); }

QString typeOf(const TerminalSession &session, const TabOptions &terminal) {
    if (const auto protocol = session.protocol()) {
        switch (*protocol) {
        case TerminalTransport::Protocol::Local: return u"local"_s;
        case TerminalTransport::Protocol::Ssh: return u"ssh"_s;
        case TerminalTransport::Protocol::Telnet: return u"telnet"_s;
        case TerminalTransport::Protocol::Raw: return u"raw"_s;
        case TerminalTransport::Protocol::Serial: return u"serial"_s;
        }
    }
    // Devices are the target of a terminal like servers before they connect.
    const QString target = terminal.state.value(u"target"_s).toString();
    const qsizetype scheme = target.indexOf("://"_L1);
    return scheme > 0 ? target.first(scheme) : terminal.contentType.section(u'.', -1);
}

QString statusOf(const TerminalSession &session) {
    return session.retrying() ? u"retrying"_s
        : session.running()   ? u"connected"_s
        : session.waiting()   ? u"waiting"_s
                              : u"disconnected"_s;
}

QVariantMap describe(const terminal_core::CellContent &content) {
    using terminal_core::Underline;
    const Cell &look = content.look;
    const auto color = [](terminal_core::Rgb value, const QString &none) {
        return value ? u"#%1"_s.arg(value & 0xffffff, 6, 16, QLatin1Char('0')) : none;
    };
    const auto has = [&](Cell::Attribute attribute) { return (look.attributes & attribute) != 0; };
    const QString underline = look.underline == Underline::Single ? u"single"_s
        : look.underline == Underline::Double                      ? u"double"_s
        : look.underline == Underline::Curly                       ? u"curly"_s
        : look.underline == Underline::Dotted                      ? u"dotted"_s
        : look.underline == Underline::Dashed                      ? u"dashed"_s
                                                                   : u"none"_s;
    QVariantMap cell{
        {u"text"_s, content.text},
        {u"width"_s, int(look.columns)},
        {u"fg"_s, color(look.foreground, u"foreground"_s)},
        {u"bg"_s, color(look.background, u"background"_s)},
        {u"bold"_s, has(Cell::Bold)},
        {u"italic"_s, has(Cell::Italic)},
        {u"faint"_s, has(Cell::Faint)},
        {u"blink"_s, has(Cell::Blink)},
        {u"inverse"_s, has(Cell::Inverse)},
        {u"invisible"_s, has(Cell::Invisible)},
        {u"strikethrough"_s, has(Cell::StrikeOut)},
        {u"overline"_s, has(Cell::Overline)},
        {u"underline"_s, underline},
    };
    if (look.underlineColor)
        cell.insert(u"underline_color"_s, color(look.underlineColor, {}));
    if (!content.hyperlink.isEmpty())
        cell.insert(u"hyperlink"_s, content.hyperlink);
    return cell;
}

// Each text is a character that stands for itself, or keys as for shortcuts.
std::optional<QList<KeyInput>> keysOf(const QVariant &value) {
    const QVariantList texts = isText(value) ? QVariantList{value} : value.toList();
    QList<KeyInput> keys;
    for (const QVariant &each : texts) {
        const QString text = each.toString();
        if (!isText(each) || text.isEmpty())
            return std::nullopt;
        if (text.size() == 1) {
            const QChar character = text.front();
            keys.append({.key = Qt::Key(character.toUpper().unicode()),
                         .modifiers = character.isUpper() ? Qt::ShiftModifier : Qt::NoModifier,
                         .text = text});
            continue;
        }
        const QKeySequence sequence = window_system_lua::parseKeySequence(text);
        if (sequence.isEmpty())
            return std::nullopt;
        for (int i = 0; i < sequence.count(); ++i) {
            const Qt::Key key = sequence[i].key();
            const Qt::KeyboardModifiers modifiers = sequence[i].keyboardModifiers();
            const bool types = key < Qt::Key_Escape && !(modifiers & ~Qt::ShiftModifier);
            const QChar character(types ? ushort(key) : ushort(0));
            keys.append({.key = key,
                         .modifiers = modifiers,
                         .text = types ? QString(modifiers & Qt::ShiftModifier ? character : character.toLower()) : QString()});
        }
    }
    return keys.isEmpty() ? std::nullopt : std::optional(keys);
}

} // namespace

struct TerminalApi::Private {
    // Lines come on the threads of the terminals.
    struct Lines {
        std::mutex mutex;
        QStringList lines;
        int merged = 0;    // Batches that this one has taken in.
        bool held = false; // It was to be sent already.
    };

    struct Subscription {
        QString id;
        PaneId pane;
        QPointer<TerminalPane> terminal;
        QString callback;
        std::vector<QMetaObject::Connection> connections;
        std::shared_ptr<Lines> output; // Only for on_output.
        quint64 watcher = 0;
        QQueue<QVariantMap> events;
        quint64 job = 0;       // While the callback runs.
        bool ended = false;    // The program, and the script knows.
        bool retired = false;  // Gets nothing new any more.
    };
    using SubscriptionPointer = std::shared_ptr<Subscription>;

    struct Wait {
        QPointer<TerminalPane> terminal;
        quint64 watcher = 0;
        QTimer timer;
    };

    // Returns none when the arguments are wrong. They come without the pane.
    using Method = std::optional<ScriptResult> (Private::*)(TerminalPane &, PaneId, const QVariantList &);
    struct Description {
        Method method;
        QString arguments;
    };

    Private(TerminalApi *api, WindowManager &windows) : q(api), manager(windows) {
        batches.setInterval(batchIntervalMs);
        connect(&batches, &QTimer::timeout, q, [this] { sendBatches(); });
    }

    TerminalApi *q;
    WindowManager &manager;
    QPointer<QuickWorkspace> workspace;
    QPointer<lua_runtime::ScriptRuntime> runtime;
    std::vector<SubscriptionPointer> subscriptions; // The one that waited longest for output first.
    QHash<quint64, std::shared_ptr<Wait>> waits; // By job.
    QTimer batches;
    quint64 lastId = 0;
    QThreadPool readers; // The last here: it waits for its threads, which use the rest.

    // The active one of the window where the script was started, like
    // muxora.context(). None once that is closed, instead of another window's.
    std::optional<PaneId> currentPane(const QVariantMap &context) const {
        const WindowId window(context.value(u"window"_s).toString());
        if (!window.isNull() && !manager.model().window(window))
            return std::nullopt;
        return manager.context(window).pane;
    }

    TerminalPane *terminalIn(PaneId pane) const {
        return workspace ? qobject_cast<TerminalPane *>(workspace->content(pane)) : nullptr;
    }

    QVariantMap contextOf(PaneId pane) const {
        const LayoutModel &model = manager.model();
        const TabId tab = model.tabForPane(pane);
        const GroupId group = model.groupForTab(tab);
        QVariantMap context{{u"pane"_s, idText(pane)}};
        if (const auto *record = model.group(group)) {
            context.insert(u"tab"_s, idText(tab));
            context.insert(u"group"_s, idText(group));
            context.insert(u"window"_s, idText(record->windowId));
        }
        return context;
    }

    // Much text takes a while, and the interface is not to wait for it.
    template <typename Read>
    ScriptResult readLater(TerminalPane &pane, Read read) {
        readers.start([this, job = runtime->currentHostJob(),
                       terminal = pane.session().terminal(), read = std::move(read)]() mutable {
            ScriptResult result = success(terminal->access(read));
            // The terminal goes along: it may be the last to hold it, and its timers end only in their own thread.
            QMetaObject::invokeMethod(q, [this, job, terminal = std::move(terminal), result = std::move(result)] {
                if (runtime)
                    runtime->reply(job, result);
            }, Qt::QueuedConnection);
        });
        return ScriptResult::deferred();
    }

    // A terminal starts its program when it is first shown, and the script may
    // not wait for that.
    static void start(TerminalPane &pane) {
        if (!pane.started())
            pane.setSize(TerminalPane::unseenSize);
    }

    static ScriptResult write(TerminalPane &pane, const std::function<void(Terminal &)> &input) {
        start(pane);
        if (!pane.session().acceptsInput())
            return success(false);
        pane.view().stopMarking();
        pane.session().terminal()->access([&](Terminal &terminal) {
            terminal.scrollToBottom();
            input(terminal);
        });
        pane.session().terminal()->notifyChanged();
        return success(pane.session().acceptsInput());
    }

    ScriptResult list() const {
        QVariantList terminals;
        const LayoutModel &model = manager.model();
        for (const WindowId window : model.windowOrder())
            for (const TabId tab : model.orderedTabs(window))
                for (const PaneId id : model.panes(tab)) {
                    const TerminalPane *pane = terminalIn(id);
                    if (!pane)
                        continue;
                    const TabOptions shown = manager.paneOptions(id);
                    const auto size = pane->session().terminal()->access([](const Terminal &terminal) { return terminal.bufferSize(); });
                    terminals.append(QVariantMap{
                        {u"pane"_s, idText(id)},
                        {u"tab"_s, idText(tab)},
                        {u"window"_s, idText(window)},
                        {u"title"_s, shown.title},
                        {u"type"_s, typeOf(pane->session(), shown)},
                        {u"status"_s, statusOf(pane->session())},
                        {u"cols"_s, size.columns},
                        {u"rows"_s, size.rows},
                    });
                }
        return success(terminals);
    }

    std::optional<ScriptResult> size(TerminalPane &pane, PaneId, const QVariantList &) {
        const auto size = pane.session().terminal()->access([](const Terminal &terminal) { return terminal.bufferSize(); });
        return success(QVariantMap{{u"cols"_s, size.columns}, {u"rows"_s, size.rows}, {u"history"_s, size.historyRows}});
    }

    std::optional<ScriptResult> cursor(TerminalPane &pane, PaneId, const QVariantList &) {
        const auto cursor = pane.session().terminal()->access([](const Terminal &terminal) { return terminal.cursor(); });
        return success(QVariantMap{{u"row"_s, cursor.row}, {u"col"_s, cursor.column}, {u"visible"_s, cursor.visible}});
    }

    std::optional<ScriptResult> cell(TerminalPane &pane, PaneId, const QVariantList &args) {
        const auto row = integer(args.value(0)), column = integer(args.value(1));
        if (!row || !column)
            return std::nullopt;
        const auto content = pane.session().terminal()->access([&](const Terminal &terminal) {
            return terminal.cell(*row, int(std::clamp<qint64>(*column, -1, std::numeric_limits<int>::max())));
        });
        return success(content ? QVariant(describe(*content)) : QVariant());
    }

    static ScriptResult tooManyLines() {
        return failure(QCoreApplication::translate("Muxora", "At most %1 lines of a terminal can be read at once.").arg(maximumLines));
    }

    std::optional<ScriptResult> text(TerminalPane &pane, PaneId, const QVariantList &args) {
        const auto range = options(args.value(0), {u"from"_s, u"to"_s});
        if (!range)
            return std::nullopt;
        const int rows = pane.session().terminal()->access([](const Terminal &terminal) { return terminal.bufferSize().rows; });
        const auto from = integer(range->value(u"from"_s, 0)), to = integer(range->value(u"to"_s, rows - 1));
        if (!from || !to)
            return std::nullopt;
        if (*to - *from >= maximumLines)
            return tooManyLines();
        return readLater(pane, [from = *from, to = *to](const Terminal &terminal) { return values(terminal.rowTexts(from, to)); });
    }

    std::optional<ScriptResult> region(TerminalPane &pane, PaneId, const QVariantList &args) {
        const auto area = options(args.value(0), {u"row"_s, u"col"_s, u"rows"_s, u"cols"_s});
        if (!area)
            return std::nullopt;
        const auto row = integer(area->value(u"row"_s)), column = integer(area->value(u"col"_s));
        const auto rows = integer(area->value(u"rows"_s)), columns = integer(area->value(u"cols"_s));
        if (!row || !column || !rows || !columns || *column < 0 || *rows < 0 || *columns < 0)
            return std::nullopt;
        if (*rows > maximumLines)
            return tooManyLines();
        constexpr qint64 widest = std::numeric_limits<quint16>::max();
        return readLater(pane, [row = *row, last = *row + *rows - 1, column = int(std::min(*column, widest)),
                                columns = int(std::min(*columns, widest))](const Terminal &terminal) {
            return terminal.rowTexts(row, last, column, columns).join(u'\n');
        });
    }

    std::optional<ScriptResult> screen(TerminalPane &pane, PaneId, const QVariantList &) {
        return readLater(pane, [](const Terminal &terminal) {
            return terminal.rowTexts(0, terminal.bufferSize().rows - 1).join(u'\n');
        });
    }

    std::optional<ScriptResult> selection(TerminalPane &pane, PaneId, const QVariantList &) {
        return readLater(pane, [](const Terminal &terminal) { return terminal.selectedText(); });
    }

    static std::optional<ScriptResult> invalid(const QRegularExpression &expression) {
        if (expression.isValid())
            return std::nullopt;
        return failure(QCoreApplication::translate("Muxora", "The regular expression is not valid: %1").arg(expression.errorString()));
    }

    std::optional<ScriptResult> find(TerminalPane &pane, PaneId, const QVariantList &args) {
        const auto how = options(args.value(1), {u"regex"_s, u"case"_s, u"from"_s});
        if (!isText(args.value(0)) || !how)
            return std::nullopt;
        const QVariant regex = how->value(u"regex"_s, false), matchCase = how->value(u"case"_s, false);
        const auto from = integer(how->value(u"from"_s, std::numeric_limits<int>::min()));
        if (regex.metaType().id() != QMetaType::Bool || matchCase.metaType().id() != QMetaType::Bool || !from)
            return std::nullopt;
        const terminal_core::SearchPattern pattern{
            .text = args[0].toString(), .caseSensitive = matchCase.toBool(), .regularExpression = regex.toBool()};
        if (auto wrong = invalid(pattern.expression()))
            return wrong;
        return readLater(pane, [pattern, from = *from](const Terminal &terminal) {
            QVariantList found;
            for (const terminal_core::FoundText &each : terminal.find(pattern, from, maximumLines))
                found.append(QVariantMap{{u"row"_s, each.row},
                                         {u"col"_s, each.column},
                                         {u"end_row"_s, each.endRow},
                                         {u"end_col"_s, each.endColumn},
                                         {u"text"_s, each.text}});
            return found;
        });
    }

    std::optional<ScriptResult> send(TerminalPane &pane, PaneId, const QVariantList &args) {
        if (!isText(args.value(0)))
            return std::nullopt;
        return write(pane, [&](Terminal &terminal) { terminal.sendText(args[0].toString()); });
    }

    std::optional<ScriptResult> sendKeys(TerminalPane &pane, PaneId, const QVariantList &args) {
        const auto keys = keysOf(args.value(0));
        if (!keys)
            return std::nullopt;
        return write(pane, [&](Terminal &terminal) {
            for (KeyInput key : *keys) {
                terminal.sendKey(key);
                key.action = KeyInput::Action::Release;
                terminal.sendKey(key);
            }
        });
    }

    std::optional<ScriptResult> paste(TerminalPane &pane, PaneId, const QVariantList &args) {
        if (!isText(args.value(0)))
            return std::nullopt;
        return write(pane, [&](Terminal &terminal) { (void)terminal.paste(args[0].toString(), true); });
    }

    std::optional<ScriptResult> clear(TerminalPane &pane, PaneId, const QVariantList &) {
        pane.session().clear();
        return success();
    }

    std::optional<ScriptResult> scroll(TerminalPane &pane, PaneId, const QVariantList &args) {
        const auto lines = integer(args.value(0));
        if (!lines)
            return std::nullopt;
        constexpr qint64 most = std::numeric_limits<int>::max();
        pane.session().terminal()->access([&](Terminal &terminal) { terminal.scroll(int(std::clamp(*lines, -most, most))); });
        pane.session().terminal()->notifyChanged();
        return success();
    }

    std::optional<ScriptResult> expect(TerminalPane &pane, PaneId, const QVariantList &args) {
        const auto time = args.value(1).isNull() ? defaultWaitMs : readTimeoutMs(args[1], maximumWaitMs);
        if (args.value(0).toString().isEmpty() || !isText(args[0]) || !time)
            return std::nullopt;
        const QRegularExpression pattern(args[0].toString());
        if (auto wrong = invalid(pattern))
            return wrong;
        start(pane);
        const quint64 job = runtime->currentHostJob();
        const auto wait = std::make_shared<Wait>();
        wait->terminal = &pane;
        // It comes while the terminal is locked, maybe on another thread. None
        // comes after stopWatching(), so this is still there.
        const auto finish = [this, job](const ScriptResult &result) {
            QMetaObject::invokeMethod(q, [this, job, result] { finishWait(job, result); }, Qt::QueuedConnection);
        };
        wait->watcher = pane.session().awaitOutput(pattern, [finish](const terminal_core::UnreadMatch &match) {
            finish({true, {match.line, values(match.captured)}, {}});
        });
        wait->timer.callOnTimeout([finish, terminal = wait->terminal, watcher = wait->watcher] {
            if (terminal)
                terminal->session().stopWatching(watcher);
            finish({true, {QVariant(), u"timeout"_s}, {}}); // After what may have come just now.
        });
        connect(&pane, &QObject::destroyed, &wait->timer, [finish] {
            finish(failure(QCoreApplication::translate("Muxora", "The terminal was closed.")));
        });
        wait->timer.setSingleShot(true);
        wait->timer.start(*time);
        waits.insert(job, wait);
        return ScriptResult::interactive(); // It has a time limit of its own.
    }

    void finishWait(quint64 job, const std::optional<ScriptResult> &result) {
        const auto wait = waits.take(job);
        if (!wait)
            return;
        if (wait->terminal)
            wait->terminal->session().stopWatching(wait->watcher);
        if (result && runtime)
            runtime->reply(job, *result);
    }

    // Registers what connectTo() connects to the terminal.
    ScriptResult subscribe(TerminalPane &pane, PaneId id, const QString &callback,
                           const std::function<void(const SubscriptionPointer &)> &connectTo) {
        if (std::ranges::count(subscriptions, false, &Subscription::retired) >= maximumSubscriptions)
            return failure(QCoreApplication::translate("Muxora", "Scripts can have at most %1 terminal subscriptions.").arg(maximumSubscriptions));
        const auto subscription = std::make_shared<Subscription>();
        subscription->id = u"terminal.%1"_s.arg(++lastId);
        subscription->pane = id;
        subscription->terminal = &pane;
        subscription->callback = callback;
        subscriptions.push_back(subscription);
        connectTo(subscription);
        // After what connectTo() has connected to the same signal.
        subscription->connections.push_back(connect(&pane, &QObject::destroyed, q, [this, subscription] { retire(subscription); }));
        return success(subscription->id);
    }

    // Passes on what a signal of the session says.
    template <typename Signal, typename Describe>
    std::optional<ScriptResult> subscribeTo(TerminalPane &pane, PaneId id, const QVariantList &args, Signal signal, Describe describeEvent) {
        if (!isText(args.value(0)))
            return std::nullopt;
        return subscribe(pane, id, args[0].toString(), [&](const SubscriptionPointer &subscription) {
            subscription->connections.push_back(connect(&pane.session(), signal, q, [this, subscription, describeEvent](const auto &...values) {
                deliver(subscription, describeEvent(values...));
            }));
        });
    }

    std::optional<ScriptResult> onCommand(TerminalPane &pane, PaneId id, const QVariantList &args) {
        return subscribeTo(pane, id, args, &TerminalSession::commandFinished, [](const FinishedCommand &finished) {
            QVariantMap event{{u"command"_s, finished.command}, {u"duration_ms"_s, finished.durationMs}};
            if (finished.exitCode)
                event.insert(u"exit_code"_s, *finished.exitCode);
            if (finished.output)
                event.insert(u"output"_s, QVariant::fromValue(*finished.output));
            return event;
        });
    }

    std::optional<ScriptResult> onTitle(TerminalPane &pane, PaneId id, const QVariantList &args) {
        return subscribeTo(pane, id, args, &TerminalSession::titleReported,
                           [](const QString &title) { return QVariantMap{{u"title"_s, title}}; });
    }

    std::optional<ScriptResult> onDirectory(TerminalPane &pane, PaneId id, const QVariantList &args) {
        return subscribeTo(pane, id, args, &TerminalSession::directoryReported, [session = &pane.session()](const QString &) {
            return QVariantMap{{u"cwd"_s, session->reportedDirectory()}};
        });
    }

    std::optional<ScriptResult> onBell(TerminalPane &pane, PaneId id, const QVariantList &args) {
        return subscribeTo(pane, id, args, &TerminalSession::bellRang, [] { return QVariantMap(); });
    }

    // Once for each program, whether it ends or its terminal is closed.
    std::optional<ScriptResult> onExit(TerminalPane &pane, PaneId id, const QVariantList &args) {
        if (!isText(args.value(0)))
            return std::nullopt;
        return subscribe(pane, id, args[0].toString(), [&](const SubscriptionPointer &subscription) {
            const TerminalSession *session = &pane.session();
            subscription->connections.push_back(connect(&pane, &QObject::destroyed, q, [this, subscription] {
                if (!subscription->ended)
                    deliver(subscription, {{u"closed"_s, true}});
            }));
            subscription->connections.push_back(connect(session, &TerminalSession::started, q, [subscription] { subscription->ended = false; }));
            subscription->connections.push_back(connect(session, &TerminalSession::ended, q, [this, subscription](const TransportEnd &end) {
                subscription->ended = true;
                QVariantMap event{{u"closed"_s, false}, {u"error"_s, end.error}};
                if (end.exitCode)
                    event.insert(u"exit_code"_s, *end.exitCode);
                deliver(subscription, event);
            }));
        });
    }

    std::optional<ScriptResult> onOutput(TerminalPane &pane, PaneId id, const QVariantList &args) {
        const auto how = options(args.value(1), {u"pattern"_s});
        if (!isText(args.value(0)) || !how || (how->contains(u"pattern"_s) && !isText(how->value(u"pattern"_s))))
            return std::nullopt;
        const QRegularExpression pattern(how->value(u"pattern"_s).toString());
        if (auto wrong = invalid(pattern))
            return wrong;
        start(pane);
        return subscribe(pane, id, args[0].toString(), [&](const SubscriptionPointer &subscription) {
            subscription->output = std::make_shared<Lines>();
            subscription->watcher = pane.session().watchLines(pattern, [this, output = subscription->output](const QString &line) {
                const std::lock_guard lock(output->mutex);
                if (output->held || output->lines.size() == maximumHeldLines)
                    ++output->merged;
                output->held = false;
                if (output->lines.size() == maximumHeldLines)
                    output->lines.remove(0, maximumHeldLines / 2);
                output->lines.append(line);
                if (output->lines.size() == 1)
                    QMetaObject::invokeMethod(&batches, [this] {
                        if (!batches.isActive())
                            batches.start();
                    }, Qt::QueuedConnection);
            });
        });
    }

    void deliver(const SubscriptionPointer &subscription, const QVariantMap &event) {
        if (subscription->events.size() == maximumHeldEvents)
            subscription->events.dequeue();
        subscription->events.enqueue(event);
        sendEvent(*subscription);
    }

    // The next one, once the callback is done with the last.
    void sendEvent(Subscription &subscription) {
        if (subscription.job || subscription.events.isEmpty())
            return;
        QVariantMap event = subscription.events.head();
        // The rows as the callback finds them: more may have been written meanwhile.
        if (const QVariant output = event.take(u"output"_s); output.isValid() && subscription.terminal) {
            const auto rows = subscription.terminal->session().terminal()->access([&](const Terminal &terminal) {
                return terminal.rowsNow(output.value<terminal_core::CommandMark::LineRange>());
            });
            if (rows)
                event.insert(u"output"_s, QVariantMap{{u"from"_s, rows->from}, {u"to"_s, rows->to}});
        }
        if (run(subscription, event))
            subscription.events.dequeue();
        else if (!batches.isActive())
            batches.start(); // Tries again.
    }

    // One batch for each terminal that has any lines.
    void sendBatches() {
        int sent = 0;
        bool waiting = false;
        for (const SubscriptionPointer &subscription : std::vector(subscriptions)) {
            sendEvent(*subscription);
            waiting |= !subscription->events.isEmpty();
            if (!subscription->output)
                continue;
            Lines &output = *subscription->output;
            const std::lock_guard lock(output.mutex);
            if (output.lines.isEmpty())
                continue;
            if (sent == batchesAtOnce || subscription->job
                || !run(*subscription, {{u"lines"_s, values(output.lines)},
                                        {u"text"_s, output.lines.join(u'\n')},
                                        {u"dropped_batches"_s, output.merged}})) {
                output.held = true;
                waiting = true;
                continue;
            }
            ++sent;
            output.lines.clear();
            output.merged = 0;
            output.held = false;
            std::erase(subscriptions, subscription);
            subscriptions.push_back(subscription);
        }
        if (!waiting)
            batches.stop();
    }

    // False when Lua has too much to do. What else scripts do needs room too.
    bool run(Subscription &subscription, QVariantMap event) {
        if (runtime->pendingJobs() >= runtime->limits().maximumPendingJobs / 2)
            return false;
        event.insert(u"pane"_s, idText(subscription.pane));
        subscription.job = runtime->invoke(subscription.callback, contextOf(subscription.pane), event);
        return subscription.job != 0;
    }

    void finished(quint64 job, const ScriptResult &result) {
        const auto found = std::ranges::find(subscriptions, job, &Subscription::job);
        if (found == subscriptions.end())
            return;
        const SubscriptionPointer subscription = *found;
        subscription->job = 0;
        if (!result.ok) {
            cancel(subscription);
            emit q->scriptError(result.error);
            return;
        }
        sendEvent(*subscription);
        if (subscription->retired)
            retire(subscription);
    }

    // The callback still gets what waits for it.
    void retire(const SubscriptionPointer &subscription) {
        subscription->retired = true;
        for (const auto &connection : std::exchange(subscription->connections, {}))
            disconnect(connection);
        if (const quint64 watcher = std::exchange(subscription->watcher, 0); watcher && subscription->terminal)
            subscription->terminal->session().stopWatching(watcher);
        if (subscription->job || !subscription->events.isEmpty())
            return;
        if (subscription->output && !subscription->output->lines.isEmpty())
            return;
        if (std::erase(subscriptions, subscription) && runtime)
            runtime->releaseCallback(subscription->callback);
    }

    void cancel(const SubscriptionPointer &subscription) {
        subscription->events.clear();
        retire(subscription);
        // Only now does no thread add to it any more.
        subscription->output.reset();
        retire(subscription);
    }

    bool off(const QString &id) {
        const auto found = std::ranges::find(subscriptions, id, &Subscription::id);
        if (found == subscriptions.end() || (*found)->retired)
            return false;
        cancel(SubscriptionPointer(*found));
        return true;
    }
};

TerminalApi::TerminalApi(WindowManager &manager, QObject *parent)
    : QObject(parent), d(std::make_unique<Private>(this, manager)) {}

TerminalApi::~TerminalApi() { stop(); }

void TerminalApi::setWorkspace(QuickWorkspace *workspace) { d->workspace = workspace; }

void TerminalApi::setRuntime(lua_runtime::ScriptRuntime *runtime) {
    stop();
    if (d->runtime)
        disconnect(d->runtime, nullptr, this, nullptr);
    d->runtime = runtime;
    if (!runtime)
        return;
    connect(runtime, &lua_runtime::ScriptRuntime::finished, this,
            [this](quint64 job, const ScriptResult &result) { d->finished(job, result); });
    connect(runtime, &lua_runtime::ScriptRuntime::hostCallCancelled, this,
            [this](quint64 job) { d->finishWait(job, std::nullopt); });
}

ScriptResult TerminalApi::invoke(const QString &method, QVariantList args, const QVariantMap &context) {
    static const QHash<QString, Private::Description> methods{
        {u"size"_s, {&Private::size, {}}},
        {u"cursor"_s, {&Private::cursor, {}}},
        {u"text"_s, {&Private::text, u"{ from, to }"_s}},
        {u"cell"_s, {&Private::cell, u"row, col"_s}},
        {u"region"_s, {&Private::region, u"{ row, col, rows, cols }"_s}},
        {u"screen"_s, {&Private::screen, {}}},
        {u"selection"_s, {&Private::selection, {}}},
        {u"find"_s, {&Private::find, u"text, { regex, case, from }"_s}},
        {u"send"_s, {&Private::send, u"text"_s}},
        {u"send_keys"_s, {&Private::sendKeys, u"keys"_s}},
        {u"paste"_s, {&Private::paste, u"text"_s}},
        {u"clear"_s, {&Private::clear, {}}},
        {u"scroll"_s, {&Private::scroll, u"lines"_s}},
        {u"expect"_s, {&Private::expect, u"pattern, timeout_ms"_s}},
        {u"on_output"_s, {&Private::onOutput, u"fn, { pattern }"_s}},
        {u"on_command"_s, {&Private::onCommand, u"fn"_s}},
        {u"on_title"_s, {&Private::onTitle, u"fn"_s}},
        {u"on_cwd"_s, {&Private::onDirectory, u"fn"_s}},
        {u"on_bell"_s, {&Private::onBell, u"fn"_s}},
        {u"on_exit"_s, {&Private::onExit, u"fn"_s}},
    };
    if (!d->runtime || !d->workspace)
        return failure(QCoreApplication::translate("Muxora", "Script services have been closed."));
    const QString name = method.section(u'.', 1);
    if (name == u"list")
        return d->list();
    if (name == u"off")
        return success(d->off(args.value(0).toString()));
    if (name == u"current") {
        const auto current = d->currentPane(context);
        if (!current)
            return failure(QCoreApplication::translate("Muxora", "Source window no longer exists."));
        return success(d->terminalIn(*current) ? QVariant(idText(*current)) : QVariant());
    }
    const auto found = methods.constFind(name);
    if (found == methods.cend())
        return failure(QCoreApplication::translate("Muxora", "Unknown script service: %1").arg(method));
    // The pane may be left out where nobody could take the next one for it.
    std::optional<PaneId> id;
    if (args.value(0).isNull() || isText(args[0])) {
        const QVariant pane = args.isEmpty() ? QVariant() : args.takeFirst();
        if (!pane.isNull())
            id = PaneId(pane.toString());
    }
    if (!id) {
        id = d->currentPane(context);
        if (!id)
            return failure(QCoreApplication::translate("Muxora", "Source window no longer exists."));
    }
    TerminalPane *terminal = d->terminalIn(*id);
    if (!terminal)
        return failure(QCoreApplication::translate("Muxora", "There is no such terminal."));
    if (auto result = (d.get()->*found->method)(*terminal, *id, args))
        return *std::move(result);
    return failure(QCoreApplication::translate("Muxora", "%1 needs other arguments: %2").arg(method, u"pane, "_s + found->arguments));
}

void TerminalApi::stop() {
    const auto jobs = d->waits.keys();
    for (const quint64 job : jobs)
        d->finishWait(job, std::nullopt);
    for (const auto &subscription : std::vector(d->subscriptions)) {
        subscription->job = 0; // It ends with the script.
        d->cancel(subscription);
    }
}

int TerminalApi::activeCount() const { return int(d->subscriptions.size() + d->waits.size()); }

} // namespace muxora
