// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <knuth/options.h>

#include <amount.h>
#include <chainparams.h>
#include <net.h>
#include <netaddress.h>
#include <netbase.h>
#include <policy/policy.h>
#include <script/script.h>
#include <tinyformat.h>
#include <util/moneystr.h>
#include <util/strencodings.h>
#include <util/system.h>
#include <validation.h>

#include <algorithm>
#include <map>
#include <set>

namespace knuth {

namespace {

    /** The connections Knuth opens by default. */
    constexpr int64_t OUTBOUND_CONNECTIONS = 32;

    const std::map<std::string, std::string> NETWORKS = {
        {CBaseChainParams::MAIN, "mainnet"},      {CBaseChainParams::TESTNET, "testnet"},
        {CBaseChainParams::TESTNET4, "testnet4"}, {CBaseChainParams::SCALENET, "scalenet"},
        {CBaseChainParams::CHIPNET, "chipnet"},   {CBaseChainParams::REGTEST, "regtest"},
    };

    /** Rules of the chain that only BCHN lets the user change. */
    const char *const CHAIN_RULES[] = {"-axionactivationtime", "-upgrade12activationtime",
                                       "-upgrade2027activationtime"};

    /** Settings with no counterpart that a user may expect to work. */
    const char *const NOT_FOLLOWED[] = {
        "-bantime", "-blockmaxsize", "-coinstatsindex", "-excessiveblocksize", "-externalip", "-maxuploadtarget",
        "-rest", "-txindex", "-uacomment", "-whitelist", "-zmqpubhashds", "-zmqpubrawds"};

    /** Topics that both publish, under the same name but for the dot. */
    const char *const ZMQ_TOPICS[] = {"hashblock", "hashtx", "rawblock", "rawtx"};

    /** Options of Knuth that hold a list. */
    const std::set<std::string> CAN_REPEAT = {"--chain.checkpoint=", "--net.blacklist=", "--net.peer=",
                                              "--net.seed=", "--sv2.jd.upstream="};

