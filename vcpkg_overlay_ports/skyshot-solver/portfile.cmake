vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO perdrix52/skyshot-solver
    REF 187c403102595d9b6697376e8e1bf185484834e7
    SHA512 f0b11ffdb6243ebb119091d13e70a7f622a78fd4b6f41bc62bbcf1da05ef6c1bf73c8c675369f0a99c48a00e6a9ffa6b0110eb77c4fd02d73ae4d99eb8550ad4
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
