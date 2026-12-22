# BCHN Dirty

> ⚠️ **This is an unofficial UI mod of Bitcoin Cash Node.** Not developed, endorsed, or supported by the BCHN team. For the canonical, audited node client visit **[bitcoincashnode.org](https://bitcoincashnode.org)**.

An unofficial UI mod of [Bitcoin Cash Node](https://bitcoincashnode.org/) v29.0.0 by [@Bit_Faced](https://x.com/Bit_Faced).

**One Bitcoin Cash program, and you choose the node that runs in it: Bitcoin Cash Node or [Knuth](https://github.com/k-nuth/kth).** The wallet, the screens, the console, the JSON-RPC server, MINE and P2Pool are the same with both. The program asks before the first start, and Settings → Options changes the choice.

With Bitcoin Cash Node, the consensus and networking code is that of mainline BCHN. With Knuth, that code is Knuth's own: [contrib/knuth](contrib/knuth/README.md) says which version, what it can serve to other programs, and where it runs (Linux x64 and macOS 26, not Windows yet).

## What is Knuth?

[Knuth](https://github.com/k-nuth/kth) ([kth.cash](https://kth.cash)) is a high-performance Bitcoin Cash full node and development platform written in C++23 by the Knuth developers, released under the MIT license. Alongside its full node it includes a wallet library, an Electrum server, compact block filters and Stratum V2 templates.

BCHN Dirty links Knuth 1.11 as a shared library inside the same program. Choosing Knuth runs Knuth's consensus, networking and services, while keeping BCHN Dirty's wallet, screens, console, JSON-RPC server, MINE and P2Pool. The included version is Knuth 1.11 with proposed changes merged in; see [contrib/knuth](contrib/knuth/README.md) for what those are and how to build it.

## Download

From the [Releases page](https://github.com/BitFaced2/bchn-dirty/releases):

| Platform | File |
| --- | --- |
| Windows x64 | `bchn_dirty.exe` |
| Linux x64 | `bchn_dirty_linux_x64.tar.gz` |
| macOS (Apple Silicon) | `bchn_dirty_mac.dmg` |

Verify the SHA256 checksum listed in the release notes before running.

```powershell
# Windows
Get-FileHash bchn_dirty.exe -Algorithm SHA256
```

```
# Linux / macOS
sha256sum <file>
```

## What changed vs mainline BCHN

No changes to the consensus rules or the P2P code. Outside `src/qt/`, the changes are the transaction policy options (`src/policy/`) and Knuth as a second node (`src/knuth/`, `src/interfaces/`, and the places where the wallet asks its node for blocks and coins).

- Global QSS theme: near-black background, green primary (`#0AC18E`), purple accent (`#9D4EDD`)
- Bundled fonts (Inter / Rajdhani / JetBrains Mono) so no system install needed; Orbitron is used when it is installed on the system
- A choice of node: Bitcoin Cash Node or Knuth, with the same wallet
- Overview page rebuilt as a single dashboard: Balances + Node cockpit on top, Send + Receive side-by-side, full transaction history below
- Frameless custom title bar
- Cockpit block-count widget with a huge Orbitron block number
- Modernized 'Request payment' (QR) modal with theme fonts + copy/save actions
- Sync overlay reduced from full-window dim to a compact top-right toast that lets you keep using the dashboard while resyncing
- Custom app icon + `BCHN Dirty` branding (splash, window title, About, `.exe` metadata)

See the full commit list on the [`bchn-dirty` branch](https://github.com/BitFaced2/bchn-dirty/commits/bchn-dirty).

## Verify what actually changed

Upstream base commit: **`89a591f`** (BCHN `master` at v29.0.0 release, from [gitlab.com/bitcoin-cash-node/bitcoin-cash-node](https://gitlab.com/bitcoin-cash-node/bitcoin-cash-node)).

```
git clone https://gitlab.com/bitcoin-cash-node/bitcoin-cash-node upstream
cd upstream && git checkout 89a591f
cd ..
git clone https://github.com/BitFaced2/bchn-dirty
diff -r upstream/src/ bchn-dirty/src/ | less
```

Or use the pre-generated patch attached to each GitHub release (`bchn-dirty.patch`).

## Windows SmartScreen

The binary is not code-signed. On first launch Windows will show *'Windows protected your PC'* — click **More info → Run anyway**.

## Credits and third-party licenses

BCHN Dirty builds on the work of others, with thanks:

- **Bitcoin Cash Node** (and Bitcoin Core and Bitcoin ABC before it): MIT. BCHN Dirty is an unofficial UI mod of BCHN v29.0.0.
- **Knuth** by the Knuth developers, <https://github.com/k-nuth/kth>: MIT License. Knuth runs as the second node inside the program (`libbchn-knuth.so` in the Linux archive), with its wallet and services. Its license text ships beside the library as `lib/knuth-license.txt` in the Linux archive. See [contrib/knuth](contrib/knuth/README.md) for the pinned version and the proposed changes included.
- **Pickaxe Miner** by CyberAshven, <https://github.com/CyberAshven/pickaxe-miner>: GNU Affero General Public License, version 3 only (`AGPL-3.0-only`), with additional terms in its NOTICE. Pickaxe is a separate program, not bundled with BCHN Dirty: MINE and the P2Pool service in Options ask before installing it from its official GitHub release. Its license and notice are included in [contrib/pickaxe-miner](contrib/pickaxe-miner).

## License

BCHN Dirty is MIT, matching upstream BCHN. All original copyright notices preserved. Third-party components keep their own licenses listed above.

---

# Upstream BCHN README

Bitcoin Cash Node
=================

The goal of Bitcoin Cash Node is to create sound money that is usable by everyone
in the world. We believe this is a civilization-changing technology which will
dramatically increase human flourishing, freedom, and prosperity. The project
aims to achieve this goal by implementing a series of optimizations and
protocol upgrades that will enable peer-to-peer digital cash to scale many
orders of magnitude beyond current limits.

What is Bitcoin Cash?
---------------------

Bitcoin Cash is a digital currency that enables instant payments to anyone,
anywhere in the world. It uses peer-to-peer technology to operate with no
central authority: managing transactions and issuing money are carried out
collectively by the network. Bitcoin Cash is a descendant of Bitcoin. It became
a separate currency from the version supported by Bitcoin Core when the two
split on August 1, 2017. Bitcoin Cash and the Bitcoin Core version of Bitcoin
share the same transaction history up until the split.

What is Bitcoin Cash Node?
--------------------------

[Bitcoin Cash Node](https://www.bitcoincashnode.org) is the name of open-source
software which enables the use of Bitcoin Cash. It is a descendant of the
[Bitcoin Core](https://bitcoincore.org) and [Bitcoin ABC](https://www.bitcoinabc.org)
software projects.

License
-------

Bitcoin Cash Node is released under the terms of the MIT license. See
[COPYING](COPYING) for more information or see
[https://opensource.org/licenses/MIT](https://opensource.org/licenses/MIT).

This product includes software developed by the OpenSSL Project for use in the
[OpenSSL Toolkit](https://www.openssl.org/), cryptographic software written by
[Eric Young](mailto:eay@cryptsoft.com), and UPnP software written by Thomas
Bernard.

Development Process
-------------------

Bitcoin Cash Node development takes place at [https://gitlab.com/bitcoin-cash-node/bitcoin-cash-node](https://gitlab.com/bitcoin-cash-node/bitcoin-cash-node)

There is also a source-only mirror of Bitcoin Cash Node on Github at [https://github.com/bitcoin-cash-node/bitcoin-cash-node](https://github.com/bitcoin-cash-node/bitcoin-cash-node).

If you would like to contribute, please read our [contribution guide](https://gitlab.com/bitcoin-cash-node/bitcoin-cash-node/-/blob/master/CONTRIBUTING.md) and feel
free to contact us directly at [bitcoincashnode.slack.com](https://bitcoincashnode.slack.com) or [t.me/bitcoincashnode](https://t.me/bitcoincashnode).

Disclosure Policy
-----------------

We have a [Disclosure Policy](DISCLOSURE_POLICY.md) for responsible disclosure
of security issues.

Further info
------------

See [doc/README.md](doc/README.md) for further info on installation, building,
development and more.
