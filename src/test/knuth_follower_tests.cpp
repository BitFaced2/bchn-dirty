// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <knuth/follower.h>

#include <chain.h>
#include <chainparams.h>
#include <primitives/block.h>
#include <sync.h>
#include <txmempool.h>
#include <validation.h>
#include <validationinterface.h>
#include <warnings.h>

#include <test/setup_common.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <vector>

using namespace std::chrono_literals;

namespace {

/** A node that has whatever chain and mempool the test gives it. */
struct FakeNode : knuth::ChainReader {
    std::vector<CBlock> chain{Params().GenesisBlock()};
    std::map<BlockHash, CBlock> stored;
    std::vector<CTransactionRef> pool;
    int blocks_read{0};
    bool answers{true};

    /** Put a block on top of the one at this height, in place of those above it. */
    const CBlock &Extend(int height, int64_t time, uint32_t nonce = 0) {
        chain.resize(height + 1);
        CMutableTransaction coinbase;
        coinbase.vin.resize(1);
        coinbase.vin[0].scriptSig = CScript() << std::vector<uint8_t>{uint8_t(height), uint8_t(height >> 8),
                                                                       uint8_t(nonce)};
        coinbase.vout.emplace_back(50 * COIN, CScript() << OP_TRUE);
        CBlock block;
        block.nVersion = 4;
        block.hashPrevBlock = chain.back().GetHash();
        block.nTime = time;
        block.nBits = chain.back().nBits;
        block.nNonce = nonce;
        block.vtx.push_back(MakeTransactionRef(coinbase));
        block.hashMerkleRoot = block.vtx[0]->GetHash();
        stored[block.GetHash()] = block;
        chain.push_back(block);
        return chain.back();
    }

    bool ReadHeaders(int first, int count, std::vector<CBlockHeader> &headers) override {
        for (int height = first; height < std::min<int>(first + count, chain.size()); ++height) {
            headers.push_back(chain[height].GetBlockHeader());
        }
        return answers;
    }
    bool ReadBlock(const BlockHash &hash, CBlock &block) override {
        ++blocks_read;
        const auto it = stored.find(hash);
        if (it == stored.end()) {
            return false;
        }
        block = it->second;
        return true;
    }
    bool ReadTransactions(std::optional<uint64_t> &last, std::vector<CTransactionRef> &transactions) override {
        transactions.assign(pool.begin() + last.value_or(0), pool.end());
        last = pool.size();
        return answers;
    }
    bool HasTransaction(const TxId &txid) override {
        return std::any_of(pool.begin(), pool.end(),
                           [&txid](const CTransactionRef &tx) { return tx->GetId() == txid; });
    }
};

/** What a wallet is told. */
struct Listener : CValidationInterface {
    std::vector<BlockHash> connected, disconnected;
    std::vector<int> heights;
    std::vector<TxId> added, removed;
    std::vector<BlockHash> flushed;

    Listener() { RegisterValidationInterface(this); }
    ~Listener() { UnregisterValidationInterface(this); }

    void BlockConnected(const std::shared_ptr<const CBlock> &block, const CBlockIndex *index,
                        const std::vector<CTransactionRef> &) override {
        BOOST_CHECK(block->GetHash() == index->GetBlockHash());
        connected.push_back(block->GetHash());
        heights.push_back(index->nHeight);
    }
    void BlockDisconnected(const std::shared_ptr<const CBlock> &block) override {
        disconnected.push_back(block->GetHash());
    }
    void TransactionAddedToMempool(const CTransactionRef &tx) override { added.push_back(tx->GetId()); }
    void TransactionRemovedFromMempool(const CTransactionRef &tx) override { removed.push_back(tx->GetId()); }
    void ChainStateFlushed(const CBlockLocator &locator) override { flushed.push_back(locator.vHave.at(0)); }
};

struct FollowerSetup : TestingSetup {
    FakeNode node;
    Listener listener;
    knuth::Follower follower{node};

    FollowerSetup() : TestingSetup(CBaseChainParams::REGTEST) {
        GetMainSignals().RegisterWithMempoolSignals(g_mempool);
        follower.InitChain(0);
    }
    ~FollowerSetup() override {
        SyncWithValidationInterfaceQueue();
        GetMainSignals().UnregisterWithMempoolSignals(g_mempool);
    }

    bool Follow() {
        const bool is_there = follower.FollowChain(1min);
        SyncWithValidationInterfaceQueue();
        return is_there;
    }
    static const CBlockIndex *At(int height) { return WITH_LOCK(cs_main, return ::ChainActive()[height]); }
    static const CBlockIndex *Tip() { return WITH_LOCK(cs_main, return ::ChainActive().Tip()); }
    bool IsAtTip() const {
        return Tip()->GetBlockHash() == node.chain.back().GetHash() && Tip()->nHeight == int(node.chain.size()) - 1;
    }
};

constexpr int64_t START = 1600000000;

} // namespace

