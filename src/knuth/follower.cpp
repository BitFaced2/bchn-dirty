// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <knuth/follower.h>

#include <chain.h>
#include <chainparams.h>
#include <logging.h>
#include <pow.h>
#include <primitives/block.h>
#include <sync.h>
#include <txmempool.h>
#include <ui_interface.h>
#include <util/system.h>
#include <util/time.h>
#include <validation.h>
#include <validationinterface.h>
#include <warnings.h>

#include <algorithm>
#include <memory>

namespace knuth {

namespace {

    constexpr int HEADERS_PER_READ = 2000;
    /** Blocks that wait for the listeners before the next one is read. */
    constexpr size_t MAX_CALLBACKS = 10;
    /** How many times a block is asked for, once per call, before the chain goes on without it. */
    constexpr int MAX_FAILED_READS = 20;

    /** As AddToBlockIndex() of the validation code. The node has checked the header and its block. */
    CBlockIndex &AddToIndex(const CBlockHeader &header) EXCLUSIVE_LOCKS_REQUIRED(cs_main) {
        const auto &[it, inserted] = mapBlockIndex.try_emplace(header.GetHash(), header);
        CBlockIndex &index = it->second;
        if (!inserted) {
            return index;
        }
        index.phashBlock = &it->first;
        index.nTimeMax = index.nTime;
        index.nChainWork = GetBlockProof(index);
        if (const auto previous = mapBlockIndex.find(header.hashPrevBlock); previous != mapBlockIndex.end()) {
            index.pprev = &previous->second;
            index.nHeight = index.pprev->nHeight + 1;
            index.BuildSkip();
            index.nTimeMax = std::max(index.pprev->nTimeMax, index.nTimeMax);
            index.nChainWork += index.pprev->nChainWork;
        }
        index.nTimeReceived = GetTime();
        index.RaiseValidity(BlockValidity::SCRIPTS);
        index.nStatus = index.nStatus.withData();
        // How many transactions it has is not known. One for each block, so that a rescan can tell how far it is.
        index.nTx = 1;
        index.nChainTx = index.nHeight + 1;
        return index;
    }

} // namespace

void Follower::InitChain(int keep_blocks) {
    m_keep_blocks = keep_blocks;
    LOCK(cs_main);
    if (!::ChainActive().Tip()) {
        ::ChainActive().SetTip(&AddToIndex(Params().GenesisBlock()));
    }
}

void Follower::NeedBlocks(int64_t since) {
    int64_t needed = m_needed_since;
    while (since < needed && !m_needed_since.compare_exchange_weak(needed, since)) {
    }
}

bool Follower::IsNeeded(const CBlockIndex &index) const {
    // The latest time so far: the time of a block can be before that of the one it follows.
    return index.nTimeMax >= m_needed_since - TIMESTAMP_WINDOW;
}

/** The height up to which both chains are the same, or nothing when the node did not answer. */
std::optional<int> Follower::FindFork() {
    // Whether the block of the node at this height is the one here.
    const auto is_same = [](const CBlockHeader &header, int height) {
        LOCK(cs_main);
        return ::ChainActive()[height]->GetBlockHash() == header.GetHash();
    };
    const int tip = WITH_LOCK(cs_main, return ::ChainActive().Height());
    std::vector<CBlockHeader> headers;
    int height = tip;
    int step = 1;
    while (true) {
        headers.clear();
        if (!m_reader.ReadHeaders(height, step, headers)) {
            return std::nullopt;
        }
        if (!headers.empty() && is_same(headers.front(), height)) {
            break;
        }
        if (height == 0) {
            if (!headers.empty()) {
                LogPrintf("ERROR: The node follows the chain of another network\n");
            }
            return std::nullopt;
        }
        step = std::min(2 * step, height);
        height -= step;
    }
    // The chains part somewhere in the last step.
    for (size_t i = 1; i < headers.size() && height < tip && is_same(headers[i], height + 1); ++i) {
        ++height;
    }
    return height;
}

void Follower::DisconnectTo(int height) {
    while (true) {
        CBlockIndex *index = WITH_LOCK(cs_main, return ::ChainActive().Tip());
        if (index->nHeight <= height) {
            return;
        }
        LogPrintf("Disconnecting block %s at height %d\n", index->GetBlockHash().ToString(), index->nHeight);
        std::shared_ptr<CBlock> block;
        if (IsNeeded(*index)) {
            block = std::make_shared<CBlock>();
            if (!m_reader.ReadBlock(index->GetBlockHash(), *block) || block->GetHash() != index->GetBlockHash()) {
                // The wallets see for themselves that it is not on the chain any more.
                LogPrintf("The transactions of block %s could not be read\n", index->GetBlockHash().ToString());
                block.reset();
            }
        }
        LOCK(cs_main);
        ::ChainActive().SetTip(index->pprev);
        if (block) {
            GetMainSignals().BlockDisconnected(block);
        }
    }
}

/** Put the block on top of the chain. Returns false when it does not follow, or cannot be read now. */
bool Follower::Connect(const CBlockHeader &header, int height, int node_height) {
    static const auto no_conflicts = std::make_shared<const std::vector<CTransactionRef>>();
    // A node that prunes does not get an old block back.
    const int max_failed_reads = m_keep_blocks && height <= node_height - m_keep_blocks ? 1 : MAX_FAILED_READS;
    const BlockHash hash = header.GetHash();
    std::shared_ptr<CBlock> block;
    while (true) {
        {
            LOCK(cs_main);
            if (::ChainActive().Tip()->GetBlockHash() != header.hashPrevBlock) {
                return false;
            }
            CBlockIndex &index = AddToIndex(header);
            // Asked again with the lock held: a wallet may have come while the block was read.
            if (block || !IsNeeded(index) || m_failed_reads >= max_failed_reads) {
                ::ChainActive().SetTip(&index);
                if (m_keep_blocks && index.nHeight >= m_keep_blocks) {
                    CBlockIndex &pruned = *::ChainActive()[index.nHeight - m_keep_blocks];
                    pruned.nStatus = pruned.nStatus.withData(false);
                }
                if (block) {
                    GetMainSignals().BlockConnected(block, &index, no_conflicts);
                }
                m_failed_reads = 0;
                return true;
            }
        }
        block = std::make_shared<CBlock>();
        if (!m_reader.ReadBlock(hash, *block) || block->GetHash() != hash) {
            block.reset();
            if (++m_failed_reads < max_failed_reads) {
                return false;
            }
            LogPrintf("ERROR: Block %s could not be read. The wallets do not know its transactions.\n",
                      hash.ToString());
            SetMiscWarning(_("Warning: A block could not be read, so transactions may be missing in the wallets. "
                             "Rescan them."));
            uiInterface.NotifyAlertChanged();
        }
    }
}

bool Follower::FollowChain(std::chrono::milliseconds budget) {
    const auto end = std::chrono::steady_clock::now() + budget;
    const std::optional<int> fork = FindFork();
    if (!fork) {
        return false;
    }
    DisconnectTo(*fork);
    int height = *fork;
    while (true) {
        std::vector<CBlockHeader> headers;
        if (!m_reader.ReadHeaders(height + 1, HEADERS_PER_READ, headers)) {
            return false;
        }
        if (headers.empty()) {
            return true;
        }
        const int node_height = height + int(headers.size());
        for (const CBlockHeader &header : headers) {
            if (!Connect(header, height + 1, node_height)) {
                return false;
            }
            ++height;
            if (GetMainSignals().CallbacksPending() > MAX_CALLBACKS) {
                SyncWithValidationInterfaceQueue();
            }
            if (std::chrono::steady_clock::now() >= end) {
                return false;
            }
        }
    }
}

void Follower::FollowMempool() {
    std::vector<CTransactionRef> transactions;
    if (!m_reader.ReadTransactions(m_last_transaction, transactions)) {
        return;
    }
    for (const CTransactionRef &tx : transactions) {
        GetMainSignals().TransactionAddedToMempool(tx);
    }
}

void Follower::CheckMempool(const std::vector<CTransactionRef> &transactions) {
    for (const CTransactionRef &tx : transactions) {
        if (!m_reader.HasTransaction(tx->GetId())) {
            // The way the listeners hear it from the mempool of this program.
            g_mempool.NotifyEntryRemoved(tx, MemPoolRemovalReason::EXPIRY);
        }
    }
}

void Follower::Flush() {
    LOCK(cs_main);
    GetMainSignals().ChainStateFlushed(::ChainActive().GetLocator());
}

} // namespace knuth
