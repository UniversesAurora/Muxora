#pragma once

#include <QByteArray>
#include <QDeadlineTimer>
#include <QString>
#include <QThread>

namespace muxora {

// Repeats what replaces a file until it works or a second is over. Windows
// refuses that while somebody looks at the file. QFileSystemWatcher does so on a
// thread of its own, for a moment after each change in the directory, and the
// new file beside the old one is such a change.
bool untilReplaced(const auto& replace)
{
    const QDeadlineTimer enough(1000);
    while (!replace()) {
        if (enough.hasExpired())
            return false;
        QThread::msleep(1);
    }
    return true;
}

// Replaces a file as a whole, so that it is never there by half, and makes its
// directory. Returns why that failed, empty when it did not.
[[nodiscard]] QString saveFile(const QString& path, const QByteArray& bytes);

} // namespace muxora
