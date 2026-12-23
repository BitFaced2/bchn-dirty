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

There is no macOS app in this release: the Knuth library does not compile with the Apple Clang 21 on the macOS 26 runner yet.

MINE needs dirty-9 because Pickaxe 0.0.9 was rebuilt with new sizes and hashes; earlier releases refuse the new files.

There are two nodes to choose from, Bitcoin Cash Node and Knuth, with the same wallet, screens, JSON-RPC server and mining. The program asks before the first start, and Options changes the choice. Options also turns on what Knuth serves to other programs: an Electrum server for wallets on the same computer, compact filters for light wallets and Stratum V2 templates.

Knuth is in the Linux archive. It needs Linux with glibc 2.38 or newer (Ubuntu 24.04, Debian 13) and a processor with AVX2. On Windows, and where Knuth is not included, the program runs with BCHN only and says why. It is Knuth 1.11 with changes that are proposed to it and not released yet, some of them not reviewed by the Knuth developers. contrib/knuth/README.md in the source says which. Keep a backup of your wallet.

Credits and licenses: Knuth is by the Knuth developers (https://github.com/k-nuth/kth), MIT License; its license ships beside the library as lib/knuth-license.txt. Pickaxe Miner by CyberAshven (https://github.com/CyberAshven/pickaxe-miner) is a separate program installed on request by MINE and the P2Pool service, licensed under AGPL-3.0-only with additional terms in its NOTICE; its license and notice are in contrib/pickaxe-miner in the source.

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
