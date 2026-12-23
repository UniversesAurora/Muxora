include(FetchContent)

# The console host that Microsoft publishes for other terminals to ship, as
# Windows Terminal ships its own: that of Windows is older.
FetchContent_Declare(muxora_conpty
    URL https://api.nuget.org/v3-flatcontainer/microsoft.windows.console.conpty/1.25.261218001/microsoft.windows.console.conpty.1.25.261218001.nupkg
    DOWNLOAD_NAME conpty.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(muxora_conpty)

add_library(MuxoraConpty SHARED IMPORTED GLOBAL)
set_target_properties(MuxoraConpty PROPERTIES
    IMPORTED_LOCATION "${muxora_conpty_SOURCE_DIR}/runtimes/win-x64/native/conpty.dll"
    IMPORTED_IMPLIB "${muxora_conpty_SOURCE_DIR}/runtimes/win-x64/lib/uap10.0/conpty.lib"
    INTERFACE_INCLUDE_DIRECTORIES "${muxora_conpty_SOURCE_DIR}/inc"
    CONSOLE_HOST "${muxora_conpty_SOURCE_DIR}/build/native/runtimes/x64/OpenConsole.exe")
