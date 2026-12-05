// SPDX-License-Identifier: MIT
#pragma once

#include <any>
#include <memory>

class QWindow;

namespace window_system {

// Only the backend interprets this process-local value. It is never serialized.
using InputMethodState = std::any;

class InputMethodBackend {
public:
    virtual ~InputMethodBackend() = default;
    virtual InputMethodState capture(QWindow* window) = 0;
    virtual void restore(const InputMethodState& state, QWindow* window) = 0;
};

std::unique_ptr<InputMethodBackend> createInputMethodBackend();

} // namespace window_system
