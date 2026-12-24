#include "x11_server.hpp"

#include "own_x11_server.hpp"
#include "x11_greeting.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QNetworkProxy>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <mutex>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int firstPort = 6000; // Of display 0.
constexpr int answerMs = 300; // This computer answers at once, or tries again for seconds.
constexpr int xauthMs = 5000;
constexpr auto unusedSeconds = "60"; // After which the X server forgets a cookie that nobody uses.

std::mutex mutex; // Held while one is started, for which others wait.
X11Settings current;
std::weak_ptr<X11Server> started;

QString programOf(const X11Settings& settings)
{
    return settings.program.isEmpty() ? OwnX11Server::installed() : settings.program;
}

} // namespace

X11Server::X11Server(const QString& host, int display) : host_(host), display_(display) {}
X11Server::~X11Server() = default;

int X11Server::port() const { return firstPort + display_; }

void X11Server::setUp(const X11Settings& wanted)
{
    const std::lock_guard lock(mutex);
    if (std::exchange(current, wanted) != wanted)
        started.reset(); // Goes on for those that use it.
}

std::shared_ptr<X11Server> X11Server::running(const X11Settings& settings)
{
    static const QRegularExpression written(u"^(?:[a-z]+/)?(.*):(\\d+)(?:\\.\\d+)?$"_s);
    const QString named = settings.display.isEmpty() ? qEnvironmentVariable("DISPLAY", u":0"_s) : settings.display;
    const auto display = written.match(named);
    if (!display.hasMatch())
        return nullptr;
    const QString host = display.captured(1);
    std::shared_ptr<X11Server> server(new X11Server(host.isEmpty() || host == "unix"_L1 ? u"127.0.0.1"_s : host, display.captured(2).toInt()));
    QTcpSocket socket;
    socket.setProxy(QNetworkProxy::NoProxy);
    socket.connectToHost(server->host_, quint16(server->port()));
    return socket.waitForConnected(answerMs) ? server : nullptr;
}

bool X11Server::available()
{
    X11Settings now;
    {
        const std::lock_guard lock(mutex);
        now = current;
    }
    return (now.display.isEmpty() && !programOf(now).isEmpty()) || running(now);
}

std::shared_ptr<X11Server> X11Server::get(QString* error)
{
    const std::lock_guard lock(mutex);
    if (auto server = started.lock(); server && server->own_->running())
        return server;
    const QString program = programOf(current);
    std::shared_ptr<X11Server> server = running(current);
    if (!server && current.display.isEmpty() && !program.isEmpty()) {
        if (auto own = OwnX11Server::start(program)) {
            server.reset(new X11Server(u"127.0.0.1"_s, own->display()));
            server->own_ = std::move(own);
            started = server;
        }
    }
    if (!server) {
        *error = program.isEmpty() || !current.display.isEmpty()
            ? QCoreApplication::translate("Muxora", "There is no X server on this computer that shows windows.")
            : QCoreApplication::translate("Muxora", "The X server could not be started: %1").arg(program);
        return nullptr;
    }
    const QString beside = program.isEmpty() ? QString() : QStandardPaths::findExecutable(u"xauth"_s, {QFileInfo(program).path()});
    server->xauth_ = beside.isEmpty() ? QStandardPaths::findExecutable(u"xauth"_s) : beside;
    return server;
}

std::optional<QByteArray> X11Server::cookie(bool trusted) const
{
    if (trusted && own_)
        return own_->cookie();
    const QString display = host_ + u':' + QString::number(display_);
    const auto ask = [&](const QStringList& arguments) -> std::optional<QByteArray> {
        QProcess process;
        if (own_) {
            QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
            environment.insert(u"XAUTHORITY"_s, own_->authorityFile());
            process.setProcessEnvironment(environment);
        }
        process.start(xauth_, arguments);
        if (!process.waitForFinished(xauthMs) || process.exitCode() != 0)
            return {};
        // "NAME  MIT-MAGIC-COOKIE-1  0123…", one line for each it knows.
        for (const QByteArray& line : process.readAllStandardOutput().split('\n')) {
            const QByteArrayList words = line.simplified().split(' ');
            if (words.size() == 3 && words.at(1) == x11_greeting::protocol)
                return QByteArray::fromHex(words.at(2));
        }
        return QByteArray();
    };
    if (trusted) // Many X servers let everyone in who is on this computer.
        return xauth_.isEmpty() ? QByteArray() : ask({u"list"_s, display}).value_or(QByteArray());
    const QTemporaryDir directory;
    const QString file = directory.filePath(u"cookie"_s);
    if (xauth_.isEmpty()
        || !ask({u"-f"_s, file, u"generate"_s, display, QLatin1StringView(x11_greeting::protocol), u"untrusted"_s, u"timeout"_s, QLatin1StringView(unusedSeconds)}))
        return {};
    const auto made = ask({u"-f"_s, file, u"list"_s});
    return made && !made->isEmpty() ? made : std::nullopt;
}

} // namespace muxora
