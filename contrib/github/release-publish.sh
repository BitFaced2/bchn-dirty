#!/usr/bin/env bash
# Copyright (c) 2026 The Bitcoin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# The last steps of the Release workflow for a pushed tag:
#
#   sums DIR   write DIR/SHA256SUMS.txt for every file in DIR
#   draft DIR  create the GitHub release for $TAG as a draft with every file
#              in DIR, for a maintainer to read over and publish
#
# The workflow signs SHA256SUMS.txt with Cosign (keyless) between the two.
# draft needs GH_TOKEN, GH_REPO, TAG and GITHUB_SHA in the environment.

set -euo pipefail

MODE="${1:?mode: sums or draft}"
DIR="${2:?folder with the release files}"

case "${MODE}" in
	sums)
		cd "${DIR}"
		find . -maxdepth 1 -type f ! -name SHA256SUMS.txt -printf '%f\n' | sort |
			xargs sha256sum > SHA256SUMS.txt
		cat SHA256SUMS.txt
		;;
	draft)
		NOTES="$(mktemp)"
		cat > "${NOTES}" <<EOF
BCHN Dirty ${TAG}, built by the Release workflow from ${GITHUB_SHA}.

- bchn_dirty.exe: Windows x64, the wallet as one program
- bchn_dirty_windows_x64.zip: Windows x64, all the programs (bitcoin-qt, bitcoind, bitcoin-cli, bitcoin-tx, bitcoin-wallet)
- bchn_dirty_linux_x64.tar.gz: Linux x86_64, the same programs
- bchn_dirty_mac.dmg: macOS 12 or later on Apple Silicon, the wallet. It is not notarized by Apple, so the first start needs Open Anyway in System Settings, Privacy and Security.

The Linux archive and the macOS app also hold Knuth as a node library, to choose before the first start or in Options. It needs Linux with glibc 2.38 or newer (Ubuntu 24.04, Debian 13) and a processor with AVX2, or macOS 26. Elsewhere, and on Windows, the program runs with BCHN only and says why.

SHA256SUMS.txt lists every file, and SHA256SUMS.txt.sigstore.json is its keyless Sigstore signature from this workflow. To check a download:

    cosign verify-blob SHA256SUMS.txt --bundle SHA256SUMS.txt.sigstore.json --certificate-identity https://github.com/${GH_REPO}/.github/workflows/release.yml@refs/tags/${TAG} --certificate-oidc-issuer https://token.actions.githubusercontent.com
    sha256sum --ignore-missing -c SHA256SUMS.txt
EOF
		gh release create "${TAG}" --draft --verify-tag --title "${TAG}" \
			--notes-file "${NOTES}" "${DIR}"/*
		;;
	*)
		echo "Unknown mode ${MODE}" >&2
		exit 1
		;;
esac
