# vcpkg's own port stays on the long-term release. This one builds only what
# libssh needs from the newest: the library, without programs, engines and
# providers in files of their own. To upgrade, change the version and the hash.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO openssl/openssl
    REF "openssl-${VERSION}"
    SHA512 c59f19c3cc2a24d533a467609acc209d2778746e0662da0a61bedf012ea3e485c186b5d6c04dc617a63498d4455733933a416f83018e1da4b5565fd628a65c7a
)

vcpkg_find_acquire_program(PERL)
cmake_path(GET PERL PARENT_PATH perl_directory)
vcpkg_add_to_path("${perl_directory}")
vcpkg_find_acquire_program(NASM)
cmake_path(GET NASM PARENT_PATH nasm_directory)
vcpkg_add_to_path("${nasm_directory}")
vcpkg_cmake_get_vars(cmake_vars_file)
include("${cmake_vars_file}")

cmake_path(NATIVE_PATH CURRENT_PACKAGES_DIR packages)
# The directories OpenSSL reads at run time stay its defaults under Program
# Files, which only an administrator can write: not those of this build.
set(options shared no-apps no-docs no-makedepend no-module no-tests VC-WIN64A)
vcpkg_build_nmake(
    SOURCE_PATH "${SOURCE_PATH}"
    PREFER_JOM
    CL_LANGUAGE NONE
    PROJECT_NAME makefile
    PRERUN_SHELL_RELEASE "${PERL}" Configure ${options} "CFLAGS=${VCPKG_COMBINED_C_FLAGS_RELEASE}"
    PRERUN_SHELL_DEBUG "${PERL}" Configure ${options} --debug "CFLAGS=${VCPKG_COMBINED_C_FLAGS_DEBUG}"
    TARGET install_dev install_runtime_libs
    LOGFILE_ROOT install
    OPTIONS_RELEASE "DESTDIR=${packages}"
    OPTIONS_DEBUG "DESTDIR=${packages}\\debug"
)
foreach(prefix IN ITEMS "" "/debug")
    set(installed "${CURRENT_PACKAGES_DIR}${prefix}/Program Files")
    file(COPY "${installed}/OpenSSL/" DESTINATION "${CURRENT_PACKAGES_DIR}${prefix}")
    file(REMOVE_RECURSE "${installed}" "${CURRENT_PACKAGES_DIR}${prefix}/lib/cmake")
endforeach()
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
vcpkg_copy_pdbs()
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE.txt")
