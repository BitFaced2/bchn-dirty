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

    explicit KnuthOptions(std::vector<const char *> argv, const std::string &network = CBaseChainParams::MAIN,
                          const knuth::RpcLogin *rpc = nullptr) {
        ArgsManager args;
        for (const char *name :
             {"-addnode", "-assumevalid", "-bind", "-connect", "-dnsseed", "-listen", "-maxconnections", "-maxmempool",
              "-minrelaytxfee", "-onlynet", "-par", "-port", "-proxy", "-proxyrandomize", "-prune", "-rpcauth",
              "-seednode", "-upgrade12activationtime"}) {
            args.AddArg(name, "", ArgsManager::ALLOW_ANY, OptionsCategory::OPTIONS);
        }
        argv.insert(argv.begin(), "test");
        std::string parse_error;
        BOOST_REQUIRE_MESSAGE(args.ParseParameters(argv.size(), argv.data(), parse_error), parse_error);
        ok = knuth::MakeOptions(args, *CreateChainParams(network), DefaultStandardPolicy(network), "/folder", rpc,
                                result, error);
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
                             "--net.host_pool_capacity", "--db.prune_keep_blocks", "--rpc.password"}) {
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

BOOST_AUTO_TEST_CASE(knuth_options_rpc) {
    const knuth::RpcLogin login{8332, "user", "password"};
    const KnuthOptions options({"-rpcauth=x"}, CBaseChainParams::MAIN, &login);
    BOOST_REQUIRE(options.ok);
    BOOST_CHECK_EQUAL(options.count("--rpc.enabled=true"), 1);
    BOOST_CHECK_EQUAL(options.count("--rpc.bind=127.0.0.1"), 1);
    BOOST_CHECK_EQUAL(options.count("--rpc.port=8332"), 1);
    BOOST_CHECK_EQUAL(options.count("--rpc.user=user"), 1);
    BOOST_CHECK_EQUAL(options.count("--rpc.password=password"), 1);
    BOOST_CHECK_EQUAL(options.result.notes.size(), 1U);
    // Knuth would write a cookie of its own for an empty user name.
    const knuth::RpcLogin no_user{8332, "", "password"};
    BOOST_CHECK(!KnuthOptions({}, CBaseChainParams::MAIN, &no_user).ok);
    const knuth::RpcLogin no_password{8332, "user", ""};
    BOOST_CHECK(!KnuthOptions({}, CBaseChainParams::MAIN, &no_password).ok);
}

BOOST_AUTO_TEST_SUITE_END()
