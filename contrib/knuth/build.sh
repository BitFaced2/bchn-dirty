#!/usr/bin/env bash
# Copyright (c) 2026 The Bitcoin Cash Node developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Builds the Knuth node library BCHN Dirty loads when Knuth is chosen in the
# node chooser: one shared library with Knuth and everything it needs inside.
#
#   contrib/knuth/build.sh OUTPUT_DIR
#
# Needs git, CMake, Python 3.10 or newer, and the compiler Knuth asks for: GCC
# 16.2 on Linux, Apple Clang 21 on macOS. The Python tools must be installed
# from the pinned list first:
#
#   pip install --no-deps --require-hashes -r contrib/knuth/requirements.txt
#
# Environment:
#   KNUTH_SRC   an unpacked tree of the pinned commit, used instead of a fetch
#   WORK_DIR    where to build (default: a new temporary directory)
#   JOBS        parallel compile jobs (default: every CPU)
#   STRIP       set to 0 to keep the debug and local symbols
export LC_ALL=C
set -euo pipefail

# The Knuth that is built: the 1.11 line with the changes proposed to it, merged
# (contrib/knuth/README.md). The commit is what is fetched and checked, the
# version only names it. Move both together, and read what changed in the
# headers src/knuth/bridge.cpp includes.
KNUTH_VERSION=1.11.0
KNUTH_COMMIT=6c811660e435d88e121a65a9dbbee5e308aaee01
KNUTH_REPO=https://github.com/CyberAshven/kth.git

if [ $# -ne 1 ]; then
    echo "usage: $0 OUTPUT_DIR" >&2
    exit 2
fi
mkdir -p "$1"
OUT="$(cd "$1" && pwd)"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK_DIR="${WORK_DIR:-$(mktemp -d)}"
mkdir -p "$WORK_DIR"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN)}"

if [ -z "${KNUTH_SRC:-}" ]; then
    KNUTH_SRC="$WORK_DIR/knuth"
    git init -q "$KNUTH_SRC"
    git -C "$KNUTH_SRC" fetch -q --depth 1 "$KNUTH_REPO" "$KNUTH_COMMIT"
    git -C "$KNUTH_SRC" checkout -q --detach FETCH_HEAD
    got="$(git -C "$KNUTH_SRC" rev-parse HEAD)"
    if [ "$got" != "$KNUTH_COMMIT" ]; then
        echo "error: fetched Knuth $got instead of $KNUTH_COMMIT" >&2
        exit 1
    fi
fi

# The remotes Knuth takes its dependencies from. Every one of them is pinned to
# a recipe revision by the lock file of the Knuth tree.
conan profile detect --exist-ok >/dev/null
conan remote add conancenter https://center2.conan.io --force >/dev/null
conan remote add kth https://packages.kth.cash/api/ --force >/dev/null

options=(
    -s build_type=Release
    -s compiler.cppstd=23
    -c "tools.build:jobs=$JOBS"
    -c "tools.cmake.cmaketoolchain:user_presets="
    -o "kth/*:currency=BCH"
    -o "kth/*:rpc=jsonrpc"
    -o "kth/*:socks5=True"
    -o "kth/*:i2p=True"
    -o "kth/*:neutrino=True"
    -o "kth/*:bloom_filters=True"
    -o "kth/*:wallet=True"
    -o "kth/*:sv2=True"
    -o "kth/*:zmq=True"
    -o "kth/*:shared=False"
    -o "kth/*:fPIC=True"
    -o "kth/*:tests=False"
    -o "utxoz/*:with_tests=False"
    -o "utxoz/*:with_benchmarks=False"
    -o "utxoz/*:with_large_benchmarks=False"
    -o "boost/*:without_cobalt=True"
    -o "boost/*:without_locale=True"
    -o "boost/*:without_stacktrace_backtrace=True"
)
if [ "$(uname -m)" = x86_64 ]; then
    # Not the CPU of the machine that builds: ZLm9Pjh is x86-64-v3 in the ids of
    # Knuth's recipe, and what Knuth's own CI builds for. The program checks the
    # CPU before it loads the library.
    options+=(-o "kth/*:march_id=ZLm9Pjh")
fi

conan create "$KNUTH_SRC/conanfile.py" --version "$KNUTH_VERSION" \
    --lockfile="$KNUTH_SRC/conan.lock" --lockfile-partial \
    --build=missing --test-folder= "${options[@]}"

conan install "$HERE/conanfile.txt" -of "$WORK_DIR/bridge" \
    --lockfile="$KNUTH_SRC/conan.lock" --lockfile-partial \
    --build=never "${options[@]}"

cmake -S "$HERE" -B "$WORK_DIR/bridge" \
    -DCMAKE_TOOLCHAIN_FILE="$WORK_DIR/bridge/conan_toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DKNUTH_SOURCE_DIR="$KNUTH_SRC"
cmake --build "$WORK_DIR/bridge" -j "$JOBS"

case "$(uname -s)" in
    Darwin) lib=libbchn-knuth.dylib; strip_args=(-x) ;;
    *) lib=libbchn-knuth.so; strip_args=(--strip-unneeded) ;;
esac
"$WORK_DIR/bridge/bridge-check" "$WORK_DIR/bridge/$lib" "$(mktemp -d)"
install -m 755 "$WORK_DIR/bridge/$lib" "$OUT/$lib"
if [ "${STRIP:-1}" != 0 ]; then
    strip "${strip_args[@]}" "$OUT/$lib"
fi
install -m 644 "$KNUTH_SRC/LICENSE" "$OUT/knuth-license.txt"
echo "built $OUT/$lib from Knuth $KNUTH_VERSION ($KNUTH_COMMIT)"
