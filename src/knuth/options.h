// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#pragma once

#include <fs.h>

#include <string>
#include <vector>

class ArgsManager;
class CChainParams;
struct StandardPolicy;

namespace knuth {

/** The address, user name and password of the RPC server. */
struct RpcLogin {
    int port;
    std::string user;
    std::string password;
};

/** The settings of this program as options of Knuth. */
struct Options {
    std::vector<std::string> options;
    /** Settings that were given and that Knuth does not follow, for the log. */
    std::vector<std::string> notes;
};

/**
 * Translate the settings of this program to options of Knuth. A setting that keeps the user private or decides which
 * chain is followed is never dropped: when Knuth cannot follow one, this returns false and the reason, and the node
 * must not start.
 *
 * @param[in] folder  where Knuth keeps its data, already made. Its own files stay apart from those of BCHN.
 * @param[in] rpc     login of the RPC server, or nullptr to run without one
 */
bool MakeOptions(const ArgsManager &args, const CChainParams &params, const StandardPolicy &policy,
                 const fs::path &folder, const RpcLogin *rpc, Options &options, std::string &error);

} // namespace knuth
