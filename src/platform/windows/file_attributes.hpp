#pragma once

#include <filesystem>
#include <string>
#include <unordered_set>

namespace muxora::windows {

// Asking for each file on its own would take a trip to the server on a network
// share.
[[nodiscard]] std::unordered_set<std::wstring> hiddenNames(const std::filesystem::path& directory);

} // namespace muxora::windows
