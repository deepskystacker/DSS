vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO perdrix52/skyshot-solver
    REF 742525996ffdec60e9c643f8514bace02ac17c94
    SHA512 ae3da8c2dfb6a89a47cf69dca6b1eef5325b307e8397ae7b62eee84c7dc46238992656146c87151462e6e76e7a6718e186b9f733cd1a493fc485c21ce5abf2d4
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
