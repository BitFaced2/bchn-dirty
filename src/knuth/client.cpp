// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <knuth/client.h>

#include <chain.h>
#include <core_io.h>
#include <logging.h>
#include <primitives/block.h>
#include <rpc/protocol.h>
#include <rpc/server.h>
#include <script/script.h>
#include <streams.h>
#include <txmempool.h>
#include <util/strencodings.h>
#include <validation.h>
#include <version.h>

#include <algorithm>
#include <ios>
#include <utility>

namespace knuth {

namespace {

    using Bytes = std::vector<uint8_t>;

    constexpr size_t HEADER_SIZE = 80;
    constexpr uint32_t TRANSACTIONS_PER_READ = 1000;

    // What the library calls back only copies: an error must not run through the frames of the library.

    void AppendText(void *context, const char *text, size_t size) {
        static_cast<std::string *>(context)->append(text, size);
    }

    void AppendName(void *context, const char *text, size_t size) {
        static_cast<std::vector<std::string> *>(context)->emplace_back(text, size);
    }

    void AppendBytes(void *context, const uint8_t *data, size_t size) {
        auto &bytes = *static_cast<Bytes *>(context);
        bytes.insert(bytes.end(), data, data + size);
    }

    void AppendItem(void *context, const uint8_t *data, size_t size) {
        static_cast<std::vector<Bytes> *>(context)->emplace_back(data, data + size);
    }

    void AppendPeer(void *context, const knuth_bridge_peer *info) {
        Client::Peer peer{*info, info->address, info->user_agent};
        peer.info.address = nullptr;
        peer.info.user_agent = nullptr;
        static_cast<std::vector<Client::Peer> *>(context)->push_back(std::move(peer));
    }

    TxId ToTxId(const uint8_t *bytes) {
        uint256 hash;
        std::copy_n(bytes, hash.size(), hash.begin());
        return TxId(hash);
    }

    void AppendProof(void *context, const uint8_t transaction[32], const uint8_t *data, size_t size) {
        static_cast<std::vector<std::pair<TxId, Bytes>> *>(context)->emplace_back(ToTxId(transaction),
                                                                                  Bytes(data, data + size));
    }

    /** Read what nodes send to each other. */
    template <typename T>
    bool Decode(const Bytes &bytes, T &object) {
        try {
            VectorReader(SER_NETWORK, PROTOCOL_VERSION, bytes, 0) >> object;
            return true;
        } catch (const std::ios_base::failure &e) {
            LogPrintf("ERROR: Knuth gave data that cannot be read: %s\n", e.what());
            return false;
        }
    }

