#pragma once

namespace window_system {
class QuickWorkspace;
class WindowManager;
}

namespace muxora {

class AiAccess;
class FilesSetup;

// Files on this computer and on servers, and transfers between them: file_list,
// file_read, file_write, file_change, transfer_start and transfer_list.
void addFileTools(AiAccess& access, window_system::WindowManager& windows,
                  const window_system::QuickWorkspace& workspace, FilesSetup& files);

} // namespace muxora
