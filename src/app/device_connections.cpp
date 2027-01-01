#include "device_connections.hpp"

#include "devices/serial_transport.hpp"
#include "devices/tcp_transport.hpp"
#include "devices/telnet_protocol.hpp"

#include <QCoreApplication>
#include <QIODevice>
#include <QPointer>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

DeviceConnections::DeviceConnections(WindowManager& windows, QuickWorkspace& workspace, const QString& contentType, QObject* parent)
    : QObject(parent)
    , windows_(windows)
    , workspace_(workspace)
{
    addCommands(contentType);
}

std::unique_ptr<TerminalTransport> DeviceConnections::open(PaneId pane, const TelnetTarget& target, const QByteArray& terminal,
                                                           const terminal_core::Size& size, TerminalTransport::Callbacks callbacks)
{
    auto transport = openTelnet(target, terminal, size, std::move(callbacks));
    connections_.insert(pane, {transport->access()});
    return transport;
}

std::unique_ptr<TerminalTransport> DeviceConnections::open(PaneId pane, const RawTarget& target, TerminalTransport::Callbacks callbacks)
{
    forget(pane);
    return openRaw(target, std::move(callbacks));
}

std::unique_ptr<TerminalTransport> DeviceConnections::open(PaneId pane, const SerialTarget& target, TerminalTransport::Callbacks callbacks)
{
    const Connection before = connections_.value(pane);
    const SerialTarget used = before.asked == target ? *before.used : target;
    auto transport = openSerial(used, std::move(callbacks));
    connections_.insert(pane, {transport->access(), target, used});
    return transport;
}

void DeviceConnections::chooseBaudRate(WindowId window, const QString& port, int first, std::function<void(int baudRate)> chosen)
{
    PickRequest request;
    request.name = u"BaudRatePicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Baud rate of %1").arg(port);
    request.placeholder = QCoreApplication::translate("Muxora", "Choose, or type another one…");
    QList<int> rates = SerialTarget::usualBaudRates();
    rates.removeOne(first);
    rates.prepend(first);
    for (const int rate : std::as_const(rates))
        request.items.append({QString::number(rate), QString::number(rate), {}, {}});
    request.typed = [items = request.items](const QString& text) -> std::optional<PickRequest::Typed> {
        const int rate = text.trimmed().toInt();
        const QString id = QString::number(rate);
        if (rate <= 0)
            return {};
        return PickRequest::Typed{{id, id, {}, {}}, std::ranges::find(items, id, &PickRequest::Item::id) != items.end()};
    };
    request.picked = [chosen = std::move(chosen)](const QString& rate) { chosen(rate.toInt()); };
    workspace_.pick(window, std::move(request));
}

bool DeviceConnections::applyBaudRate(WindowId window, PaneId pane, const QString& port, int rate)
{
    if (rate <= 0 || !isAt(pane, port))
        return false;
    const auto done = [self = QPointer(this), window, pane, port, rate](const QString& error) {
        if (!self || !self->isAt(pane, port))
            return;
        if (!error.isEmpty()) {
            self->windows_.setStatus(window, QCoreApplication::translate("Muxora", "%1 does not work at %2 baud: %3").arg(port).arg(rate).arg(error));
            return;
        }
        SerialTarget& used = *self->connections_[pane].used;
        used.baudRate = rate;
        emit self->baudRateChanged(pane, used);
    };
    const bool open = connections_[pane].access([done, rate](QIODevice& device) {
        QMetaObject::invokeMethod(qApp, [done, error = setBaudRate(device, rate)] { done(error); });
    });
    if (!open)
        done({}); // For the next time.
    return true;
}

bool DeviceConnections::changeBaudRate(const CommandContext& context)
{
    const SerialTarget& now = *connections_[context.pane].used;
    if (context.args.contains(u"baudRate"_s)) {
        return applyBaudRate(context.window, context.pane, now.port, context.args.value(u"baudRate"_s).toInt());
    }
    chooseBaudRate(context.window, now.port, now.baudRate, [self = QPointer(this), window = context.window, pane = context.pane, port = now.port](int rate) {
        if (self)
            self->applyBaudRate(window, pane, port, rate);
    });
    return true;
}

bool DeviceConnections::isAt(PaneId pane, const QString& port) const
{
    const auto found = connections_.constFind(pane);
    return found != connections_.constEnd() && found->used && found->used->port == port;
}

void DeviceConnections::addCommands(const QString& contentType)
{
    enum class For { Telnet, Serial, Both };
    int order = 50; // After those that all terminals have.
    const auto add = [&](const QString& id, const QString& title, For kind, const std::function<bool(const CommandContext&)>& run,
                         QVector<CommandArgument> arguments = {}) {
        const auto applies = [this, kind](const CommandContext& context) {
            const auto found = connections_.constFind(context.pane);
            return found != connections_.constEnd() && (kind == For::Both || found->used.has_value() == (kind == For::Serial));
        };
        const bool startsGroup = order == 50;
        windows_.commands().add({.id = id, .title = title, .category = u"terminal"_s,
                                 .enabled = applies,
                                 .execute = run,
                                 .contextMenus = {{ContextMenuTarget::Pane, {}, contentType, order++, startsGroup}},
                                 .visible = applies,
                                 .arguments = std::move(arguments)});
    };
    const auto telnet = [this](TelnetProtocol::Command command) {
        return [this, command](const CommandContext& context) {
            connections_[context.pane].access([command](QIODevice& socket) { socket.write(TelnetProtocol::message(command)); });
            return true;
        };
    };
    add(u"terminal.sendBreak"_s, QCoreApplication::translate("Muxora", "Send break"), For::Both,
        [this, telnetBreak = telnet(TelnetProtocol::Command::Break)](const CommandContext& context) {
            if (const Connection& connection = connections_[context.pane]; connection.used) {
                connection.access(&sendBreak);
                return true;
            }
            return telnetBreak(context);
        });
    add(u"terminal.changeBaudRate"_s, QCoreApplication::translate("Muxora", "Change baud rate…"), For::Serial,
        [this](const CommandContext& context) { return changeBaudRate(context); },
        {{u"baudRate"_s, CommandArgument::Type::Integer,
          QCoreApplication::translate("Muxora", "Serial port baud rate in bits per second; asks when omitted.")}});
    add(u"terminal.telnet.interrupt"_s, QCoreApplication::translate("Muxora", "Telnet: interrupt process"), For::Telnet,
        telnet(TelnetProtocol::Command::Interrupt));
    add(u"terminal.telnet.abortOutput"_s, QCoreApplication::translate("Muxora", "Telnet: abort output"), For::Telnet,
        telnet(TelnetProtocol::Command::AbortOutput));
    add(u"terminal.telnet.areYouThere"_s, QCoreApplication::translate("Muxora", "Telnet: are you there"), For::Telnet,
        telnet(TelnetProtocol::Command::AreYouThere));
}

} // namespace muxora
