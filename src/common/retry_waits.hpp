#pragma once

#include <QElapsedTimer>
#include <algorithm>

namespace muxora {

// How long to wait before connecting again after the network has failed: twice
// as long each time.
class RetryWaits {
public:
    void opened() { opened_.start(); }
    // Returns the seconds to wait, and counts one try more.
    int next()
    {
        // One that breaks again at once does not start over with short waits.
        if (opened_.isValid() && opened_.hasExpired(longest * 1000))
            tries_ = 0;
        opened_.invalidate();
        ++tries_;
        return tries_ > 5 ? longest : std::min(1 << (tries_ - 1), longest);
    }
    [[nodiscard]] int tries() const { return tries_; } // In a row.
    void reset() { *this = {}; }

private:
    static constexpr int longest = 30; // As VS Code waits at most.
    int tries_ = 0;
    QElapsedTimer opened_;
};

} // namespace muxora
