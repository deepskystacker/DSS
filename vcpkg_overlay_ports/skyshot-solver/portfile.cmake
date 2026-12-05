vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO perdrix52/skyshot-solver
    REF f674930bb25299009955e3dbd1adf62cb338b43d
    SHA512 d56122fceb35b09befdf46e408fcac1096a1ce7d0cf71217835f7a21687600a0fa2ebf1240db4d2ac1ac7b672cf1deda7d52f2a66ed651cd2b2e89ae8d20755f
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