BOOST_FIXTURE_TEST_SUITE(knuth_follower_tests, FollowerSetup)

BOOST_AUTO_TEST_CASE(headers_only_until_blocks_are_needed) {
    // More than one read of headers.
    for (int height = 0; height < 2500; ++height) {
        node.Extend(height, START + height);
    }
    BOOST_CHECK(Follow());
    BOOST_CHECK(IsAtTip());
    BOOST_CHECK_EQUAL(node.blocks_read, 0);
    BOOST_CHECK(listener.connected.empty());

    // The index is as good as one of the validation code: each block follows the one before.
    LOCK(cs_main);
    const CBlockIndex *index = ::ChainActive()[1234];
    BOOST_CHECK(index->GetBlockHash() == node.chain[1234].GetHash());
    BOOST_CHECK(index->pprev == ::ChainActive()[1233]);
    BOOST_CHECK(index->nChainWork > index->pprev->nChainWork);
    BOOST_CHECK(index->GetAncestor(7) == ::ChainActive()[7]);
    BOOST_CHECK_EQUAL(index->nChainTx, 1235U);
    BOOST_CHECK(LookupBlockIndex(node.chain[2500].GetHash()) == ::ChainActive().Tip());
}

BOOST_AUTO_TEST_CASE(blocks_since_the_first_key) {
    const int64_t first_key = START + TIMESTAMP_WINDOW;
    follower.NeedBlocks(first_key + 100);
    follower.NeedBlocks(first_key);
    follower.NeedBlocks(first_key + 200); // the earliest counts
    node.Extend(0, START - 2);
    node.Extend(1, START - 1);
    node.Extend(2, START);
    node.Extend(3, START - 5); // a clock behind: still after a block that is needed
    BOOST_CHECK(Follow());
    BOOST_CHECK(IsAtTip());
    BOOST_REQUIRE_EQUAL(listener.connected.size(), 2U);
    BOOST_CHECK(listener.connected[0] == node.chain[3].GetHash());
    BOOST_CHECK(listener.connected[1] == node.chain[4].GetHash());
    BOOST_CHECK_EQUAL(listener.heights[0], 3);
    BOOST_CHECK_EQUAL(node.blocks_read, 2);

    // Once each.
    BOOST_CHECK(Follow());
    BOOST_CHECK_EQUAL(listener.connected.size(), 2U);

    knuth::Follower::Flush();
    SyncWithValidationInterfaceQueue();
    BOOST_REQUIRE_EQUAL(listener.flushed.size(), 1U);
    BOOST_CHECK(listener.flushed[0] == node.chain[4].GetHash());
}

BOOST_AUTO_TEST_CASE(another_branch) {
    follower.NeedBlocks(0);
    for (int height = 0; height < 20; ++height) {
        node.Extend(height, START + height);
    }
    BOOST_REQUIRE(Follow());
    // Every depth, so every way to find where the chains part.
    for (int depth = 1; depth <= 20; ++depth) {
        const std::vector<CBlock> before = node.chain;
        listener.connected.clear();
        listener.disconnected.clear();
        for (int height = 20 - depth; height <= 20; ++height) {
            node.Extend(height, START + height, depth);
        }
        BOOST_CHECK(Follow());
        BOOST_CHECK(IsAtTip());
        BOOST_REQUIRE_EQUAL(listener.disconnected.size(), size_t(depth));
        BOOST_CHECK(listener.disconnected.front() == before.back().GetHash());
        BOOST_CHECK(listener.disconnected.back() == before[21 - depth].GetHash());
        BOOST_REQUIRE_EQUAL(listener.connected.size(), size_t(depth) + 1);
        BOOST_CHECK(listener.connected.front() == node.chain[21 - depth].GetHash());
        BOOST_CHECK(
            WITH_LOCK(cs_main, return !::ChainActive().Contains(LookupBlockIndex(before.back().GetHash()))));

        // Back to twenty blocks, so that each round starts the same. A shorter chain is followed as well.
        node.chain.resize(21);
        BOOST_CHECK(Follow());
        BOOST_CHECK(IsAtTip());
    }
}

