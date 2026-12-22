// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#pragma once

#include <knuth/bridge.h>

#include <memory>
#include <string>

namespace knuth {

/** File name of the Knuth node library on this system. */
extern const char *const LIBRARY_NAME;

/** The functions of a loaded Knuth node library. */
struct Library {
    std::string path;
    decltype(&knuth_bridge_version) version;
    decltype(&knuth_bridge_create) create;
    decltype(&knuth_bridge_start) start;
    decltype(&knuth_bridge_wait_ended) wait_ended;
    decltype(&knuth_bridge_stop) stop;
    decltype(&knuth_bridge_destroy) destroy;
    decltype(&knuth_bridge_get_status) get_status;
    decltype(&knuth_bridge_get_peers) get_peers;
    decltype(&knuth_bridge_disconnect) disconnect;
    decltype(&knuth_bridge_rpc) rpc;
    decltype(&knuth_bridge_rpc_methods) rpc_methods;
    decltype(&knuth_bridge_get_headers) get_headers;
    decltype(&knuth_bridge_get_block) get_block;
    decltype(&knuth_bridge_get_transactions) get_transactions;
    decltype(&knuth_bridge_has_transaction) has_transaction;
    decltype(&knuth_bridge_announce_transaction) announce_transaction;
    decltype(&knuth_bridge_get_double_spend_proofs) get_double_spend_proofs;
};

/** Load a library file. Returns nullptr and the reason when it does not work here. */
std::unique_ptr<const Library> LoadLibraryFile(const std::string &path, std::string &reason);

/**
 * The library that comes with this program: the file of -knuthlibrary, or else LIBRARY_NAME in the folder of the
 * program or in the lib folder beside it (Frameworks in a macOS app). Loaded once and kept until the program ends.
 * Returns nullptr and the reason when there is none or it does not work here.
 */
const Library *GetLibrary(std::string &reason);

} // namespace knuth
