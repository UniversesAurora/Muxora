#pragma once

#include "files/file_browser.hpp"

#include <window_system/window_manager.hpp>

namespace muxora {

void openFileProperties(window_system::WindowManager& windows, window_system::WindowId window, FileBrowser& browser);

} // namespace muxora
