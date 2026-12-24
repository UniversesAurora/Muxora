#pragma once

#include <QString>
#include <functional>
#include <memory>

namespace muxora {

// A question of the system itself, as the agent has no windows of its own. It
// goes away with this object, which then does not call `answered` any more.
class ApprovalDialog {
public:
    // `more` is a box to tick, unless it is empty.
    ApprovalDialog(const QString& question, const QString& text, const QString& more, std::function<void(bool allowed, bool more)> answered);
    ~ApprovalDialog();

private:
    struct Shown;
    std::shared_ptr<Shown> shown_;
};

// From now on, each time the user locks the screen.
bool callWhenLocked(std::function<void()> function);

} // namespace muxora
