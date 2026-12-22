#!/usr/bin/env bash
# Copyright (c) 2026 The Bitcoin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# Builds the Knuth node library of a BCHN Dirty release on a GitHub-hosted
# runner: installs the pinned Python tools into a new environment and runs
# contrib/knuth/build.sh with them.
#
# Usage: contrib/github/release-knuth.sh OUTPUT_DIR

export LC_ALL=C
set -euo pipefail

OUT="${1:?folder for the library}"
SRC="$(cd "$(dirname "$0")/../.." && pwd)"
TOOLS="$(mktemp -d)"

python3 -m venv "${TOOLS}"
"${TOOLS}/bin/pip" install --no-deps --require-hashes -r "${SRC}/contrib/knuth/requirements.txt"
PATH="${TOOLS}/bin:${PATH}" "${SRC}/contrib/knuth/build.sh" "${OUT}"
