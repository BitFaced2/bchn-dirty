// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#include <interfaces/node.h>

#include <chainparams.h>
#include <knuth/library.h>
#include <knuth/options.h>
#include <policy/policy.h>
#include <util/system.h>

#include <test/setup_common.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <string>
#include <vector>

BOOST_FIXTURE_TEST_SUITE(node_library_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(registry_and_factory) {
    const auto backends = interfaces::ListNodeLibraryBackends();
    BOOST_REQUIRE_EQUAL(backends.size(), 2U);

    BOOST_CHECK(backends[0].id == interfaces::NodeLibrary::BCHN);
    BOOST_CHECK_EQUAL(std::string(backends[0].key), "bchn");
    BOOST_CHECK(backends[0].isAvailable());
    BOOST_CHECK(backends[0].create != nullptr);

    BOOST_CHECK(backends[1].id == interfaces::NodeLibrary::Knuth);
    BOOST_CHECK_EQUAL(std::string(backends[1].key), "knuth");
    // The test program comes without the Knuth library: the registry says so
    // instead of offering it.
    BOOST_CHECK(!backends[1].isAvailable());
    BOOST_CHECK(!backends[1].whyUnavailable().empty());
    BOOST_CHECK(backends[0].whyUnavailable().empty());

    const auto *bchn = interfaces::FindNodeLibraryBackend("bchn");
    BOOST_REQUIRE(bchn != nullptr);
    BOOST_CHECK(bchn->id == interfaces::NodeLibrary::BCHN);
    BOOST_CHECK(bchn->isAvailable());

    const auto *knuth = interfaces::FindNodeLibraryBackend("knuth");
    BOOST_REQUIRE(knuth != nullptr);
    BOOST_CHECK(knuth->id == interfaces::NodeLibrary::Knuth);
    BOOST_CHECK(!knuth->isAvailable());

    BOOST_CHECK(interfaces::FindNodeLibraryBackend("unknown") == nullptr);
    BOOST_CHECK(interfaces::FindNodeLibraryBackend("") == nullptr);

    BOOST_CHECK(interfaces::IsNodeLibraryAvailable("bchn"));
    BOOST_CHECK(!interfaces::IsNodeLibraryAvailable("knuth"));
    BOOST_CHECK(!interfaces::IsNodeLibraryAvailable("unknown"));
    BOOST_CHECK(!interfaces::IsNodeLibraryAvailable(""));

    BOOST_CHECK(interfaces::MakeNodeLibrary("bchn") != nullptr);
    BOOST_CHECK(interfaces::MakeNode() != nullptr);
    BOOST_CHECK(interfaces::MakeNodeLibrary("knuth") == nullptr);
    BOOST_CHECK(interfaces::MakeNodeLibrary("unknown") == nullptr);
    BOOST_CHECK(interfaces::MakeNodeLibrary("") == nullptr);
}

BOOST_AUTO_TEST_CASE(knuth_library_files) {
    std::string reason;
    BOOST_CHECK(knuth::LoadLibraryFile((GetDataDir() / "missing.so").string(), reason) == nullptr);
    BOOST_CHECK(!reason.empty());
#ifdef __linux__
    // A library, but another one.
    reason.clear();
    BOOST_CHECK(knuth::LoadLibraryFile("libc.so.6", reason) == nullptr);
    BOOST_CHECK(!reason.empty());
#endif
}

namespace {

struct KnuthOptions {
    bool ok;
    std::string error;
    knuth::Options result;

    explicit KnuthOptions(std::vector<const char *> argv, const std::string &network = CBaseChainParams::MAIN) {
        ArgsManager args;
        for (const char *name :
             {"-addnode", "-assumevalid", "-bind", "-connect", "-dnsseed", "-knuth", "-listen", "-maxconnections",
              "-maxmempool", "-minrelaytxfee", "-onlynet", "-par", "-peerbloomfilters", "-port", "-proxy",
              "-proxyrandomize", "-prune", "-seednode", "-txindex", "-upgrade12activationtime", "-zmqpubhashblock",
              "-zmqpubrawtx"}) {
            args.AddArg(name, "", ArgsManager::ALLOW_ANY, OptionsCategory::OPTIONS);
        }
        argv.insert(argv.begin(), "test");
        std::string parse_error;
        BOOST_REQUIRE_MESSAGE(args.ParseParameters(argv.size(), argv.data(), parse_error), parse_error);
        ok = knuth::MakeOptions(args, *CreateChainParams(network), DefaultStandardPolicy(network), "/folder", result,
                                error);
        BOOST_CHECK_EQUAL(ok, error.empty());
    }

    int count(const std::string &option) const {
        return std::count(result.options.begin(), result.options.end(), option);
    }
    /** Whether an option is given at all, with any value. */
    bool has(const std::string &name) const {
        return std::any_of(result.options.begin(), result.options.end(), [&name](const std::string &option) {
            return option.compare(0, name.size() + 1, name + "=") == 0;
        });
    }
};

} // namespace

BOOST_AUTO_TEST_CASE(knuth_options_defaults) {
    const KnuthOptions options({});
    BOOST_REQUIRE(options.ok);
    BOOST_CHECK_EQUAL(options.count("--network=mainnet"), 1);
    BOOST_CHECK_EQUAL(options.count("--db.directory=/folder/chain"), 1);
    BOOST_CHECK_EQUAL(options.count("--log.debug_file=/folder/debug.log"), 1);
    BOOST_CHECK_EQUAL(options.count("--net.inbound_port=8333"), 1);
    BOOST_CHECK_EQUAL(options.count("--node.acceptnonstdtxn=false"), 1);
    BOOST_CHECK_EQUAL(options.count("--node.standardness.maximum_transaction_size=1000000"), 1);
    BOOST_CHECK_EQUAL(options.count("--rpc.enabled=false"), 1);
    for (const char *name : {"--net.proxy", "--net.peer", "--net.seed", "--net.outbound_connections",
                             "--net.host_pool_capacity", "--db.prune_keep_blocks", "--zmq.pubhashblock"}) {
        BOOST_CHECK_MESSAGE(!options.has(name), name);
    }
    BOOST_CHECK(options.result.notes.empty());

    // Every network of this program is one of Knuth, on its own port.
    for (const auto &[network, option] : std::vector<std::pair<std::string, std::string>>{
             {CBaseChainParams::TESTNET, "testnet"},
             {CBaseChainParams::TESTNET4, "testnet4"},
             {CBaseChainParams::SCALENET, "scalenet"},
             {CBaseChainParams::CHIPNET, "chipnet"},
             {CBaseChainParams::REGTEST, "regtest"}}) {
        const KnuthOptions other({}, network);
        BOOST_REQUIRE(other.ok);
        BOOST_CHECK_EQUAL(other.count("--network=" + option), 1);
        BOOST_CHECK_EQUAL(
            other.count(strprintf("--net.inbound_port=%d", CreateChainParams(network)->GetDefaultPort())), 1);
    }
}

BOOST_AUTO_TEST_CASE(knuth_options_connections) {
    // -connect: these nodes and no others, in either direction.
    const KnuthOptions connect({"-connect=192.0.2.1", "-connect=[2001:db8::1]:1234", "-seednode=192.0.2.9"});
    BOOST_REQUIRE(connect.ok);
    BOOST_CHECK_EQUAL(connect.count("--net.peer=192.0.2.1:8333"), 1);
    BOOST_CHECK_EQUAL(connect.count("--net.peer=[2001:db8::1]:1234"), 1);
    BOOST_CHECK_EQUAL(connect.count("--net.outbound_connections=0"), 1);
    BOOST_CHECK_EQUAL(connect.count("--net.host_pool_capacity=0"), 1);
    BOOST_CHECK_EQUAL(connect.count("--net.inbound_port=0"), 1);
    BOOST_CHECK(!connect.has("--net.seed"));

    // -connect=0 is no nodes at all.
    for (const char *none : {"-connect=0", "-noconnect"}) {
        const KnuthOptions options({none, "-maxconnections=40"});
        BOOST_REQUIRE(options.ok);
        BOOST_CHECK(!options.has("--net.peer"));
        BOOST_CHECK_EQUAL(options.count("--net.outbound_connections=0"), 1);
        BOOST_CHECK(!options.count("--net.outbound_connections=32"));
        BOOST_CHECK_EQUAL(options.count("--net.host_pool_capacity=0"), 1);
    }

    const KnuthOptions added({"-addnode=node.example", "-seednode=seed.example:1", "-port=9000", "-maxconnections=40"});
    BOOST_REQUIRE(added.ok);
    BOOST_CHECK_EQUAL(added.count("--net.peer=node.example:8333"), 1);
    BOOST_CHECK_EQUAL(added.count("--net.seed=seed.example:1"), 1);
    BOOST_CHECK_EQUAL(added.count("--net.inbound_port=9000"), 1);
    BOOST_CHECK_EQUAL(added.count("--net.outbound_connections=32"), 1);
    BOOST_CHECK_EQUAL(added.count("--net.inbound_connections=8"), 1);

    BOOST_CHECK_EQUAL(KnuthOptions({"-listen=0"}).count("--net.inbound_port=0"), 1);
    // With -connect it listens only when asked to.
    BOOST_CHECK_EQUAL(KnuthOptions({"-connect=192.0.2.1"}).count("--net.inbound_port=0"), 1);
    BOOST_CHECK_EQUAL(KnuthOptions({"-connect=192.0.2.1", "-listen=1"}).count("--net.inbound_port=8333"), 1);
    BOOST_CHECK_EQUAL(KnuthOptions({"-dnsseed=0"}).count("--net.host_pool_capacity=0"), 1);
    // Listening on one address only is not possible: it does not listen on all.
    const KnuthOptions bind({"-bind=192.0.2.1"});
    BOOST_CHECK_EQUAL(bind.count("--net.inbound_port=0"), 1);
    BOOST_CHECK_EQUAL(bind.result.notes.size(), 1U);
}

BOOST_AUTO_TEST_CASE(knuth_options_privacy) {
    const KnuthOptions proxy({"-proxy=127.0.0.1"});
    BOOST_REQUIRE(proxy.ok);
    BOOST_CHECK_EQUAL(proxy.count("--net.proxy=127.0.0.1:9050"), 1);
    BOOST_CHECK_EQUAL(proxy.count("--net.proxy_randomize=true"), 1);
    BOOST_CHECK_EQUAL(proxy.count("--net.inbound_port=0"), 1);
    BOOST_CHECK(!KnuthOptions({"-proxy=0"}).has("--net.proxy"));
    BOOST_CHECK(!KnuthOptions({"-proxy=proxy.example:9050"}).ok);

    // What cannot be kept is refused, never dropped.
    BOOST_CHECK(!KnuthOptions({"-onlynet=onion"}).ok);
    BOOST_CHECK(!KnuthOptions({"-onlynet=onion", "-proxy=127.0.0.1:9050"}).ok);
    BOOST_CHECK(!KnuthOptions({"-onlynet=onion", "-onlynet=ipv4"}).ok);
    BOOST_CHECK(!KnuthOptions({"-onlynet=ipv6"}).ok);
    BOOST_CHECK_EQUAL(KnuthOptions({"-onlynet=ipv4"}).count("--net.use_ipv6=false"), 1);
    const KnuthOptions both({"-onlynet=ipv4", "-onlynet=ipv6"});
    BOOST_CHECK(both.ok);
    BOOST_CHECK(!both.has("--net.use_ipv6"));
}

BOOST_AUTO_TEST_CASE(knuth_options_chain_and_policy) {
    BOOST_CHECK(!KnuthOptions({"-upgrade12activationtime=1"}).ok);
    BOOST_CHECK(!KnuthOptions({"-prune=0"}).has("--db.prune_keep_blocks"));
    BOOST_CHECK_EQUAL(KnuthOptions({"-prune=550"}).count("--db.prune_keep_blocks=288"), 1);
    BOOST_CHECK_EQUAL(KnuthOptions({"-assumevalid=0"}).count("--chain.full_validation=true"), 1);
    BOOST_CHECK_EQUAL(KnuthOptions({"-par=3"}).count("--chain.cores=3"), 1);
    BOOST_CHECK(!KnuthOptions({"-par=-1"}).has("--chain.cores"));
    // Satoshis per 1000 bytes there, per byte here.
    BOOST_CHECK_EQUAL(KnuthOptions({"-minrelaytxfee=0.00001"}).count("--node.byte_fee_satoshis=1.000"), 1);
    BOOST_CHECK_EQUAL(KnuthOptions({"-minrelaytxfee=0.00000999"}).count("--node.byte_fee_satoshis=0.999"), 1);
    BOOST_CHECK(!KnuthOptions({"-minrelaytxfee=x"}).ok);
    BOOST_CHECK_EQUAL(KnuthOptions({"-maxmempool=300"}).count("--node.mempool_max_mb=300"), 1);
    BOOST_CHECK_EQUAL(KnuthOptions({}, CBaseChainParams::REGTEST)
                          .count("--node.standardness.maximum_transaction_size=100000"),
                      1);
}

BOOST_AUTO_TEST_CASE(knuth_options_services) {
    // The RPC server is the one of this program, so that wallets and clients find the same with either node.
    BOOST_CHECK_EQUAL(KnuthOptions({}).count("--rpc.enabled=false"), 1);
    BOOST_CHECK_EQUAL(KnuthOptions({}).count("--node.bloom_filters=true"), 1);
    BOOST_CHECK_EQUAL(KnuthOptions({"-peerbloomfilters=0"}).count("--node.bloom_filters=false"), 1);
    const KnuthOptions zmq({"-zmqpubhashblock=tcp://127.0.0.1:28332", "-zmqpubrawtx=tcp://127.0.0.1:28333"});
    BOOST_REQUIRE(zmq.ok);
    BOOST_CHECK_EQUAL(zmq.count("--zmq.pubhashblock=tcp://127.0.0.1:28332"), 1);
    BOOST_CHECK_EQUAL(zmq.count("--zmq.pubrawtx=tcp://127.0.0.1:28333"), 1);
    BOOST_CHECK(!zmq.has("--zmq.pubhashtx"));
    BOOST_CHECK(!KnuthOptions({"-zmqpubrawtx=tcp://127.0.0.1:1", "-zmqpubrawtx=tcp://127.0.0.1:2"}).ok);
    // What Knuth does not have goes to the log.
    BOOST_CHECK_EQUAL(KnuthOptions({"-txindex=1"}).result.notes.size(), 1U);
}

BOOST_AUTO_TEST_CASE(knuth_options_of_its_own) {
    const KnuthOptions options({"-knuth=node.wallet_electrum=127.0.0.1:50001", "-knuth=sv2.enabled=true",
                                "-knuth=net.peer=192.0.2.1:8333", "-knuth=net.peer=192.0.2.2:8333"});
    BOOST_REQUIRE(options.ok);
    BOOST_CHECK_EQUAL(options.count("--node.wallet_electrum=127.0.0.1:50001"), 1);
    BOOST_CHECK_EQUAL(options.count("--sv2.enabled=true"), 1);
    BOOST_CHECK_EQUAL(options.count("--net.peer=192.0.2.1:8333"), 1);
    BOOST_CHECK_EQUAL(options.count("--net.peer=192.0.2.2:8333"), 1);
    for (const char *const refused : {"-knuth", "-knuth=sv2.enabled", "-knuth==1"}) {
        BOOST_CHECK_MESSAGE(!KnuthOptions({refused}).ok, refused);
    }
    // One setting for one thing: the network, the folder and the proxy of this program are not changed behind it.
    BOOST_CHECK(!KnuthOptions({"-knuth=network=chipnet"}).ok);
    BOOST_CHECK(!KnuthOptions({"-knuth=db.directory=/elsewhere"}).ok);
    BOOST_CHECK(!KnuthOptions({"-knuth=rpc.enabled=true"}).ok);
    BOOST_CHECK(!KnuthOptions({"-proxy=127.0.0.1:9050", "-knuth=net.proxy=127.0.0.1:1"}).ok);
    BOOST_CHECK(!KnuthOptions({"-knuth=sv2.port=1", "-knuth=sv2.port=2"}).ok);
    // The name has to be the same, not its beginning.
    BOOST_CHECK(KnuthOptions({"-proxy=127.0.0.1:9050", "-knuth=net.prox=1"}).ok);
}

BOOST_AUTO_TEST_SUITE_END()