    std::string Trim(const std::string &text) {
        const size_t end = text.find_last_not_of(" \r\n");
        return end == std::string::npos ? "" : text.substr(0, end + 1);
    }

} // namespace

bool Client::Create(const std::vector<std::string> &options, std::string &error) {
    std::vector<const char *> argv;
    for (const std::string &option : options) {
        argv.push_back(option.c_str());
    }
    std::string reason;
    NodePtr node(m_library.create(argv.size(), argv.data(), &AppendText, &reason), m_library.destroy);
    if (!node) {
        error = Trim(reason);
        return false;
    }
    LOCK(m_mutex);
    m_node = std::move(node);
    return true;
}

bool Client::Start(std::string &error) {
    std::string reason;
    const auto node = GetNode();
    if (node && m_library.start(node.get(), &AppendText, &reason)) {
        return true;
    }
    error = Trim(reason);
    return false;
}

bool Client::Stop() {
    NodePtr node;
    {
        LOCK(m_mutex);
        node.swap(m_node);
    }
    if (node) {
        m_library.stop(node.get());
    }
    return node != nullptr;
}

bool Client::HasEnded() const {
    const auto node = GetNode();
    return node && m_library.wait_ended(node.get(), 0);
}

bool Client::GetStatus(knuth_bridge_status &status) const {
    const auto node = GetNode();
    return node && m_library.get_status(node.get(), &status);
}

bool Client::GetPeers(std::vector<Peer> &peers) const {
    const auto node = GetNode();
    return node && m_library.get_peers(node.get(), &AppendPeer, &peers);
}

bool Client::Disconnect(uint64_t peer) const {
    const auto node = GetNode();
    return node && m_library.disconnect(node.get(), peer);
}

UniValue Client::Call(const std::string &method, UniValue &&params) const {
    UniValue::Object request;
    request.reserve(4);
    request.emplace_back("jsonrpc", "1.0");
    request.emplace_back("id", 0);
    request.emplace_back("method", method);
    request.emplace_back("params", params.isNull() ? UniValue(UniValue::Array()) : std::move(params));
    const std::string text = UniValue::stringify(request);

    const auto node = GetNode();
    std::string answer;
    if (!node || !m_library.rpc(node.get(), text.data(), text.size(), &AppendText, &answer)) {
        throw JSONRPCError(RPC_CLIENT_NOT_CONNECTED, "Knuth is not running");
    }
    UniValue response;
    if (!response.read(answer) || !response.isObject()) {
        throw JSONRPCError(RPC_INTERNAL_ERROR, "Knuth sent an answer that is not JSON-RPC");
    }
    if (const UniValue &error = response["error"]; error.isObject()) {
        throw JSONRPCError(RPCErrorCode(error["code"].get_int()), error["message"].get_str());
    }
    UniValue *result = response.locate("result");
    return result ? std::move(*result) : UniValue();
}

std::vector<std::string> Client::GetMethods() const {
    std::vector<std::string> names;
    if (const auto node = GetNode()) {
        m_library.rpc_methods(node.get(), &AppendName, &names);
    }
    return names;
}

std::optional<Coin> Client::FindCoin(const COutPoint &outpoint, bool with_mempool) const {
    UniValue::Array params;
    params.emplace_back(outpoint.GetTxId().ToString());
    params.emplace_back(outpoint.GetN());
    params.emplace_back(with_mempool);
    const UniValue output = Call("gettxout", std::move(params));
    if (!output.isObject()) {
        return std::nullopt;
    }
    const Bytes script = ParseHex(output["scriptPubKey"]["hex"].get_str());
    token::OutputDataPtr token;
    if (const UniValue &data = output["tokenData"]; data.isObject()) {
        token = DecodeTokenDataUV(data);
    }
    const int confirmations = output["confirmations"].get_int();
    const int tip = WITH_LOCK(cs_main, return ::ChainActive().Height());
    return Coin(CTxOut(AmountFromValue(output["value"]), CScript(script.begin(), script.end()), token),
                confirmations ? std::max(tip + 1 - confirmations, 0) : MEMPOOL_HEIGHT,
                output["coinbase"].get_bool());
}

bool Client::Announce(const TxId &txid) const {
    const auto node = GetNode();
    return node && m_library.announce_transaction(node.get(), txid.begin());
}

bool Client::GetDoubleSpendProofs(std::map<TxId, DoubleSpendProof> &proofs) const {
    const auto node = GetNode();
    std::vector<std::pair<TxId, Bytes>> items;
    if (!node || !m_library.get_double_spend_proofs(node.get(), &AppendProof, &items)) {
        return false;
    }
    for (const auto &[txid, bytes] : items) {
        DoubleSpendProof proof;
        if (Decode(bytes, proof)) {
            proofs.emplace(txid, std::move(proof));
        }
    }
    return true;
}

bool Client::ReadHeaders(int first, int count, std::vector<CBlockHeader> &headers) {
    const auto node = GetNode();
    Bytes bytes;
    if (!node || !m_library.get_headers(node.get(), first, count, &AppendBytes, &bytes) ||
        bytes.size() % HEADER_SIZE != 0) {
        return false;
    }
    headers.resize(bytes.size() / HEADER_SIZE);
    VectorReader reader(SER_NETWORK, PROTOCOL_VERSION, bytes, 0);
    for (CBlockHeader &header : headers) {
        reader >> header;
    }
    return true;
}

bool Client::ReadBlock(const BlockHash &hash, CBlock &block) {
    const auto node = GetNode();
    Bytes bytes;
    return node && m_library.get_block(node.get(), hash.begin(), &AppendBytes, &bytes) && Decode(bytes, block);
}

bool Client::ReadTransactions(std::optional<uint64_t> &last, std::vector<CTransactionRef> &transactions) {
    const auto node = GetNode();
    if (!node) {
        return false;
    }
    while (true) {
        std::vector<Bytes> items;
        uint64_t next = 0;
        if (!m_library.get_transactions(node.get(), last.value_or(KNUTH_BRIDGE_ALL_TRANSACTIONS),
                                        TRANSACTIONS_PER_READ, &AppendItem, &items, &next)) {
            return false;
        }
        for (const Bytes &bytes : items) {
            CTransactionRef tx;
            if (Decode(bytes, tx)) {
                transactions.push_back(std::move(tx));
            }
        }
        const bool is_all = !last || items.size() < TRANSACTIONS_PER_READ;
        last = next;
        if (is_all) {
            return true;
        }
    }
}

bool Client::HasTransaction(const TxId &txid) {
    const auto node = GetNode();
    return node && m_library.has_transaction(node.get(), txid.begin());
}

} // namespace knuth
