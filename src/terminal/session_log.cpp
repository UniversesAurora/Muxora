#include "session_log.hpp"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

bool SessionLog::open(const Options& options)
{
    options_ = options;
    const QDateTime now = QDateTime::currentDateTime();
    QString path = options.path;
    path.replace(u"${date}"_s, now.toString(u"yyyy-MM-dd"_s)).replace(u"${time}"_s, now.toString(u"HHmmss"_s));
    const QFileInfo wanted(QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)), path);
    wanted.dir().mkpath(u"."_s);
    const QString suffix = wanted.suffix().isEmpty() ? QString() : u'.' + wanted.suffix();
    for (int number = 1;; ++number) {
        const QString name = number == 1 ? wanted.fileName() : u"%1 (%2)%3"_s.arg(wanted.completeBaseName()).arg(number).arg(suffix);
        file_.setFileName(wanted.dir().filePath(name));
        // Unbuffered: others may read along.
        if (file_.open(QIODevice::WriteOnly | QIODevice::NewOnly | QIODevice::Unbuffered))
            return true;
        if (!file_.exists())
            return false;
    }
}

void SessionLog::addLine(const QString& text)
{
    if (options_.raw)
        return;
    if (options_.timestamps)
        added_ += QDateTime::currentDateTime().toString(u"[yyyy-MM-dd HH:mm:ss.zzz] "_s).toUtf8();
    added_ += text.toUtf8() + '\n';
}

void SessionLog::addBytes(QByteArrayView bytes)
{
    if (options_.raw)
        added_ += bytes;
}

bool SessionLog::write()
{
    const QByteArray bytes = std::exchange(added_, {});
    return file_.write(bytes) == bytes.size();
}

QString fileNamePart(QString text)
{
    static const QRegularExpression impossible(u"[<>:\"/\\\\|?*\\x00-\\x1f]"_s);
    return text.replace(impossible, u"_"_s);
}

} // namespace muxora
