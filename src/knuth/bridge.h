// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_KNUTH_BRIDGE_H
#define BITCOIN_KNUTH_BRIDGE_H

/**
 * The C interface of the Knuth node library (libbchn-knuth).
 *
 * Knuth is C++23 and needs a newer compiler than this program, its own Boost
 * and its own libsecp256k1. The library is therefore built on its own, from
 * bridge.cpp and a pinned Knuth (contrib/knuth), keeps all of that
 * inside, and exports the functions below and nothing else. The program loads
 * it while it runs, so a build or a computer without it still runs BCHN.
 *
 * Only C types cross this interface and no function throws. Strings are UTF-8.
 * Blocks, headers and transactions are the bytes nodes send each other.
 * Hashes are 32 bytes in the order they have inside a block.
 */

#include <cstddef>
#include <cstdint>

#if defined(__GNUC__)
#define KNUTH_BRIDGE_API __attribute__((visibility("default")))
#else
#define KNUTH_BRIDGE_API
#endif

/** Raised with every change of the functions or structures below. */
#define KNUTH_BRIDGE_ABI 2

#ifdef __cplusplus
extern "C" {
#endif

typedef struct knuth_bridge knuth_bridge;

/** What a running node knows about itself. */
typedef struct knuth_bridge_status {
    /** Height, hash and time of the last block that is connected. */
    int64_t block_height;
    int64_t block_time;
    uint8_t block_hash[32];
    /** Height, hash and time of the best header. */
    int64_t header_height;
    int64_t header_time;
    uint8_t header_hash[32];
    /** 1 when every known header has its block and the last one is recent. */
    int32_t synchronized;
    uint32_t connections;
    uint64_t mempool_transactions;
    uint64_t mempool_bytes;
} knuth_bridge_status;

typedef struct knuth_bridge_peer {
    /** Names the peer for knuth_bridge_disconnect() while it is connected. */
    uint64_t id;
    /** IP address and port, or host name and port behind a proxy. */
    const char *address;
    const char *user_agent;
    uint64_t services;
    uint32_t version;
    int64_t start_height;
    int32_t inbound;
    int32_t relays_transactions;
    uint64_t bytes_received;
    uint64_t bytes_sent;
    uint32_t ping_milliseconds;
    uint64_t connected_seconds;
} knuth_bridge_peer;

typedef void (*knuth_bridge_peer_fn)(void *context, const knuth_bridge_peer *peer);
typedef void (*knuth_bridge_text_fn)(void *context, const char *text, size_t size);
typedef void (*knuth_bridge_data_fn)(void *context, const uint8_t *data, size_t size);
typedef void (*knuth_bridge_proof_fn)(void *context, const uint8_t transaction[32], const uint8_t *data, size_t size);

/** For knuth_bridge_get_transactions(): every transaction, whenever it came. */
#define KNUTH_BRIDGE_ALL_TRANSACTIONS UINT64_MAX

/** KNUTH_BRIDGE_ABI of the library. Check it before any other call. */
KNUTH_BRIDGE_API uint32_t knuth_bridge_abi(void);

/** Version of Knuth inside the library, for example "1.11.0". */
KNUTH_BRIDGE_API const char *knuth_bridge_version(void);

/**
 * Create a node from the options of the Knuth program, for example
 * "--network=chipnet" "--db.directory=/path". Knuth's own parser reads and
 * checks them. Nothing is started. Returns NULL, with the reason given to
 * on_error, when an option is refused.
 */
KNUTH_BRIDGE_API knuth_bridge *knuth_bridge_create(int argc, const char *const argv[], knuth_bridge_text_fn on_error,
                                                   void *context);

/**
 * Start the node and wait until it runs. Creates the database on a first run.
 * Returns 1, or 0 with the reason given to on_error. A node starts once.
 */
KNUTH_BRIDGE_API int knuth_bridge_start(knuth_bridge *node, knuth_bridge_text_fn on_error, void *context);

/** Wait up to this long for the node to end by itself. Returns 1 if it has. */
KNUTH_BRIDGE_API int knuth_bridge_wait_ended(knuth_bridge *node, uint32_t milliseconds);

/** Stop the node and wait until it has. Calls in progress return early. */
KNUTH_BRIDGE_API void knuth_bridge_stop(knuth_bridge *node);

/** Stop the node if it runs and free it. No other call may be in progress. */
KNUTH_BRIDGE_API void knuth_bridge_destroy(knuth_bridge *node);

/** Fill in the status. Returns 0 when the node does not run. */
KNUTH_BRIDGE_API int knuth_bridge_get_status(knuth_bridge *node, knuth_bridge_status *status);

/** Call fn for every connected peer. Returns 0 when the node does not run. */
KNUTH_BRIDGE_API int knuth_bridge_get_peers(knuth_bridge *node, knuth_bridge_peer_fn fn, void *context);

/** Disconnect a peer. Returns 0 when it is not connected. */
KNUTH_BRIDGE_API int knuth_bridge_disconnect(knuth_bridge *node, uint64_t peer);

/**
 * Answer one JSON-RPC request with Knuth's own methods. The response object
 * goes to on_response. Returns 0 when the node does not run or stops first.
 */
KNUTH_BRIDGE_API int knuth_bridge_rpc(knuth_bridge *node, const char *request, size_t size,
                                      knuth_bridge_text_fn on_response, void *context);

/** Call fn with the name of every JSON-RPC method, in order. */
KNUTH_BRIDGE_API void knuth_bridge_rpc_methods(knuth_bridge *node, knuth_bridge_text_fn fn, void *context);

/**
 * Call fn with the header of each connected block from height first on, at most
 * count of them. Returns 0 when the node does not run. The chain can change
 * between two calls, so check that each header follows the one before.
 */
KNUTH_BRIDGE_API int knuth_bridge_get_headers(knuth_bridge *node, int64_t first, uint32_t count,
                                              knuth_bridge_data_fn fn, void *context);

/**
 * Call fn with a stored block, also one that is not on the chain any more.
 * Returns 0 when the node does not have it.
 */
KNUTH_BRIDGE_API int knuth_bridge_get_block(knuth_bridge *node, const uint8_t hash[32], knuth_bridge_data_fn fn,
                                            void *context);

/**
 * Call fn with the transactions the mempool accepted after the one numbered
 * after, in order and at most limit of them, that are still there. Sets last to
 * the number to ask with next time. Returns 0 when the node does not run.
 */
KNUTH_BRIDGE_API int knuth_bridge_get_transactions(knuth_bridge *node, uint64_t after, uint32_t limit,
                                                   knuth_bridge_data_fn fn, void *context, uint64_t *last);

/** Returns 1 when the mempool has this transaction. */
KNUTH_BRIDGE_API int knuth_bridge_has_transaction(knuth_bridge *node, const uint8_t hash[32]);

/**
 * Tell every peer about a transaction of the mempool again. The node tells each
 * peer once by itself, but not those that connect later.
 */
KNUTH_BRIDGE_API int knuth_bridge_announce_transaction(knuth_bridge *node, const uint8_t hash[32]);

/** Call fn with every double spend proof about a transaction of the mempool, and the hash of that transaction. */
KNUTH_BRIDGE_API int knuth_bridge_get_double_spend_proofs(knuth_bridge *node, knuth_bridge_proof_fn fn, void *context);

#ifdef __cplusplus
}
#endif

#endif // BITCOIN_KNUTH_BRIDGE_H
