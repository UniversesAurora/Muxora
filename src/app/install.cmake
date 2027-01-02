# The program with all it needs in one directory, as people install it:
#   cmake --install <build directory> --component Muxora --prefix <directory>
# CPack packs that directory. Nothing in it says where settings go: they are
# in the places the system has for them.
install(TARGETS muxora muxora-agent RUNTIME DESTINATION . COMPONENT Muxora)
install(PROGRAMS "${CMAKE_BINARY_DIR}/bin/muxora-mcp${CMAKE_EXECUTABLE_SUFFIX}" DESTINATION . COMPONENT Muxora)
get_property(muxora_terminal_files GLOBAL PROPERTY MUXORA_TERMINAL_FILES)
get_property(muxora_ssh_files GLOBAL PROPERTY MUXORA_SSH_FILES)
install(FILES ${muxora_terminal_files} ${muxora_ssh_files} DESTINATION . COMPONENT Muxora)

# Qt's libraries, plugins and QML modules. The interface files are in the
# libraries, so the tool is told where to look for the modules they import; it
# looks while installing, whereas the list qt_generate_deploy_qml_app_script
# uses is not made again when such a file changes. The interface shows no image
# files, so those plugins stay out, and so does the shader compiler for
# Direct3D 12, which Qt Quick does not use by default.
qt_policy(SET QTP0007 NEW) # Paths with spaces reach the tool whole.
qt_generate_deploy_app_script(TARGET muxora OUTPUT_SCRIPT muxora_deploy_script
    NO_TRANSLATIONS NO_COMPILER_RUNTIME
    DEPLOY_TOOL_OPTIONS --no-system-dxc-compiler
        --skip-plugin-types imageformats,iconengines,networkinformation,qmltooling
        --qmldir "${PROJECT_SOURCE_DIR}/src/workspace_host/qml"
        --qmldir "${PROJECT_SOURCE_DIR}/modules/window-system/src/quick")
install(CODE "set(QT_DEPLOY_BIN_DIR .)" COMPONENT Muxora)
install(SCRIPT "${muxora_deploy_script}" COMPONENT Muxora)

if(MSVC)
    # Beside the program, so that nothing has to be installed first.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT Muxora)
    include(InstallRequiredSystemLibraries)
endif()

install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
    DESTINATION . COMPONENT Muxora)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/third_party/licenses/" DESTINATION licenses/open-source COMPONENT Muxora)
install(DIRECTORY "${QT6_INSTALL_PREFIX}/../../Licenses/" DESTINATION licenses COMPONENT Muxora OPTIONAL)
install(FILES "${QT6_INSTALL_PREFIX}/sbom/qtbase-${Qt6_VERSION}.spdx.json" DESTINATION licenses
    RENAME qtbase-sbom.spdx.json COMPONENT Muxora OPTIONAL)

set(CPACK_GENERATOR 7Z)
set(CPACK_PACKAGE_FILE_NAME Muxora)
set(CPACK_COMPONENTS_ALL Muxora)
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_GROUPING ALL_COMPONENTS_IN_ONE)
set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY ON)
include(CPack)
