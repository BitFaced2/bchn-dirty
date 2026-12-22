// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#pragma once

#include <coins.h>
#include <dsproof/dsproof.h>
#include <knuth/follower.h>
#include <knuth/library.h>
#include <primitives/transaction.h>
#include <sync.h>

#include <univalue.h>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace knuth {

/**
 * A Knuth node in this process, with the types of this program. Every call may come from any thread. Before the start
 * and after the stop they find no node: they return false, or throw as Call() does.
 */
class Client final : public ChainReader {
public:
    struct Peer {
        /** Its texts are in the two members below. */
        knuth_bridge_peer info;
        std::string address;
        std::string user_agent;
    };

    explicit Client(const Library &library) : m_library(library) {}

    /** Make a node from options of Knuth. Returns false and the reason when it refuses them. */
    bool Create(const std::vector<std::string> &options, std::string &error);
    /** Start it. Returns false and the reason when it does not run. */
    bool Start(std::string &error);
    /** Stop it. Calls in progress return early. Returns whether there was one. */
    bool Stop();
    /** Whether it ended by itself. */
    bool HasEnded() const;

    std::string GetVersion() const { return m_library.version(); }
    std::string GetPath() const { return m_library.path; }
    bool GetStatus(knuth_bridge_status &status) const;
    bool GetPeers(std::vector<Peer> &peers) const;
    bool Disconnect(uint64_t peer) const;

    /** Ask one of the JSON-RPC methods of Knuth. Throws JSONRPCError, as the methods of this program do. */
    UniValue Call(const std::string &method, UniValue &&params) const;
    std::vector<std::string> GetMethods() const;

    /** An output that is not spent, in the chain or, if asked, in the mempool. Throws JSONRPCError. */
    std::optional<Coin> FindCoin(const COutPoint &outpoint, bool with_mempool) const;
    /** Tell every peer again about a transaction of the mempool. */
    bool Announce(const TxId &txid) const;
    /** The transactions of the mempool that are double spent, with the proof. */
    bool GetDoubleSpendProofs(std::map<TxId, DoubleSpendProof> &proofs) const;

    bool ReadHeaders(int first, int count, std::vector<CBlockHeader> &headers) override;
    bool ReadBlock(const BlockHash &hash, CBlock &block) override;
    bool ReadTransactions(std::optional<uint64_t> &last, std::vector<CTransactionRef> &transactions) override;
    bool HasTransaction(const TxId &txid) override;

private:
    using NodePtr = std::shared_ptr<knuth_bridge>;

    NodePtr GetNode() const {
        LOCK(m_mutex);
        return m_node;
    }

    const Library &m_library;
    mutable Mutex m_mutex;
    NodePtr m_node GUARDED_BY(m_mutex);
};

} // namespace knuth
