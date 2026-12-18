# Copyright (c) 2026 The Bitcoin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

# Native build on an Apple Silicon Mac against depends built on that Mac
# (make -C depends HOST=aarch64-apple-darwin). Unlike OSX.cmake this is not a
# cross build, so `ninja osx-dmg` makes the disk image with macdeployqtplus
# and hdiutil. The SDK is the one the selected Xcode provides.

set(TOOLCHAIN_PREFIX aarch64-apple-darwin)

execute_process(
	COMMAND xcrun --show-sdk-path
	OUTPUT_VARIABLE OSX_SDK_PATH
	OUTPUT_STRIP_TRAILING_WHITESPACE
)
set(CMAKE_OSX_SYSROOT ${OSX_SDK_PATH})
# Same as OSX_MIN_VERSION in depends/hosts/darwin.mk.
set(CMAKE_OSX_DEPLOYMENT_TARGET 12.0)
set(CMAKE_OSX_ARCHITECTURES arm64)

# Take libraries and headers from depends and the SDK only, never from
# Homebrew or anything else installed on the build machine.
set(DEPENDS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/depends/${TOOLCHAIN_PREFIX}")
set(CMAKE_FIND_ROOT_PATH "${DEPENDS_PREFIX};${OSX_SDK_PATH}")
set(CMAKE_PREFIX_PATH "${DEPENDS_PREFIX}/native")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# cmake/modules/BrewHelper.cmake asks Homebrew for a prefix unless the
# variable is already set. FindOpenSSL searches OPENSSL_ROOT_DIR alone, and
# find_package(Qt5) looks in QT5_PREFIX first, so both name depends.
set(OPENSSL_ROOT_DIR "${DEPENDS_PREFIX}")
set(QT5_PREFIX "${DEPENDS_PREFIX}")

set(Boost_USE_STATIC_LIBS ON)
