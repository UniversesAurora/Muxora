#pragma once

#include <QString>
#include <functional>
#include <memory>

namespace muxora {

// A question of the system itself, as the agent has no windows of its own. It
// goes away with this object, which then does not call `answered` any more.
class ApprovalDialog {
public:
    ApprovalDialog(const QString& question, const QString& text, std::function<void(bool)> answered);
    ~ApprovalDialog();

private:
    struct Shown;
    std::shared_ptr<Shown> shown_;
};

// From now on, each time the user locks the screen.
bool callWhenLocked(std::function<void()> function);

} // namespace muxora
