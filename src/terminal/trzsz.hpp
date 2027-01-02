#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QStringList>
#include <optional>

namespace muxora {

struct TrzszTrigger {
    bool programSends = false; // tsz, otherwise trz.
    bool directory = false;    // trz -d.
    bool windowsServer = false;
    bool throughConsole = false; // Of this computer, when it has Windows.
};

// Notices in the output of a program that it is about to transfer files with
// trzsz.
class TrzszStart {
public:
    struct Found {
        TrzszTrigger trigger;
        qsizetype before = 0; // How much of the output comes first.
        QByteArray rest;      // From after the trigger on.
    };
    [[nodiscard]] std::optional<Found> find(QByteArrayView output);
    void reset() { begun_.clear(); } // Knows the transfers that there were.

private:
    QByteArray begun_;
    QStringList seen_;
};

} // namespace muxora
