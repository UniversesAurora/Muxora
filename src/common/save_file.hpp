#pragma once

#include <QByteArray>
#include <QDeadlineTimer>
#include <QString>
#include <QThread>

namespace muxora {

// Repeats what replaces a file until it works or a second is over. On Windows
// that is refused while another program, such as a virus scanner, looks at the
// file, which it does for a few milliseconds after each change.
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