    /** Add the port of the network to a node name without one. */
    std::string WithPort(const std::string &node, const CChainParams &params) {
        int port = params.GetDefaultPort();
        std::string host;
        SplitHostPort(node, port, host);
        return host.find(':') == std::string::npos ? strprintf("%s:%d", host, port) : strprintf("[%s]:%d", host, port);
    }

} // namespace

bool MakeOptions(const ArgsManager &args, const CChainParams &params, const StandardPolicy &policy,
                 const fs::path &folder, Options &result, std::string &error) {
    std::vector<std::string> options;
    std::vector<std::string> notes;
    const auto add = [&options](const std::string &name, const auto &value) {
        options.push_back(strprintf("--%s=%s", name, value));
    };
    const auto add_bool = [&add](const std::string &name, bool value) { add(name, value ? "true" : "false"); };

    const auto network = NETWORKS.find(params.NetworkIDString());
    if (network == NETWORKS.end()) {
        error = strprintf("Knuth does not know the network %s.", params.NetworkIDString());
        return false;
    }
    add("network", network->second);
    for (const char *rule : CHAIN_RULES) {
        if (args.IsArgSet(rule)) {
            error = strprintf("Knuth cannot follow %s. Remove it, or run Bitcoin Cash Node.", rule);
            return false;
        }
    }

    // Files. Relative defaults of Knuth would land in the folder the program was started from.
    add("db.directory", (folder / "chain").string());
    add("net.hosts_file", (folder / "peers.json").string());
    add("log.debug_file", (folder / "debug.log").string());
    add("log.error_file", (folder / "error.log").string());
    add("log.archive_directory", (folder / "log-archive").string());
    if (args.GetArg("-prune", 0) != 0) {
        add("db.prune_keep_blocks", PRUNE_KEEP_BLOCKS);
    }
    if (args.GetArg("-assumevalid", "") == "0") {
        add_bool("chain.full_validation", true);
    }
    if (const int64_t threads = args.GetArg("-par", 0); threads > 0) {
        add("chain.cores", threads);
    }

    // Which nodes to connect to.
    const std::string proxy = args.GetArg("-proxy", "");
    const bool has_proxy = !proxy.empty() && proxy != "0";
    if (has_proxy) {
        const CService address = LookupNumeric(proxy, 9050);
        if (!address.IsValid()) {
            error = strprintf("Knuth needs the IP address of the proxy, not a name: -proxy=%s.", proxy);
            return false;
        }
        add("net.proxy", address.ToStringIPPort());
        add_bool("net.proxy_randomize", args.GetBoolArg("-proxyrandomize", true));
    }
    if (args.IsArgSet("-onlynet")) {
        std::set<Network> networks;
        for (const std::string &name : args.GetArgs("-onlynet")) {
            networks.insert(ParseNetwork(name));
        }
        const bool only_ip = std::all_of(networks.begin(), networks.end(),
                                         [](Network net) { return net == NET_IPV4 || net == NET_IPV6; });
        if (!only_ip || !networks.count(NET_IPV4)) {
            error = "Knuth connects over IPv4 and cannot be limited to the networks of -onlynet. Remove -onlynet, or "
                    "run Bitcoin Cash Node.";
            return false;
        }
        if (!networks.count(NET_IPV6)) {
            add_bool("net.use_ipv6", false);
        }
    }

    const std::vector<std::string> connect = args.GetArgs("-connect");
    const bool only_connect = args.IsArgSet("-connect");
    std::vector<std::string> nodes;
    if (only_connect && !(connect.size() == 1 && connect[0] == "0")) {
        nodes = connect;
    }
    for (const std::string &node : args.GetArgs("-addnode")) {
        nodes.push_back(node);
    }
    for (const std::string &node : nodes) {
        add("net.peer", WithPort(node, params));
    }
    if (only_connect) {
        add("net.outbound_connections", 0);
    }
    if (only_connect || !args.GetBoolArg("-dnsseed", true)) {
        // No room for addresses of other nodes: none is asked for or connected to.
        add("net.host_pool_capacity", 0);
    } else {
        for (const std::string &node : args.GetArgs("-seednode")) {
            add("net.seed", WithPort(node, params));
        }
    }

    // Who may connect to this node.
    bool listen = args.GetBoolArg("-listen", DEFAULT_LISTEN && !only_connect) && !has_proxy;
    if (listen && (args.IsArgSet("-bind") || args.IsArgSet("-whitebind"))) {
        // Knuth listens on every address or on none.
        notes.push_back("Knuth cannot listen on the address of -bind or -whitebind alone, so it does not listen.");
        listen = false;
    }
    add("net.inbound_port", listen ? args.GetArg("-port", params.GetDefaultPort()) : 0);
    if (args.IsArgSet("-maxconnections")) {
        const int64_t connections = std::max<int64_t>(args.GetArg("-maxconnections", 0), 0);
        const int64_t outbound = std::min(connections, OUTBOUND_CONNECTIONS);
        if (!only_connect) {
            add("net.outbound_connections", outbound);
        }
        add("net.inbound_connections", connections - outbound);
    }

    // Which transactions to accept.
    add_bool("node.acceptnonstdtxn", args.GetBoolArg("-acceptnonstdtxn", !params.RequireStandard()));
    add("node.standardness.maximum_transaction_size", policy.max_tx_size);
    add("node.standardness.maximum_datacarrier_bytes", policy.max_datacarrier_bytes);
    if (args.IsArgSet("-minrelaytxfee")) {
        Amount fee = Amount::zero();
        if (!ParseMoney(args.GetArg("-minrelaytxfee", ""), fee)) {
            error = strprintf("Invalid amount for -minrelaytxfee=%s.", args.GetArg("-minrelaytxfee", ""));
            return false;
        }
        const int64_t per_kilobyte = fee / SATOSHI;
        add("node.byte_fee_satoshis", strprintf("%d.%03d", per_kilobyte / 1000, per_kilobyte % 1000));
    }
    if (args.IsArgSet("-maxmempool")) {
        add("node.mempool_max_mb", std::max<int64_t>(args.GetArg("-maxmempool", 0), 0));
    }
    if (args.IsArgSet("-mempoolexpiry")) {
        add("node.mempool_expiry_hours", std::max<int64_t>(args.GetArg("-mempoolexpiry", 0), 0));
    }

    // Who is served. The RPC server is the one of this program.
    add_bool("rpc.enabled", false);
    add_bool("node.bloom_filters", args.GetBoolArg("-peerbloomfilters", DEFAULT_PEERBLOOMFILTERS));
    for (const std::string topic : ZMQ_TOPICS) {
        const std::vector<std::string> addresses = args.GetArgs("-zmqpub" + topic);
        if (addresses.size() > 1) {
            error = strprintf("Knuth publishes on one address: give -zmqpub%s once.", topic);
            return false;
        }
        if (!addresses.empty()) {
            add("zmq.pub" + topic, addresses.front());
        }
    }

    for (const std::string &setting : args.GetArgs("-knuth")) {
        const size_t equals = setting.find('=');
        if (equals == 0 || equals == std::string::npos) {
            error = strprintf("-knuth=%s is not of the form -knuth=<option>=<value>.", setting);
            return false;
        }
        const std::string name = "--" + setting.substr(0, equals + 1);
        const bool is_taken = std::any_of(options.begin(), options.end(), [&name](const std::string &option) {
            return option.compare(0, name.size(), name) == 0;
        });
        if (is_taken && !CAN_REPEAT.count(name)) {
            error = strprintf("-knuth=%s: this program sets that option from its own settings, or it is given twice.",
                              setting);
            return false;
        }
        options.push_back("--" + setting);
    }

    for (const char *name : NOT_FOLLOWED) {
        if (args.IsArgSet(name)) {
            notes.push_back(strprintf("Knuth does not follow %s.", name));
        }
    }
    result.options = std::move(options);
    result.notes = std::move(notes);
    return true;
}

} // namespace knuth
