#!/usr/bin/env bash
# Copyright (c) 2026 The Bitcoin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Builds one platform of a BCHN Dirty release on a GitHub-hosted runner, the
# way contrib/gitian-descriptors does: dependencies from depends, then CMake
# with the platform toolchain. The files to publish end up in dist/:
#
#   linux        bchn_dirty_linux_x64.tar.gz
#   win64        bchn_dirty.exe (bitcoin-qt) and bchn_dirty_windows_x64.zip
#   macos-arm64  bchn_dirty_mac.dmg (Apple Silicon)
#
# Usage: contrib/github/release-build.sh depends PLATFORM
#        contrib/github/release-build.sh release PLATFORM NAME
# PLATFORM is linux, win64 or macos-arm64. depends builds only the
# dependencies; release builds them if needed and then the release. NAME
# names the folder inside the archives, for example
# bchn-dirty-v29.0.0-dirty-5.
#
# KNUTH_DIR, when set, is the output folder of contrib/knuth/build.sh for the
# same platform: its library goes into the Linux archive and the macOS app.

set -euo pipefail

STAGE="${1:?stage: depends or release}"
PLATFORM="${2:?platform: linux, win64 or macos-arm64}"
case "${STAGE}" in
	depends) NAME=unused ;;
	release) NAME="${3:?name of the release folder}" ;;
	*)
		echo "Unknown stage ${STAGE}" >&2
		exit 1
		;;
esac
# A branch name such as ci/release must not add a folder level.
NAME="${NAME//\//-}"

SRC="$(cd "$(dirname "$0")/../.." && pwd)"
DIST="${SRC}/dist"
BUILD="${SRC}/build-${PLATFORM}"
INSTALL="${BUILD}/installed/${NAME}"
if command -v nproc >/dev/null; then
	JOBS="$(nproc)"
else
	JOBS="$(sysctl -n hw.ncpu)"
fi

CMAKE_EXTRA=()
case "${PLATFORM}" in
	linux)
		HOST=x86_64-linux-gnu
		TOOLCHAIN=Linux64.cmake
		STRIP=strip
		CMAKE_EXTRA=(-DENABLE_STATIC_LIBSTDCXX=ON -DENABLE_GLIBC_BACK_COMPAT=ON)
		;;
	win64)
		HOST=x86_64-w64-mingw32
		TOOLCHAIN=Win64.cmake
		STRIP=x86_64-w64-mingw32-strip
		;;
	macos-arm64)
		HOST=aarch64-apple-darwin
		TOOLCHAIN=OSXNativeArm64.cmake
		STRIP=strip
		;;
	*)
		echo "Unknown platform ${PLATFORM}" >&2
		exit 1
		;;
esac

make -C "${SRC}/depends" -j"${JOBS}" HOST="${HOST}"
if [ "${STAGE}" = depends ]; then
	exit 0
fi

export PATH="${SRC}/depends/${HOST}/native/bin:${PATH}"
mkdir -p "${BUILD}" "${INSTALL}" "${DIST}"
cd "${BUILD}"

cmake -GNinja "${SRC}" \
	-DCMAKE_TOOLCHAIN_FILE="${SRC}/cmake/platforms/${TOOLCHAIN}" \
	-DCLIENT_VERSION_IS_RELEASE=ON \
	-DENABLE_CLANG_TIDY=OFF \
	-DENABLE_MAN=OFF \
	-DENABLE_REDUCE_EXPORTS=ON \
	-DBUILD_BITCOIN_SEEDER=OFF \
	-DCMAKE_INSTALL_PREFIX="${INSTALL}" \
	-DCCACHE=OFF \
	${CMAKE_EXTRA[@]+"${CMAKE_EXTRA[@]}"}

ninja -j"${JOBS}"

case "${PLATFORM}" in
	linux)
		ninja security-check
		ninja symbol-check
		;;
	win64)
		ninja security-check
		;;
esac

if [ "${PLATFORM}" = macos-arm64 ]; then
	# As in gitian-osx.yml: osx-deploydir lays out dist/ with the app, the
	# background and the .DS_Store that arranges the window, and one command
	# packs that folder. Here hdiutil packs it; `ninja osx-dmg` on a Mac
	# would instead arrange the window by driving Finder with AppleScript.
	export PYTHONPATH="${SRC}/depends/${HOST}/native/lib/python3/dist-packages${PYTHONPATH:+:${PYTHONPATH}}"
	ninja osx-deploydir
	APP="$(find dist -maxdepth 1 -name '*.app' | head -n 1)"
	if [ -z "${APP}" ]; then
		echo "osx-deploydir made no app bundle" >&2
		exit 1
	fi
	if [ -n "${KNUTH_DIR:-}" ]; then
		mkdir -p "${APP}/Contents/Frameworks" "${APP}/Contents/Resources"
		install -m 755 "${KNUTH_DIR}/libbchn-knuth.dylib" "${APP}/Contents/Frameworks/"
		install -m 644 "${KNUTH_DIR}/knuth-license.txt" "${APP}/Contents/Resources/"
	fi
	# The bundle is not signed by a developer. An ad hoc signature over the
	# whole bundle keeps it valid after macdeployqtplus changed the
	# libraries, which Apple Silicon needs to run it at all.
	codesign --force --deep --sign - "${APP}"
	codesign --verify --deep --strict "${APP}"
	# The signed program must load and run: -version prints and exits
	# before Qt starts.
	EXE="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "${APP}/Contents/Info.plist")"
	perl -e 'alarm 120; exec @ARGV' "${APP}/Contents/MacOS/${EXE}" -version
	hdiutil create -volname "$(cat osx_volname)" -srcfolder dist -fs HFS+ \
		-format UDZO -ov "${DIST}/bchn_dirty_mac.dmg"
	exit 0
fi

for component in bitcoind bitcoin-qt; do
	cmake -DCOMPONENT="${component}" -P cmake_install.cmake
done

# Release binaries carry no debug symbols.
find "${INSTALL}/bin" -type f -exec "${STRIP}" -s {} \;

if [ "${PLATFORM}" = linux ] && [ -n "${KNUTH_DIR:-}" ]; then
	mkdir -p "${INSTALL}/lib"
	install -m 755 "${KNUTH_DIR}/libbchn-knuth.so" "${INSTALL}/lib/"
	install -m 644 "${KNUTH_DIR}/knuth-license.txt" "${INSTALL}/lib/"
fi

cd "${BUILD}/installed"
case "${PLATFORM}" in
	linux)
		find "${NAME}" | sort |
			tar --no-recursion --mode='u+rw,go+r-w,a+X' --owner=0 --group=0 -c -T - |
			gzip -9n > "${DIST}/bchn_dirty_linux_x64.tar.gz"
		;;
	win64)
		find "${NAME}" -type f | sort | zip -X@ "${DIST}/bchn_dirty_windows_x64.zip"
		cp "${NAME}/bin/bitcoin-qt.exe" "${DIST}/bchn_dirty.exe"
		;;
esac
