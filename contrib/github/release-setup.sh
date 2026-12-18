#!/usr/bin/env bash
# Copyright (c) 2026 The Bitcoin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Installs what contrib/github/release-build.sh needs on a GitHub-hosted
# runner: the gitian package lists for Linux and Windows, and for macOS the
# autotools for depends, Boost, GMP and libevent for the native tools,
# rsvg-convert for the disk image background, a Python with setuptools for
# the depends Python packages, and Xcode 15.4
# (the macOS 14.5 SDK that depends/hosts/darwin.mk names) when the runner
# has it.
#
# Usage: contrib/github/release-setup.sh linux|win64|macos-arm64

set -euo pipefail

PLATFORM="${1:?platform: linux, win64 or macos-arm64}"

# CMake builds a few native tools with the libraries of the build machine
# (see the FIXME in contrib/gitian-descriptors/gitian-linux.yml).
APT_COMMON=(
	autoconf automake bison bsdmainutils build-essential ca-certificates
	cmake curl git gperf libtool ninja-build pkg-config python3 zip
	libboost-chrono-dev libboost-date-time-dev libboost-filesystem-dev
	libboost-system-dev libboost-test-dev libevent-dev libgmp-dev
	libssl-dev zlib1g-dev
)

case "${PLATFORM}" in
	linux)
		sudo apt-get update
		sudo apt-get install -y --no-install-recommends "${APT_COMMON[@]}" binutils-gold
		;;
	win64)
		sudo apt-get update
		sudo apt-get install -y --no-install-recommends "${APT_COMMON[@]}" g++-mingw-w64-x86-64-posix
		# The posix thread model, as gitian-win.yml uses.
		sudo update-alternatives --set x86_64-w64-mingw32-gcc /usr/bin/x86_64-w64-mingw32-gcc-posix
		sudo update-alternatives --set x86_64-w64-mingw32-g++ /usr/bin/x86_64-w64-mingw32-g++-posix
		;;
	macos-arm64)
		if [ -d /Applications/Xcode_15.4.app ]; then
			sudo xcode-select -s /Applications/Xcode_15.4.app
		fi
		xcodebuild -version
		xcrun --show-sdk-path
		# The native tools build configures the whole project against the
		# libraries of the runner, as the Boost and libevent packages in
		# APT_COMMON do for Linux and Windows.
		brew install automake libtool pkg-config ninja librsvg boost gmp libevent
		# depends builds biplist, ds_store and mac_alias with
		# "python3 setup.py", which needs setuptools. Python 3.12 and later
		# have no distutils, and the runner Python has no setuptools, so a
		# virtual environment with a pinned setuptools goes first on PATH.
		VENV="${RUNNER_TEMP:-${TMPDIR:-/tmp}}/depends-python"
		python3 -m venv "${VENV}"
		cat > "${VENV}/requirements.txt" <<'EOF'
setuptools==80.9.0 --hash=sha256:062d34222ad13e0cc312a4c02d73f059e86a4acbfbdea8f8f76b28c99f306922
EOF
		"${VENV}/bin/python3" -m pip install --disable-pip-version-check \
			--no-deps --only-binary=:all: --require-hashes \
			-r "${VENV}/requirements.txt"
		"${VENV}/bin/python3" -c 'import setuptools; print("setuptools", setuptools.__version__)'
		if [ -n "${GITHUB_PATH:-}" ]; then
			echo "${VENV}/bin" >> "${GITHUB_PATH}"
		fi
		;;
	*)
		echo "Unknown platform ${PLATFORM}" >&2
		exit 1
		;;
esac
