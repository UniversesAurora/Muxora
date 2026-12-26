// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QThread>
#include <cstdio>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif
int main(int argc, char **argv) {
#ifdef Q_OS_WIN
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() < 2)
        return 2;
    if (args[1] == QStringLiteral("--emit")) {
        if (args.size() < 5)
            return 2;
        bool ok = false;
        const int code = args[2].toInt(&ok);
        if (!ok)
            return 2;
        const QByteArray out = args[3].toUtf8();
        const QByteArray err = args[4].toUtf8();
        if (!out.isEmpty())
            std::fwrite(out.constData(), 1, size_t(out.size()), stdout);
        if (args.size() > 5 && args[5] == QStringLiteral("--cwd")) {
            const QByteArray cwd = QDir::fromNativeSeparators(QDir::currentPath()).toUtf8();
            std::fwrite(cwd.constData(), 1, size_t(cwd.size()), stdout);
        }
        for (int i = 6; i < args.size(); ++i) {
            std::fputc('\n', stdout);
            const QByteArray item = args[i].toUtf8();
            std::fwrite(item.constData(), 1, size_t(item.size()), stdout);
        }
        std::fflush(stdout);
        if (!err.isEmpty()) {
            std::fwrite(err.constData(), 1, size_t(err.size()), stderr);
            std::fflush(stderr);
        }
        return code;
    }
    if (args[1] == QStringLiteral("--flood")) {
        if (args.size() != 4)
            return 2;
        qint64 outRemaining = args[2].toLongLong();
        qint64 errRemaining = args[3].toLongLong();
        const QByteArray outChunk(65536, 'o');
        const QByteArray errChunk(65536, 'e');
        while (outRemaining > 0 || errRemaining > 0) {
            if (outRemaining > 0) {
                const qint64 step = qMin<qint64>(outChunk.size(), outRemaining);
                if (std::fwrite(outChunk.constData(), 1, size_t(step), stdout) != size_t(step))
                    return 0;
                outRemaining -= step;
            }
            if (errRemaining > 0) {
                const qint64 step = qMin<qint64>(errChunk.size(), errRemaining);
                if (std::fwrite(errChunk.constData(), 1, size_t(step), stderr) != size_t(step))
                    return 0;
                errRemaining -= step;
            }
        }
        std::fflush(stdout);
        std::fflush(stderr);
        return 0;
    }
    if (args[1] == QStringLiteral("--wait-for-release")) {
        if (args.size() != 4)
            return 2;
        // Publish a complete PID atomically. The test retains this process's
        // native handle until release has been observed and it has exited.
        QSaveFile marker(args[2]);
        const auto identity = QByteArray::number(QCoreApplication::applicationPid());
        if (!marker.open(QIODevice::WriteOnly) || marker.write(identity) != identity.size() ||
            !marker.commit())
            return 3;
        // The parent owns the release file and always creates it, including
        // after a failed assertion. A hard limit also bounds failed fixtures.
        for (int i = 0; i < 3000 && !QFile::exists(args[3]); ++i)
            QThread::msleep(10);
        return QFile::exists(args[3]) ? 0 : 4;
    }
    QFile file(args[1]);
    if (!file.open(QIODevice::WriteOnly))
        return 3;
    QJsonArray values;
    for (int i = 2; i < args.size(); ++i)
        values.append(args[i]);
    const auto bytes = QJsonDocument(values).toJson();
    return file.write(bytes) == bytes.size() ? 0 : 4;
}
