Knuth in BCHN Dirty
===================

BCHN Dirty is one Bitcoin Cash program with two nodes to choose from: Bitcoin Cash Node (BCHN) and
[Knuth](https://github.com/k-nuth/kth). It asks before a node first starts, and Settings, Options changes the choice.
Both nodes run inside the program, and both have the same wallet, screens, console, JSON-RPC server, MINE and P2Pool.

## What works with Knuth

- **The wallet.** The same `wallet.dat`, addresses, tokens, labels and backups. Knuth validates the chain and hands the
  wallet its blocks and transactions, and the wallet sends its payments through Knuth. You can change the node at any
  time: the wallet catches up at the next start.
- **The screens.** Overview, history, peers, sync progress, alerts for double spends, and the console.
- **The JSON-RPC server**, on the usual port with the usual cookie or `-rpcuser` and `-rpcpassword`. It has the wallet
  methods of BCHN, the methods of Knuth, and those that need no node. `help` lists them.
- **Mining.** MINE, the P2Pool service, held `getblocktemplate` calls, `-zmqpubhashblock` and `-blocknotify`.
- **Privacy.** `-proxy` and `-onion` for Tor, and I2P with `-knuth=net.i2psam=<address>`.

Knuth can also serve other programs. The first four can be turned on in Options, under the choice of
node, the two filters together.

| Service | Setting |
|---|---|
| Electrum server for wallets on this computer | `-knuth=node.wallet_electrum=127.0.0.1:50001` |
| Compact block filters for light wallets | `-knuth=node.compact_filters=true` |
| Filters for wallets with reusable payment addresses | `-knuth=node.input_prefix_filters=true` |
| Stratum V2 templates for pools and miners, on port 8442 | `-knuth=sv2.enabled=true` |
| Stratum V2 for solo miners | `-knuth=sv2.mining.enabled=true` and `-knuth=sv2.mining.address=<address>` |
| Bloom filters for light wallets | on, `-peerbloomfilters=0` turns it off |

The Electrum server and the filters need all blocks, so not with `-prune`. The Stratum V2 templates are for clients that
know the extension for large Bitcoin Cash templates (0x4C54), such as P2Pool v2.

`-knuth=<option>=<value>` sets any other option of Knuth in the same way, on the command line or in the configuration
file. A name Knuth does not have is an error, and so is an option the program sets from its own settings.

## What is different

- Each node keeps its own copy of the chain and syncs for itself. That of Knuth is in `knuth` in the data folder.
- A few methods of BCHN have no counterpart in Knuth, such as `getpeerinfo` and `gettxoutsetinfo`.
- With `-prune`, blocks that Knuth deletes during its first sync may be gone before an older wallet read them. The
  program warns when that happens. Let Knuth sync without pruning if the wallet has payments that BCHN did not see.
- Knuth keeps its own list of banned peers. It cannot be changed from the peers screen.
- Settings keep their names. The few that Knuth does not follow are named in `debug.log`. The program does not start
  with a setting that Knuth cannot keep and that would matter, such as `-onlynet=onion`.
- The wallet on the screen is that of BCHN Dirty. The seed phrases of Knuth's own wallet library have no screen here.

## Where it runs

- Linux x86_64 with glibc 2.38 or newer (Ubuntu 24.04, Debian 13) and a processor with AVX2
- macOS 26 on Apple Silicon
- not Windows: Knuth does not run there yet

Elsewhere the choice is shown but disabled, with the reason beside it.

## Which Knuth this is

Knuth 1.11 and the changes proposed to it that are not released yet, merged in
[one branch](https://github.com/CyberAshven/kth/tree/start9/knuth-integration). Most of the services above come from
those changes. They are open pull requests at k-nuth/kth, three of them touch how blocks are validated (1107, 1108 and
1109), and the Knuth developers have not reviewed them all. When they are in a Knuth release, that release replaces the
branch. The commit is pinned in `build.sh`.

## How it fits together

Knuth is a shared library, `libbchn-knuth.so` or `libbchn-knuth.dylib`, that `bitcoin-qt` loads into its own process
when Knuth is chosen. It holds the whole node and the small C interface in [src/knuth/bridge.h](../../src/knuth/bridge.h).
The two are built apart because they need different compilers: BCHN is C++20 and builds with what a stable distribution
has, Knuth is C++23 and wants GCC 16 or Apple Clang 21.

[src/knuth/follower.h](../../src/knuth/follower.h) keeps the headers of the connected chain in the block index of the
program and tells the wallets about blocks and transactions. [src/interfaces/knuth.cpp](../../src/interfaces/knuth.cpp)
is Knuth behind the same interface as BCHN.

The program looks for the library in this order:

1. the file given with `-knuthlibrary=<file>`
2. the folder of the program
3. `lib` beside the folder of the program on Linux, `Contents/Frameworks` of the app on macOS

## License

Knuth is released under the MIT license by the Knuth developers, <https://github.com/k-nuth/kth>. The Linux archive
ships Knuth's license beside the library as `lib/knuth-license.txt`, and the macOS app in `Contents/Resources`. Many
thanks to the Knuth developers for Knuth, its wallet and the services it gives BCHN Dirty.

## Build

    python3 -m venv venv
    venv/bin/pip install --no-deps --require-hashes -r contrib/knuth/requirements.txt
    PATH="$PWD/venv/bin:$PATH" contrib/knuth/build.sh knuth-library

The script fetches the pinned Knuth commit, builds it with Conan, links the library, and runs `bridge-check`, which
starts and stops a regtest node through it. A tree that is already there can be used with `KNUTH_SRC`.

To update Knuth, change `KNUTH_VERSION` and `KNUTH_COMMIT` in `build.sh` and the version in `conanfile.txt`, read what
changed in the headers `src/knuth/bridge.cpp` includes, and build. Raise `KNUTH_BRIDGE_ABI` when `bridge.h` itself
changes.
