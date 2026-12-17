// Copyright (c) 2026 The Bitcoin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparams.h>
#include <chainparamsbase.h>
#include <policy/policy.h>

#include <test/setup_common.h>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(standard_policy_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(presets_have_spec_values) {
    const auto f = StandardPolicy::NonStandardFriendly();
    BOOST_CHECK_EQUAL(f.max_tx_size, 1000000U);
    BOOST_CHECK(f.permit_nonstd_scripts);
    BOOST_CHECK(f.permit_bare_multisig);
    BOOST_CHECK_EQUAL(f.max_datacarrier_bytes, 223U);
    BOOST_CHECK(f.dust_relay_fee == CFeeRate(1000 * SATOSHI));
    const auto b = StandardPolicy::BchnDefaults();
    BOOST_CHECK_EQUAL(b.max_tx_size, 100000U);
    BOOST_CHECK(!b.permit_nonstd_scripts);
    BOOST_CHECK(b.permit_bare_multisig);
    BOOST_CHECK_EQUAL(b.max_datacarrier_bytes, 223U);
    BOOST_CHECK(b.dust_relay_fee == CFeeRate(1000 * SATOSHI));
}

BOOST_AUTO_TEST_CASE(detect_preset) {
    BOOST_CHECK(DetectPreset(StandardPolicy::NonStandardFriendly()) == StandardPolicyPreset::NonStandardFriendly);
    BOOST_CHECK(DetectPreset(StandardPolicy::BchnDefaults()) == StandardPolicyPreset::BchnDefaults);
    auto p = StandardPolicy::NonStandardFriendly();
    p.max_tx_size = 999999;
    BOOST_CHECK(DetectPreset(p) == StandardPolicyPreset::Custom);
}

BOOST_AUTO_TEST_CASE(default_policy_per_network) {
    for (const auto &chain : {CBaseChainParams::MAIN, CBaseChainParams::TESTNET, CBaseChainParams::TESTNET4,
                              CBaseChainParams::SCALENET, CBaseChainParams::CHIPNET}) {
        BOOST_CHECK(DefaultStandardPolicy(*CreateChainParams(chain)) == StandardPolicy::NonStandardFriendly());
    }
    BOOST_CHECK(DefaultStandardPolicy(*CreateChainParams(CBaseChainParams::REGTEST)) ==
                StandardPolicy::BchnDefaults());
}

BOOST_AUTO_TEST_CASE(global_starts_as_bchn_defaults_and_round_trips) {
    BOOST_CHECK(GetStandardPolicy() == StandardPolicy::BchnDefaults());
    auto p = StandardPolicy::NonStandardFriendly();
    p.max_datacarrier_bytes = 80;
    SetStandardPolicy(p);
    BOOST_CHECK(GetStandardPolicy() == p);
    SetStandardPolicy(StandardPolicy::BchnDefaults());
}

BOOST_AUTO_TEST_SUITE_END()
