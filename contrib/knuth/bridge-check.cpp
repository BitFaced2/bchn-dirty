// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Runs a Knuth node library the way BCHN Dirty does: loads the file, starts a
// regtest node without peers in a new folder, asks it a few things, stops it
// and starts it again on the same files. Exits with 1 at the first surprise.

#include <knuth/bridge.h>

#include <dlfcn.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace {

void Check(bool condition, const std::string &what) {
    std::printf("%s: %s\n", condition ? "ok" : "FAILED", what.c_str());
    if (!condition) {
        std::exit(1);
    }
}

void Append(void *context, const char *text, size_t size) {
    static_cast<std::string *>(context)->append(text, size);
}

void Count(void *context, const char *, size_t) {
    ++*static_cast<int *>(context);
}

void AppendBytes(void *context, const uint8_t *data, size_t size) {
    static_cast<std::string *>(context)->append(reinterpret_cast<const char *>(data), size);
}

template <typename Function>
Function Find(void *library, const char *name) {
    void *const function = dlsym(library, name);
    Check(function != nullptr, std::string("has ") + name);
    return reinterpret_cast<Function>(function);
}

} // namespace

#define FIND(name) const auto name = Find<decltype(&::name)>(library, #name)

int main(int argc, char *argv[]) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s LIBRARY NEW_FOLDER\n", argv[0]);
        return 2;
    }
    const std::string folder = argv[2];
    void *const library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        std::fprintf(stderr, "%s\n", dlerror());
        return 1;
    }
    FIND(knuth_bridge_abi);
    FIND(knuth_bridge_version);
    FIND(knuth_bridge_create);
    FIND(knuth_bridge_start);
    FIND(knuth_bridge_wait_ended);
    FIND(knuth_bridge_stop);
    FIND(knuth_bridge_destroy);
    FIND(knuth_bridge_get_status);
    FIND(knuth_bridge_get_peers);
    FIND(knuth_bridge_disconnect);
    FIND(knuth_bridge_rpc);
    FIND(knuth_bridge_rpc_methods);
    FIND(knuth_bridge_get_headers);
    FIND(knuth_bridge_get_block);
    FIND(knuth_bridge_get_transactions);
    FIND(knuth_bridge_has_transaction);
    FIND(knuth_bridge_announce_transaction);
    FIND(knuth_bridge_get_double_spend_proofs);
    Check(knuth_bridge_abi() == KNUTH_BRIDGE_ABI, "same interface");
    std::printf("Knuth %s\n", knuth_bridge_version());

    std::string error;
    for (const char *const refused : {"--no.such.option=1", "--net.prox=127.0.0.1:9050", "--net.inbound_port=x"}) {
        error.clear();
        const bool is_refused = !knuth_bridge_create(1, &refused, &Append, &error);
        Check(is_refused && !error.empty(), std::string("refuses ") + refused + ": " + error);
    }

    // One option of each part this library is built with.
    const std::vector<std::string> options = {
        "--network=regtest",
        "--db.directory=" + folder + "/chain",
        "--net.hosts_file=" + folder + "/peers.json",
        "--log.debug_file=" + folder + "/debug.log",
        "--log.error_file=" + folder + "/error.log",
        "--net.inbound_port=0",
        "--net.outbound_connections=0",
        "--net.host_pool_capacity=0",
        "--net.proxy=127.0.0.1:9050",
        "--rpc.enabled=false",
        "--node.bloom_filters=true",
        "--node.compact_filters=true",
        "--node.wallet_electrum=127.0.0.1:0",
        "--net.i2psam=127.0.0.1:7656",
        "--sv2.enabled=true",
        "--sv2.port=0",
        "--zmq.pubhashblock=tcp://127.0.0.1:28399",
    };
    std::vector<const char *> arguments;
    for (const std::string &option : options) {
        arguments.push_back(option.c_str());
    }

    for (const char *const run : {"first run", "second run"}) {
        error.clear();
        knuth_bridge *const node = knuth_bridge_create(int(arguments.size()), arguments.data(), &Append, &error);
        Check(node != nullptr, std::string(run) + ": accepts its options " + error);
        knuth_bridge_status status{};
        Check(!knuth_bridge_get_status(node, &status), "no status before the start");
        const bool started = knuth_bridge_start(node, &Append, &error);
        Check(started, "starts " + error);
        int polls = 0;
        while (!knuth_bridge_get_status(node, &status) && ++polls < 100) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        Check(polls < 100, "has a status after " + std::to_string(polls) + " polls");
        Check(status.block_height == 0 && status.header_height == 0 && status.block_time > 0, "is at the first block");
        Check(status.connections == 0 && status.mempool_transactions == 0, "has no peers and no transactions");
        Check(knuth_bridge_get_peers(node, [](void *, const knuth_bridge_peer *) {}, nullptr), "lists its peers");
        Check(!knuth_bridge_disconnect(node, 1), "has no peer to disconnect");

        int methods = 0;
        knuth_bridge_rpc_methods(node, &Count, &methods);
        Check(methods > 20, std::to_string(methods) + " RPC methods");
        const std::string request = R"({"jsonrpc":"1.0","id":1,"method":"getblockcount","params":[]})";
        std::string response;
        Check(knuth_bridge_rpc(node, request.data(), request.size(), &Append, &response), "answers a request");
        Check(response.find("\"result\":0") != std::string::npos, response);

        std::string headers;
        Check(knuth_bridge_get_headers(node, 0, 10, &AppendBytes, &headers) && headers.size() == 80,
              "has the header of the first block");
        headers.clear();
        Check(knuth_bridge_get_headers(node, 1, 10, &AppendBytes, &headers) && headers.empty(), "and no other");
        std::string block;
        Check(knuth_bridge_get_block(node, status.block_hash, &AppendBytes, &block) && block.size() > 80,
              "has the first block");
        const uint8_t unknown[32] = {1};
        Check(!knuth_bridge_get_block(node, unknown, &AppendBytes, &block), "has no other block");
        std::string transactions;
        uint64_t last = 1;
        Check(knuth_bridge_get_transactions(node, KNUTH_BRIDGE_ALL_TRANSACTIONS, 10, &AppendBytes, &transactions,
                                            &last) &&
                  transactions.empty() && last == 0,
              "gives every transaction of the empty mempool");
        Check(knuth_bridge_get_transactions(node, last, 10, &AppendBytes, &transactions, &last) &&
                  transactions.empty() && last == 0,
              "and goes on from there");
        Check(!knuth_bridge_has_transaction(node, unknown), "does not have an unknown transaction");
        Check(knuth_bridge_announce_transaction(node, unknown), "announces to nobody");
        Check(knuth_bridge_get_double_spend_proofs(
                  node, [](void *, const uint8_t[32], const uint8_t *, size_t) {}, nullptr),
              "lists its double spend proofs");

        Check(!knuth_bridge_wait_ended(node, 100), "keeps running");
        knuth_bridge_stop(node);
        Check(!knuth_bridge_get_status(node, &status), "no status after the stop");
        Check(!knuth_bridge_rpc(node, request.data(), request.size(), &Append, &response), "no answer after the stop");
        Check(!knuth_bridge_get_headers(node, 0, 1, &AppendBytes, &headers) &&
                  !knuth_bridge_has_transaction(node, unknown),
              "nor any data");
        knuth_bridge_destroy(node);
    }
    std::printf("all checks passed\n");
    return 0;
}
