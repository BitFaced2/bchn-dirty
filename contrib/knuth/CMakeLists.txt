# Copyright (c) 2026 The Bitcoin Cash Node developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

# Builds the Knuth node library from src/knuth/bridge.cpp and a Knuth package.
# contrib/knuth/build.sh makes that package and calls this; the build of BCHN
# itself does not use it.

cmake_minimum_required(VERSION 3.22)
project(bchn-knuth CXX C)

find_package(kth REQUIRED)

# Part of "all of Boost", and it replaces the function of the C++ runtime that
# allocates exceptions. Nothing here uses it.
if(TARGET Boost::stacktrace_from_exception)
    set_target_properties(Boost::stacktrace_from_exception PROPERTIES INTERFACE_LINK_LIBRARIES "")
endif()

set(BCHN_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../src)

add_library(bchn-knuth SHARED ${BCHN_SOURCE_DIR}/knuth/bridge.cpp)
target_include_directories(bchn-knuth PRIVATE ${BCHN_SOURCE_DIR})
# kth/node/p2p_node.hpp includes a header of its detail folder, which the
# package leaves out.
target_include_directories(bchn-knuth SYSTEM PRIVATE ${KNUTH_SOURCE_DIR}/src/node/include)
# Its headers must see what Knuth was built with, or the same types differ here
# and there. The package of a JSON-RPC build does not name these two.
target_compile_definitions(bchn-knuth PRIVATE KTH_ASIO_STANDALONE ASIO_STANDALONE)
if(CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
    # The CPU level of the march_id in build.sh.
    target_compile_options(bchn-knuth PRIVATE -march=x86-64-v3)
endif()
target_link_libraries(bchn-knuth PRIVATE kth::kth)
set_target_properties(bchn-knuth PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

# Everything but the bridge functions stays inside: the program has its own
# versions of several of these libraries.
if(APPLE)
    set(EXPORTS ${CMAKE_CURRENT_BINARY_DIR}/exports.txt)
    file(WRITE ${EXPORTS} "_knuth_bridge_*\n")
    target_link_options(bchn-knuth PRIVATE
        "LINKER:-exported_symbols_list,${EXPORTS}" "LINKER:-dead_strip"
    )
    set_target_properties(bchn-knuth PROPERTIES
        INSTALL_NAME_DIR "@rpath" BUILD_WITH_INSTALL_NAME_DIR ON
    )
else()
    set(EXPORTS ${CMAKE_CURRENT_BINARY_DIR}/exports.map)
    file(WRITE ${EXPORTS} "{ global: knuth_bridge_*; local: *; };\n")
    target_link_options(bchn-knuth PRIVATE
        "LINKER:--version-script,${EXPORTS}" "LINKER:--no-undefined"
        "LINKER:--gc-sections" "LINKER:-z,relro,-z,now"
        -static-libstdc++ -static-libgcc
    )
endif()

add_executable(bridge-check ${CMAKE_CURRENT_SOURCE_DIR}/bridge-check.cpp)
target_include_directories(bridge-check PRIVATE ${BCHN_SOURCE_DIR})
target_link_libraries(bridge-check PRIVATE ${CMAKE_DL_LIBS})
add_dependencies(bridge-check bchn-knuth)
