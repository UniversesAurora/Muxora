#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <optional>

namespace muxora {

// Notices in the output of a program that it is about to transfer files.
class ZmodemStart {
public:
    struct Found {
        bool programSends = false; // sz, otherwise rz.
        qsizetype before = 0;      // How much of the output comes first.
        QByteArray rest;           // From the start on.
    };
    [[nodiscard]] std::optional<Found> find(QByteArrayView output);

private:
    QByteArray begun_; // What may be a start, at the end of the output so far.
};

} // namespace muxora
