#include "shell_command.hpp"

#include <QEventLoop>
#include <QStringDecoder>
#include <QTcpSocket>
#include <QThread>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr qint64 most = 256 * 1024; // On the way in each direction.
constexpr int mostErrors = 4 * 1024;
constexpr int endMs = 2000; // For a command to end by itself once there is nothing to read.

void pass(QIODevice& from, QIODevice& to)
{
    while (from.bytesAvailable() > 0 && to.bytesToWrite() < most)
        to.write(from.read(most));
}

// Commands of the system write in its own encoding, others often in UTF-8.
QString decoded(const QByteArray& text)
{
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString read = utf8(text);
#ifdef Q_OS_WIN
    if (utf8.hasError()) {
        DWORD encoding = 0;
        GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, LOCALE_IDEFAULTCODEPAGE | LOCALE_RETURN_NUMBER,
                        reinterpret_cast<wchar_t*>(&encoding), sizeof(encoding) / sizeof(wchar_t));
        std::wstring wide(size_t(text.size()), L'\0');
        wide.resize(size_t(MultiByteToWideChar(encoding, 0, text.constData(), int(text.size()), wide.data(), int(wide.size()))));
        return QString::fromStdWString(wide);
    }
#endif
    return read;
}

} // namespace

void runInShell(QProcess& process, const QString& command)
{
#ifdef Q_OS_WIN
    process.setProgram(qEnvironmentVariable("ComSpec", u"cmd.exe"_s));
    // With /s it takes off just these quotes, whatever the command has.
    process.setNativeArguments(u"/d /s /c \""_s + command + u'"');
#else
    process.setProgram(qEnvironmentVariable("SHELL", u"/bin/sh"_s));
    process.setArguments({u"-c"_s, command});
#endif
}

CommandSocket CommandSocket::start(const QString& command)
{
    CommandSocket result;
    auto [ours, theirs] = socketPair();
    result.socket_ = std::move(ours);
    QThread* thread = QThread::create([command, errors = result.errors_, handle = theirs.release()] {
        QTcpSocket socket;
        socket.setReadBufferSize(most);
        socket.setSocketDescriptor(qintptr(handle));
        QProcess process;
        runInShell(process, command);
        QEventLoop loop;
        const auto in = [&] { pass(socket, process); };
        const auto out = [&] { pass(process, socket); };
        QObject::connect(&socket, &QTcpSocket::readyRead, &loop, in);
        QObject::connect(&process, &QProcess::bytesWritten, &loop, in);
        QObject::connect(&process, &QProcess::readyReadStandardOutput, &loop, out);
        QObject::connect(&socket, &QTcpSocket::bytesWritten, &loop, out);
        QObject::connect(&process, &QProcess::readyReadStandardError, &loop, [&] {
            const std::lock_guard lock(errors->mutex);
            errors->text = (errors->text + process.readAllStandardError()).right(mostErrors);
        });
        QObject::connect(&process, &QProcess::errorOccurred, &loop, [&](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart)
                return;
            const std::lock_guard lock(errors->mutex);
            errors->text = process.errorString().toLocal8Bit();
            loop.quit();
        });
        QObject::connect(&process, &QProcess::finished, &loop, &QEventLoop::quit);
        QObject::connect(&socket, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
        process.start();
        if (process.state() != QProcess::NotRunning) // It may have failed at once.
            loop.exec();
        out();
        socket.disconnectFromHost();
        if (socket.state() != QAbstractSocket::UnconnectedState)
            socket.waitForDisconnected(endMs);
        process.closeWriteChannel();
        if (process.state() != QProcess::NotRunning && !process.waitForFinished(endMs)) {
            process.kill();
            process.waitForFinished();
        }
    });
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
    return result;
}

QString CommandSocket::errors() const
{
    const std::lock_guard lock(errors_->mutex);
    return decoded(errors_->text).trimmed();
}

} // namespace muxora
