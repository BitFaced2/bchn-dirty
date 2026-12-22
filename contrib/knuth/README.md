Knuth node library
==================

BCHN Dirty asks before a node first starts which node library to run. BCHN is part of the program. Knuth is a shared
library, `libbchn-knuth.so` or `libbchn-knuth.dylib`, that holds the whole [Knuth](https://github.com/k-nuth/kth) node
and that `bitcoin-qt` loads into its own process when Knuth is chosen. Nothing in Knuth is changed: the library is the
pinned Knuth release and the small C interface in [src/knuth/bridge.h](../../src/knuth/bridge.h).

The two are built apart because they need different compilers. BCHN is C++20 and builds with what a stable distribution
has. Knuth is C++23 and wants GCC 16 or Apple Clang 21.

## Build

    python3 -m venv venv
    venv/bin/pip install --no-deps --require-hashes -r contrib/knuth/requirements.txt
    PATH="$PWD/venv/bin:$PATH" contrib/knuth/build.sh knuth-library

The script fetches the pinned Knuth commit, builds it with Conan, links the library, and runs `bridge-check`, which
starts and stops a regtest node through it twice. A tree that is already there can be used with `KNUTH_SRC`.

## Where the program looks

1. the file given with `-knuthlibrary=<file>`
2. the folder of the program
3. `lib` beside the folder of the program on Linux, `Contents/Frameworks` of the app on macOS

Without the library, or when it cannot run here, the choice is shown but disabled, with the reason beside it.

## Where it runs

- Linux x86_64 with glibc 2.38 or newer (Ubuntu 24.04, Debian 13) and a processor with AVX2
- macOS 26 on Apple Silicon
- not Windows: Knuth does not run there yet

## What works with Knuth

The overview of the node, its peers, sync progress, the console, and the JSON-RPC server on the usual port with the
usual cookie or `-rpcuser` and `-rpcpassword`, so MINE works as it does with BCHN. The console and the server offer the
methods Knuth has; `stop` works in the console only.

The wallet does not run with Knuth, because it is built on the chain database of BCHN. The Knuth chain is in `knuth`
in the data folder, apart from that of BCHN, so changing between them loses nothing and each syncs for itself.

Settings keep their names. Those with a meaning in Knuth are passed on, a few that have none are named in `debug.log`,
and those that would make the node do something other than what was asked for, such as `-onlynet=onion`, stop it from
starting with a message.

## Update Knuth

Change `KNUTH_VERSION` and `KNUTH_COMMIT` in `build.sh` and the version in `conanfile.txt`, read what changed in the
headers `src/knuth/bridge.cpp` includes, and build. Raise `KNUTH_BRIDGE_ABI` when `bridge.h` itself changes.
