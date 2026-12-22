include(FetchContent)

# The official Windows package and its published digest are fixed together.
# It holds the headers, the import library, the DLL and its symbols.
FetchContent_Declare(muxora_ghostty_vt
    URL https://release.files.ghostty.org/libghostty-vt/1.1.0/ghostty-vt-1.1.0-x86_64-windows-gnu.zip
    URL_HASH SHA256=60682358c929102311e06f73581359bbf2f14deeb6aa146ceb56d013755a2d7c
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(muxora_ghostty_vt)

find_package(ghostty-vt CONFIG REQUIRED GLOBAL
    PATHS "${muxora_ghostty_vt_SOURCE_DIR}" NO_DEFAULT_PATH)
add_library(Muxora::GhosttyVt ALIAS ghostty-vt::ghostty-vt)
