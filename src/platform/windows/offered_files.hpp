#pragma once

#include "files/offered_files.hpp"

#include <atomic>
#include <wrl/client.h>

struct IDataObject;

namespace muxora {

// Until `wanted` it does not ask the server for anything: programs look at what
// there is already when the mouse passes over them, and this one waits then.
[[nodiscard]] Microsoft::WRL::ComPtr<IDataObject> dataObject(OfferedFiles files, std::shared_ptr<const std::atomic<bool>> wanted);

} // namespace muxora
