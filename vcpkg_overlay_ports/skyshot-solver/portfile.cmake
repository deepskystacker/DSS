vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO perdrix52/skyshot-solver
    REF 97f65a400852ff4cc3aba0328910509a34e4fbdc
    SHA512 6693e9a1ba0b5e96a423391d0ebfb16db302e016ddb0ed66c3184e2eb58724e21b8b5199b8784376af43179d81041dcd435b5a9796066e00c798120bfec58cd0
    HEAD_REF cpp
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
