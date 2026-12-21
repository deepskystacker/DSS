vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO perdrix52/skyshot-solver
    REF da3e7ab3d49e115b3f48fbda8a2e808ca87ea44b
    SHA512 86b6449cc2f5c189b70ae9cd1b6276f84f36a107ed32b5170687b02f9f277dff71dc79413cbd003f5b08bf9d725fe34c24ef54101ca082421bb74e17b6feed39
    HEAD_REF main
)

# the C++ port lives in the cpp/ subdirectory of the repository
vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}/cpp"
    OPTIONS
        -DSKYSHOT_BUILD_CLI=OFF
        -DSKYSHOT_BUILD_TESTS=OFF
        -DSKYSHOT_BUILD_EXAMPLES=OFF
        -DSKYSHOT_INSTALL=ON
)

vcpkg_cmake_install()

vcpkg_copy_pdbs()

vcpkg_cmake_config_fixup(PACKAGE_NAME skyshot CONFIG_PATH lib/cmake/skyshot)

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")

file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/usage" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
