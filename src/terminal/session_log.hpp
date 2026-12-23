#pragma once

#include <QByteArray>
#include <QFile>
#include <QString>

namespace muxora {

// Keeps what a terminal shows in a file.
class SessionLog {
public:
    struct Options {
        // ${date} and ${time} are when it starts. Below the documents of the
        // user unless the path is complete.
        QString path;
        bool raw = false;        // The bytes as they come, instead of the lines that were shown.
        bool timestamps = false; // Before each line, when it was finished.
    };

    // Writes to a file that is not there yet: one with a number behind its name
    // when there is one already. False with the reason in error().
    [[nodiscard]] bool open(const Options& options);

    void addLine(const QString& text);
    void addBytes(QByteArrayView bytes);
    // Writes what was added. False once that has failed.
    bool write();

    [[nodiscard]] QString path() const { return file_.fileName(); }
    [[nodiscard]] QString error() const { return file_.errorString(); }

private:
    QFile file_;
    Options options_;
    QByteArray added_;
};

// For a part of a file's name: without what a name cannot have.
[[nodiscard]] QString fileNamePart(QString text);

} // namespace muxora
