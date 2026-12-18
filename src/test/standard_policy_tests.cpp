// Copyright (c) 2026 The Bitcoin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparams.h>
#include <chainparamsbase.h>
#include <coins.h>
#include <policy/policy.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <script/standard.h>
#include <streams.h>
#include <version.h>

#include <test/setup_common.h>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(standard_policy_tests, BasicTestingSetup)

namespace {

const uint32_t TEST_FLAGS = STANDARD_SCRIPT_VERIFY_FLAGS | SCRIPT_ENABLE_TOKENS | SCRIPT_ENABLE_MAY2026;

CScript P2shScript() {
    return CScript() << OP_HASH160 << std::vector<uint8_t>(20, 0x42) << OP_EQUAL;
}

CTxOut P2shOutput(Amount value = 1000 * SATOSHI) {
    return CTxOut(value, P2shScript());
}

/** Spends one input with an empty scriptSig; carries no outputs yet. */
CMutableTransaction BaseTx() {
    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.vin.resize(1);
    tx.vin[0].prevout = COutPoint(TxId(uint256S("01")), 0);
    return tx;
}

/** An OP_RETURN output whose whole script is exactly scriptBytes long (2 <= scriptBytes <= 223). */
CTxOut OpReturnOfScriptSize(size_t scriptBytes) {
    // OP_RETURN + push opcode (+ PUSHDATA1 length byte for pushes over 75) + data.
    const size_t overhead = scriptBytes - 1 > 76 ? 3 : 2;
    CScript script = CScript() << OP_RETURN << std::vector<uint8_t>(scriptBytes - overhead, 0x00);
    BOOST_REQUIRE_EQUAL(script.size(), scriptBytes);
    return CTxOut(Amount::zero(), script);
}

/**
 * Final serialized size is exactly `size`: P2SH outputs of 1,000 sat, then one final OP_RETURN of 0 to 220 data bytes
 * (a 223 byte script at most, so it also fits the datacarrier limit).
 */
CMutableTransaction MakeTxOfSize(uint32_t size) {
    CMutableTransaction tx = BaseTx();
    const CTxOut p2sh = P2shOutput();
    const int64_t p2shSize = GetSerializeSize(p2sh);
    // The final OP_RETURN output ends up as a script of 2 to 223 bytes; start with the 2 byte empty push and fill the
    // rest with P2SH outputs. The output-count CompactSize grows at 253 and 65536 outputs, so measure again afterwards.
    constexpr int64_t maxExtra = 223 - 2;
    tx.vout.push_back(CTxOut(Amount::zero(), CScript() << OP_RETURN << std::vector<uint8_t>()));
    const int64_t remaining = int64_t(size) - int64_t(GetSerializeSize(tx, PROTOCOL_VERSION));
    BOOST_REQUIRE(remaining >= 0);
    if (remaining > maxExtra) {
        tx.vout.insert(tx.vout.end() - 1, (remaining - maxExtra + p2shSize - 1) / p2shSize, p2sh);
    }
    while (int64_t(size) - int64_t(GetSerializeSize(tx, PROTOCOL_VERSION)) > maxExtra) {
        tx.vout.insert(tx.vout.end() - 1, p2sh);
    }
    while (int64_t(size) - int64_t(GetSerializeSize(tx, PROTOCOL_VERSION)) < 0) {
        tx.vout.erase(tx.vout.end() - 2);
    }
    if (int64_t(size) - int64_t(GetSerializeSize(tx, PROTOCOL_VERSION)) == 76) {
        // A push of 75 data bytes adds 75 and a push of 76 adds 77, so 76 cannot be reached; move one output over.
        tx.vout.insert(tx.vout.end() - 1, p2sh);
    }
    const uint32_t extra = size - uint32_t(GetSerializeSize(tx, PROTOCOL_VERSION));
    // `extra` more bytes: data bytes, plus the PUSHDATA1 length byte once the push exceeds 75 bytes.
    const uint32_t data = extra > 75 ? extra - 1 : extra;
    tx.vout.back().scriptPubKey = CScript() << OP_RETURN << std::vector<uint8_t>(data, 0x00);
    BOOST_REQUIRE_EQUAL(GetSerializeSize(tx, PROTOCOL_VERSION), size);
    return tx;
}

bool Check(const CMutableTransaction &mtx, const StandardPolicy &policy, std::string &reason,
           uint32_t flags = TEST_FLAGS) {
    return IsStandardTx(CTransaction(mtx), reason, flags, policy);
}

} // namespace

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
        BOOST_CHECK(DefaultStandardPolicy(CreateChainParams(chain)->NetworkIDString()) ==
                    StandardPolicy::NonStandardFriendly());
    }
    BOOST_CHECK(DefaultStandardPolicy(CreateChainParams(CBaseChainParams::REGTEST)->NetworkIDString()) ==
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

BOOST_AUTO_TEST_CASE(size_boundaries) {
    std::string reason;
    const auto f = StandardPolicy::NonStandardFriendly();
    const auto b = StandardPolicy::BchnDefaults();
    BOOST_CHECK(Check(MakeTxOfSize(1000000), f, reason));
    BOOST_CHECK(!Check(MakeTxOfSize(1000001), f, reason));
    BOOST_CHECK_EQUAL(reason, "tx-size");
    BOOST_CHECK(Check(MakeTxOfSize(100000), b, reason));
    BOOST_CHECK(!Check(MakeTxOfSize(100001), b, reason));
    BOOST_CHECK_EQUAL(reason, "tx-size");
    // The friendly policy accepts what the BCHN defaults refuse.
    BOOST_CHECK(Check(MakeTxOfSize(100001), f, reason));

    // A size that is neither preset value applies as set, whatever the other fields say.
    for (const bool permit_nonstd : {false, true}) {
        auto p = StandardPolicy::BchnDefaults();
        p.max_tx_size = 300000;
        p.permit_nonstd_scripts = permit_nonstd;
        BOOST_CHECK(Check(MakeTxOfSize(300000), p, reason));
        BOOST_CHECK(!Check(MakeTxOfSize(300001), p, reason));
        BOOST_CHECK_EQUAL(reason, "tx-size");
    }
}

BOOST_AUTO_TEST_CASE(nonstandard_output_script) {
    // From Upgrade 12 on, any script of up to 201 bytes is standard pay-to-script, so a bare OP_0 output is only
    // non-standard before it. A script over 201 bytes is non-standard after it.
    const uint32_t preUpgrade12 = TEST_FLAGS & ~SCRIPT_ENABLE_MAY2026;
    std::string reason;
    CMutableTransaction tx = BaseTx();
    tx.vout.push_back(CTxOut(1000 * SATOSHI, CScript() << OP_0));
    BOOST_CHECK(Check(tx, StandardPolicy::NonStandardFriendly(), reason, preUpgrade12));
    BOOST_CHECK(!Check(tx, StandardPolicy::BchnDefaults(), reason, preUpgrade12));
    BOOST_CHECK_EQUAL(reason, "scriptpubkey");

    CMutableTransaction big = BaseTx();
    big.vout.push_back(CTxOut(2000 * SATOSHI, CScript() << std::vector<uint8_t>(200, 0x01) << OP_DROP << OP_1));
    BOOST_REQUIRE_EQUAL(big.vout[0].scriptPubKey.size(), 204U);
    BOOST_CHECK(Check(big, StandardPolicy::NonStandardFriendly(), reason));
    BOOST_CHECK(!Check(big, StandardPolicy::BchnDefaults(), reason));
    BOOST_CHECK_EQUAL(reason, "scriptpubkey");
}

BOOST_AUTO_TEST_CASE(bare_multisig_over_three) {
    std::string reason;
    CMutableTransaction tx = BaseTx();
    std::vector<uint8_t> key(33, 0x02);
    CScript multisig = CScript() << OP_1;
    for (int i = 0; i < 4; i++) {
        multisig << key;
    }
    multisig << OP_4 << OP_CHECKMULTISIG;
    tx.vout.push_back(CTxOut(10000 * SATOSHI, multisig));

    auto f = StandardPolicy::NonStandardFriendly();
    BOOST_CHECK(Check(tx, f, reason));
    f.permit_bare_multisig = false;
    BOOST_CHECK(!Check(tx, f, reason));
    BOOST_CHECK_EQUAL(reason, "bare-multisig");
    // BCHN defaults still refuse a 1-of-4 as a non-standard script.
    BOOST_CHECK(!Check(tx, StandardPolicy::BchnDefaults(), reason));
    BOOST_CHECK_EQUAL(reason, "scriptpubkey");
}

BOOST_AUTO_TEST_CASE(consensus_rules_still_checked_under_friendly) {
    const auto f = StandardPolicy::NonStandardFriendly();
    std::string reason;

    CMutableTransaction tx = BaseTx();
    tx.vout.push_back(P2shOutput());
    BOOST_REQUIRE(Check(tx, f, reason));

    CMutableTransaction v3 = tx;
    v3.nVersion = 3;
    BOOST_CHECK(!Check(v3, f, reason));
    BOOST_CHECK_EQUAL(reason, "version");

    CMutableTransaction notPush = tx;
    notPush.vin[0].scriptSig = CScript() << OP_HASH160;
    BOOST_CHECK(!Check(notPush, f, reason));
    BOOST_CHECK_EQUAL(reason, "scriptsig-not-pushonly");

    // 10,000 bytes is the limit after Upgrade 12: 10,000 passes, 10,001 is refused.
    CMutableTransaction bigSig = tx;
    bigSig.vin[0].scriptSig = CScript() << std::vector<uint8_t>(9996, 0x01); // 3-byte push header + data
    BOOST_REQUIRE_EQUAL(bigSig.vin[0].scriptSig.size(), 9999U);
    BOOST_CHECK(Check(bigSig, f, reason));
    bigSig.vin[0].scriptSig = CScript() << std::vector<uint8_t>(9997, 0x01);
    BOOST_REQUIRE_EQUAL(bigSig.vin[0].scriptSig.size(), 10000U);
    BOOST_CHECK(Check(bigSig, f, reason));
    bigSig.vin[0].scriptSig = CScript() << std::vector<uint8_t>(9998, 0x01);
    BOOST_REQUIRE_EQUAL(bigSig.vin[0].scriptSig.size(), 10001U);
    BOOST_CHECK(!Check(bigSig, f, reason));
    BOOST_CHECK_EQUAL(reason, "scriptsig-size");

    // A token output before activation is still refused.
    CMutableTransaction token = tx;
    token.vout[0].tokenDataPtr.emplace(token::Id(uint256S("02")), token::SafeAmount::fromIntUnchecked(1));
    BOOST_CHECK(Check(token, f, reason));
    BOOST_CHECK(!Check(token, f, reason, TEST_FLAGS & ~SCRIPT_ENABLE_TOKENS));
    BOOST_CHECK_EQUAL(reason, "txn-tokens-before-activation");
}

BOOST_AUTO_TEST_CASE(op_return_boundary) {
    for (const auto &policy : {StandardPolicy::NonStandardFriendly(), StandardPolicy::BchnDefaults()}) {
        std::string reason;
        CMutableTransaction ok = BaseTx();
        ok.vout.push_back(OpReturnOfScriptSize(223));
        BOOST_CHECK(Check(ok, policy, reason));

        CMutableTransaction over = BaseTx();
        over.vout.push_back(OpReturnOfScriptSize(224));
        BOOST_CHECK(!Check(over, policy, reason));
        BOOST_CHECK_EQUAL(reason, "oversize-op-return");
    }
}

BOOST_AUTO_TEST_CASE(dust_boundary) {
    for (const auto &policy : {StandardPolicy::NonStandardFriendly(), StandardPolicy::BchnDefaults()}) {
        std::string reason;
        CMutableTransaction ok = BaseTx();
        ok.vout.push_back(P2shOutput(540 * SATOSHI));
        BOOST_CHECK(Check(ok, policy, reason));

        CMutableTransaction dust = BaseTx();
        dust.vout.push_back(P2shOutput(539 * SATOSHI));
        BOOST_CHECK(!Check(dust, policy, reason));
        BOOST_CHECK_EQUAL(reason, "dust");
    }
}

BOOST_AUTO_TEST_CASE(inputs_nonstandard_prevout) {
    CCoinsView dummy;
    CCoinsViewCache view(&dummy);
    CMutableTransaction prev;
    prev.nVersion = 2;
    prev.vin.resize(1);
    prev.vin[0].prevout = COutPoint(TxId(uint256S("03")), 0);
    prev.vout.push_back(CTxOut(1000 * SATOSHI, CScript() << OP_0));
    prev.vout.push_back(CTxOut(1000 * SATOSHI, CScript() << std::vector<uint8_t>(200, 0x01) << OP_DROP << OP_1));
    AddCoins(view, CTransaction(prev), 1);

    CMutableTransaction spend = BaseTx();
    spend.vin[0].prevout = COutPoint(CTransaction(prev).GetId(), 0);
    spend.vout.push_back(P2shOutput());
    // OP_0 is only non-standard before Upgrade 12 (afterwards it is standard pay-to-script).
    const uint32_t preUpgrade12 = TEST_FLAGS & ~SCRIPT_ENABLE_MAY2026;
    BOOST_CHECK(AreInputsStandard(CTransaction(spend), view, preUpgrade12, StandardPolicy::NonStandardFriendly()));
    BOOST_CHECK(!AreInputsStandard(CTransaction(spend), view, preUpgrade12, StandardPolicy::BchnDefaults()));

    // A 204 byte script is non-standard under the real flags as well.
    spend.vin[0].prevout = COutPoint(CTransaction(prev).GetId(), 1);
    BOOST_CHECK(AreInputsStandard(CTransaction(spend), view, TEST_FLAGS, StandardPolicy::NonStandardFriendly()));
    BOOST_CHECK(!AreInputsStandard(CTransaction(spend), view, TEST_FLAGS, StandardPolicy::BchnDefaults()));
}

BOOST_AUTO_TEST_CASE(inputs_token_before_activation_kept) {
    CCoinsView dummy;
    CCoinsViewCache view(&dummy);
    CMutableTransaction prev;
    prev.nVersion = 2;
    prev.vin.resize(1);
    prev.vin[0].prevout = COutPoint(TxId(uint256S("04")), 0);
    prev.vout.push_back(P2shOutput());
    prev.vout[0].tokenDataPtr.emplace(token::Id(uint256S("05")), token::SafeAmount::fromIntUnchecked(1));
    AddCoins(view, CTransaction(prev), 1);

    CMutableTransaction spend = BaseTx();
    spend.vin[0].prevout = COutPoint(CTransaction(prev).GetId(), 0);
    spend.vout.push_back(P2shOutput());
    const auto f = StandardPolicy::NonStandardFriendly();
    BOOST_CHECK(AreInputsStandard(CTransaction(spend), view, TEST_FLAGS, f));
    BOOST_CHECK(!AreInputsStandard(CTransaction(spend), view, TEST_FLAGS & ~SCRIPT_ENABLE_TOKENS, f));
}

BOOST_AUTO_TEST_SUITE_END()
