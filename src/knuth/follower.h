// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#pragma once

#include <primitives/transaction.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

class CBlock;
class CBlockHeader;
class CBlockIndex;
struct BlockHash;

namespace knuth {

/** What the follower reads from a node. Every call returns false when the node has no answer. */
class ChainReader {
public:
    virtual ~ChainReader() {}
    /** The headers of the connected blocks from height first on, at most count of them. */
    virtual bool ReadHeaders(int first, int count, std::vector<CBlockHeader> &headers) = 0;
    virtual bool ReadBlock(const BlockHash &hash, CBlock &block) = 0;
    /**
     * The transactions the mempool accepted since the last call, or all of them when last is not set yet. Sets last to
     * where the next call goes on.
     */
    virtual bool ReadTransactions(std::optional<uint64_t> &last, std::vector<CTransactionRef> &transactions) = 0;
    virtual bool HasTransaction(const TxId &txid) = 0;
};

/**
 * Keeps the block index of this program, its active chain and the listeners of its validation interface (the wallets)
 * up to date with a node that validates on its own.
 *
 * The block index holds every header. The blocks themselves stay with the node: they are read only from the time on
 * that a listener asked for, and handed over without being kept.
 *
 * One thread at a time follows. NeedBlocks() may come from any thread.
 */
class Follower {
public:
    explicit Follower(ChainReader &reader) : m_reader(reader) {}

    /**
     * Put the genesis block of this network on the empty chain, before the first use.
     *
     * @param[in] keep_blocks  how many of the last blocks the node keeps, or 0 when it keeps them all
     */
    void InitChain(int keep_blocks);

    /**
     * Listeners get every block from this time on. Call it with cs_main held before a listener is registered, so that
     * no block falls between those the listener has read by itself and those it is told about.
     */
    void NeedBlocks(int64_t since);

    /**
     * Go on towards the last connected block of the node, for about this long. Returns whether the chain of this
     * program got there.
     */
    bool FollowChain(std::chrono::milliseconds budget);

    /** Tell the listeners about the transactions that are new in the mempool. */
    void FollowMempool();

    /** Tell the listeners which of these transactions the mempool does not have any more. */
    void CheckMempool(const std::vector<CTransactionRef> &transactions);

    /** Have the listeners note how far they have read. */
    static void Flush();

private:
    std::optional<int> FindFork();
    void DisconnectTo(int height);
    bool Connect(const CBlockHeader &header, int height, int node_height);
    bool IsNeeded(const CBlockIndex &index) const;

    ChainReader &m_reader;
    int m_keep_blocks{0};
    std::atomic<int64_t> m_needed_since{std::numeric_limits<int64_t>::max()};
    std::optional<uint64_t> m_last_transaction;
    int m_failed_reads{0};
};

} // namespace knuth