BOOST_AUTO_TEST_CASE(blocks_that_cannot_be_read) {
    follower.NeedBlocks(0);
    node.Extend(0, START);
    const CBlock late = node.Extend(1, START + 1);
    node.Extend(2, START + 2);
    node.stored.erase(late.GetHash());
    // It waits at the block before.
    BOOST_CHECK(!Follow());
    BOOST_CHECK(!Follow());
    BOOST_CHECK_EQUAL(Tip()->nHeight, 1);
    node.stored[late.GetHash()] = late;
    BOOST_CHECK(Follow());
    BOOST_CHECK(IsAtTip());
    BOOST_CHECK_EQUAL(listener.connected.size(), 3U);

    // Another block than the one asked for is none.
    const CBlock lost = node.Extend(3, START + 3);
    node.Extend(4, START + 4);
    node.stored[lost.GetHash()] = late;
    BOOST_CHECK(GetWarnings("gui").find("A block could not be read") == std::string::npos);
    for (int i = 0; i < 19; ++i) {
        BOOST_CHECK(!Follow());
        BOOST_CHECK_EQUAL(Tip()->nHeight, 3);
    }
    // Then the chain goes on, and the user is told.
    BOOST_CHECK(Follow());
    BOOST_CHECK(IsAtTip());
    BOOST_REQUIRE_EQUAL(listener.connected.size(), 4U);
    BOOST_CHECK(listener.connected.back() == node.chain[5].GetHash());
    BOOST_CHECK(GetWarnings("gui").find("A block could not be read") != std::string::npos);
    SetMiscWarning("");
}

BOOST_AUTO_TEST_CASE(pruned_blocks) {
    follower.InitChain(3);
    for (int height = 0; height < 10; ++height) {
        node.Extend(height, START + height);
    }
    BOOST_CHECK(Follow());
    BOOST_CHECK(!At(7)->nStatus.hasData());
    BOOST_CHECK(At(8)->nStatus.hasData());
    BOOST_CHECK(At(10)->nStatus.hasData());
}

BOOST_AUTO_TEST_CASE(blocks_pruned_before_they_were_read) {
    follower.InitChain(3);
    follower.NeedBlocks(0);
    for (int height = 0; height < 10; ++height) {
        node.Extend(height, START + height);
    }
    // The node keeps the blocks from 8 on.
    for (int height = 1; height <= 8; ++height) {
        node.stored.erase(node.chain[height].GetHash());
    }
    // It goes past those that are gone at once, and waits for one that should be there.
    BOOST_CHECK(!Follow());
    BOOST_CHECK_EQUAL(Tip()->nHeight, 7);
    BOOST_CHECK(listener.connected.empty());
    BOOST_CHECK(GetWarnings("gui").find("A block could not be read") != std::string::npos);
    node.stored[node.chain[8].GetHash()] = node.chain[8];
    BOOST_CHECK(Follow());
    BOOST_CHECK(IsAtTip());
    BOOST_CHECK(listener.heights == std::vector<int>({8, 9, 10}));
    SetMiscWarning("");
}

BOOST_AUTO_TEST_CASE(a_node_without_an_answer) {
    node.Extend(0, START);
    node.answers = false;
    BOOST_CHECK(!Follow());
    BOOST_CHECK_EQUAL(Tip()->nHeight, 0);
    // The chain of another network is not followed.
    node.answers = true;
    node.chain[0].nNonce ^= 1;
    BOOST_CHECK(!Follow());
    node.chain[0].nNonce ^= 1;
    // Nor is a header that does not follow the one before.
    node.Extend(1, START + 1);
    node.chain[2].hashPrevBlock = node.chain[0].GetHash();
    BOOST_CHECK(!Follow());
    BOOST_CHECK_EQUAL(Tip()->nHeight, 1);
}

BOOST_AUTO_TEST_CASE(mempool) {
    const auto make_tx = [](uint32_t lock_time) {
        CMutableTransaction tx;
        tx.vin.resize(1);
        tx.nLockTime = lock_time;
        return MakeTransactionRef(tx);
    };
    const CTransactionRef first = make_tx(1), second = make_tx(2);
    node.pool = {first};
    follower.FollowMempool();
    follower.FollowMempool();
    node.pool.push_back(second);
    follower.FollowMempool();
    SyncWithValidationInterfaceQueue();
    BOOST_REQUIRE_EQUAL(listener.added.size(), 2U);
    BOOST_CHECK(listener.added[0] == first->GetId());
    BOOST_CHECK(listener.added[1] == second->GetId());

    node.pool = {second};
    follower.CheckMempool({first, second});
    SyncWithValidationInterfaceQueue();
    BOOST_REQUIRE_EQUAL(listener.removed.size(), 1U);
    BOOST_CHECK(listener.removed[0] == first->GetId());
}

BOOST_AUTO_TEST_SUITE_END()
