#include "control/terminal_info.hpp"

#include "terminal/terminal_pane.hpp"

#include <window_system/window_manager.hpp>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

QString typeOf(const TerminalSession& session, const window_system::TabOptions& options)
{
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
    const QString target = options.state.value(u"target"_s).toString();
    const qsizetype scheme = target.indexOf("://"_L1);
    return scheme > 0 ? target.first(scheme) : options.contentType.section(u'.', -1);
}

} // namespace

TerminalInfo terminalInfo(const TerminalPane& pane, const window_system::TabOptions& options)
{
    const TerminalSession& session = pane.session();
    const auto size = session.terminal()->access([](const terminal_core::Terminal& terminal) { return terminal.bufferSize(); });
    return {.type = typeOf(session, options),
            .status = session.retrying() ? u"retrying"_s
                : session.connecting()   ? u"connecting"_s
                : session.running()      ? u"connected"_s
                : session.waiting()      ? u"waiting"_s
                                         : u"disconnected"_s,
            .directory = session.reportedDirectory(),
            .columns = size.columns,
            .rows = size.rows};
}

} // namespace muxora
