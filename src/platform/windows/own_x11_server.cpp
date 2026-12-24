#include "x11/own_x11_server.hpp"

#include "handles.hpp"
#include "x11/x11_greeting.hpp"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtEndian>

#include <winsock2.h>

#include <iphlpapi.h>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

// The lower ones are for the X servers of the user, and VcXsrv lets everyone
// on this computer use display 0 without a cookie.
constexpr int firstDisplay = 10;
constexpr int lastDisplay = 99;
constexpr int firstPort = 6000;
constexpr int startMs = 15000;
constexpr int pollMs = 50;

// The process that listens at a port; 0: none.
DWORD listenerAt(int port)
{
    ULONG size = 0;
    GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
    std::vector<char> memory;
    do {
        memory.resize(size);
    } while (GetExtendedTcpTable(memory.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) == ERROR_INSUFFICIENT_BUFFER);
    const auto* table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(memory.data());
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        if (qFromBigEndian(quint16(table->table[i].dwLocalPort)) == port)
            return table->table[i].dwOwningPid;
    }
    return 0;
}

// Asks by taking it, as Windows does not list who listens in WSL, though both
// share their ports, and an SSH server there takes the same displays.
bool isFree(int port)
{
    QTcpSocket socket;
    socket.setProxy(QNetworkProxy::NoProxy);
    return socket.bind(QHostAddress::AnyIPv4, quint16(port), QAbstractSocket::DontShareAddress);
}

// As xauth writes it, for every address and display.
QByteArray authority(const QByteArray& cookie)
{
    QByteArray result("\xff\xff", 2);
    for (const QByteArray& part : {QByteArray(), QByteArray(), QByteArray(x11_greeting::protocol), cookie}) {
        char size[2];
        qToBigEndian(quint16(part.size()), size);
        result += QByteArray(size, 2) + part;
    }
    return result;
}

} // namespace

struct OwnX11Server::Private {
    QTemporaryDir directory;
    QByteArray cookie;
    int display = 0;
    windows::UniqueHandle process;
    windows::UniqueHandle job; // Ends the process when it is closed, by whomever.
};

OwnX11Server::OwnX11Server(std::unique_ptr<Private> d) : d_(std::move(d)) {}

OwnX11Server::~OwnX11Server()
{
    d_->job.reset();
    WaitForSingleObject(d_->process.get(), startMs); // It has files open in the directory.
}

QString OwnX11Server::installed()
{
    QStringList directories;
    for (const char* variable : {"ProgramW6432", "ProgramFiles", "ProgramFiles(x86)"})
        directories << qEnvironmentVariable(variable) + u"/VcXsrv"_s;
    const QString there = QStandardPaths::findExecutable(u"vcxsrv"_s, directories);
    return there.isEmpty() ? QStandardPaths::findExecutable(u"vcxsrv"_s) : there;
}

std::unique_ptr<OwnX11Server> OwnX11Server::start(const QString& program)
{
    auto d = std::make_unique<Private>();
    d->cookie.resize(x11_greeting::cookieSize);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32*>(d->cookie.data()), d->cookie.size() / sizeof(quint32));
    QFile file(d->directory.filePath(u"authority"_s));
    if (!file.open(QIODevice::WriteOnly) || file.write(authority(d->cookie)) < 0 || !file.flush())
        return nullptr;
    file.close(); // VcXsrv does not read a file that somebody may still write to.
    d->job.reset(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(d->job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits));

    const auto native = [](const QString& path) { return u'"' + QDir::toNativeSeparators(path) + u'"'; };
    const QDeadlineTimer deadline(startMs);
    for (d->display = firstDisplay; d->display <= lastDisplay && !deadline.hasExpired(); ++d->display) {
        const int port = firstPort + d->display;
        if (!isFree(port))
            continue;
        const QStringList words{native(program), u':' + QString::number(d->display), u"-multiwindow"_s, u"-clipboard"_s, u"-noreset"_s,
                                u"-notrayicon"_s, u"-silent-dup-error"_s, u"-dpi"_s, u"auto"_s, u"-auth"_s, native(file.fileName()),
                                u"-logfile"_s, native(d->directory.filePath(u"log"_s))};
        std::wstring command = words.join(u' ').toStdWString();
        STARTUPINFOW startup{.cb = sizeof(startup)};
        PROCESS_INFORMATION started{};
        if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &startup, &started))
            return nullptr;
        const windows::UniqueHandle thread(started.hThread);
        d->process.reset(started.hProcess);
        AssignProcessToJobObject(d->job.get(), d->process.get());
        ResumeThread(thread.get());
        while (WaitForSingleObject(d->process.get(), pollMs) == WAIT_TIMEOUT && !deadline.hasExpired()) {
            const DWORD listener = listenerAt(port);
            if (listener == started.dwProcessId)
                return std::unique_ptr<OwnX11Server>(new OwnX11Server(std::move(d)));
            // Without the port it would go on for nobody.
            if (listener)
                TerminateProcess(d->process.get(), 0);
        }
    }
    return nullptr;
}

int OwnX11Server::display() const { return d_->display; }
bool OwnX11Server::running() const { return WaitForSingleObject(d_->process.get(), 0) == WAIT_TIMEOUT; }
const QByteArray& OwnX11Server::cookie() const { return d_->cookie; }
QString OwnX11Server::authorityFile() const { return d_->directory.filePath(u"authority"_s); }

} // namespace muxora
