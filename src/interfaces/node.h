// Copyright (c) 2018 The Bitcoin Core developers
// Copyright (c) 2021-2022 The Bitcoin developers
// Copyright (c) 2022 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#pragma once

#include <dsproof/dspid.h>
#include <primitives/txid.h>

#include <addrdb.h>     // For BanTables
#include <amount.h>     // For Amount
#include <fs.h>         // For fs::path
#include <net.h>        // For CConnman::NumConnections
#include <netaddress.h> // For Network

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

class BanMan;
class CCoinControl;
class CFeeRate;
struct CNodeStateStats;
struct CNodeStats;
class Coin;
class Config;
class HTTPRPCRequestProcessor;
class proxyType;
class RPCServer;
class RPCTimerInterface;
struct StandardPolicy;
class UniValue;

namespace interfaces {
class Handler;
class Wallet;

//! Top-level interface for a bitcoin node (bitcoind process).
class Node {
public:
    virtual ~Node() {}

    //! Set command line arguments.
    virtual bool parseParameters(int argc, const char *const argv[],
                                 std::string &error) = 0;

    //! Set a command line argument if it doesn't already have a value
    virtual bool softSetArg(const std::string &arg,
                            const std::string &value) = 0;

    //! Set a command line boolean argument if it doesn't already have a value
    virtual bool softSetBoolArg(const std::string &arg, bool value) = 0;

    //! Load settings from configuration file.
    virtual bool readConfigFiles(std::string &error) = 0;

    //! Choose network parameters.
    virtual void selectParams(const std::string &network) = 0;

    //! Get the (assumed) blockchain size.
    virtual uint64_t getAssumedBlockchainSize() = 0;

    //! Get the (assumed) chain state size.
    virtual uint64_t getAssumedChainStateSize() = 0;

    //! Get network name.
    virtual std::string getNetwork() = 0;

    //! Init logging.
    virtual void initLogging() = 0;

    //! Init parameter interaction.
    virtual void initParameterInteraction() = 0;

    //! Get warnings.
    virtual std::string getWarnings(const std::string &type) = 0;

    //! Initialize app dependencies.
    virtual bool baseInitialize(Config &config) = 0;

    //! Start node.
    virtual bool
    appInitMain(Config &config, RPCServer &rpcServer,
                HTTPRPCRequestProcessor &httpRPCRequestProcessor) = 0;

    //! Stop node.
    virtual void appShutdown() = 0;

    //! Start shutdown.
    virtual void startShutdown() = 0;

    //! Return whether shutdown was requested.
    virtual bool shutdownRequested() = 0;

    //! Setup arguments
    virtual void setupServerArgs() = 0;

    //! Map port.
    virtual void mapPort(bool use_upnp, bool use_natpmp) = 0;

    //! Get proxy.
    virtual bool getProxy(Network net, proxyType &proxy_info) = 0;

    //! Get number of connections.
    virtual size_t getNodeCount(CConnman::NumConnections flags) = 0;

    //! Get stats for connected nodes.
    using NodesStats =
        std::vector<std::tuple<CNodeStats, bool, CNodeStateStats>>;
    virtual bool getNodesStats(NodesStats &stats) = 0;

    //! Get ban map entries.
    virtual bool getBanned(BanTables &banmap) = 0;

    //! Ban node.
    virtual bool ban(const CNetAddr &net_addr, int64_t ban_time_offset) = 0;

    //! Unban node.
    virtual bool unban(const CSubNet &ip) = 0;

    //! Disconnect node by address.
    virtual bool disconnect(const CNetAddr &net_addr) = 0;

    //! Disconnect node by id.
    virtual bool disconnect(NodeId id) = 0;

    //! Get total bytes recv.
    virtual int64_t getTotalBytesRecv() = 0;

    //! Get total bytes sent.
    virtual int64_t getTotalBytesSent() = 0;

    //! Get mempool size (number of transactions).
    virtual size_t getMempoolSize() = 0;

    //! Get mempool total transaction size.
    virtual size_t getMempoolTotalTxSize() = 0;

    //! Get mempool dynamic usage.
    virtual size_t getMempoolDynamicUsage() = 0;

    //! Get header tip height and time.
    virtual bool getHeaderTip(int &height, int64_t &block_time) = 0;

    //! Get num blocks.
    virtual int getNumBlocks() = 0;

    //! Get last block time.
    virtual int64_t getLastBlockTime() = 0;

    //! Get last block hash.
    virtual BlockHash getLastBlockHash() = 0;

    //! Get verification progress.
    virtual double getVerificationProgress() = 0;

    //! Is initial block download.
    virtual bool isInitialBlockDownload() = 0;

    //! Get reindex.
    virtual bool getReindex() = 0;

    //! Get importing.
    virtual bool getImporting() = 0;

    //! Set network active.
    virtual void setNetworkActive(bool active) = 0;

    //! Get network active.
    virtual bool getNetworkActive() = 0;

    //! Get max tx fee.
    virtual Amount getMaxTxFee() = 0;

    //! Estimate smart fee.
    virtual CFeeRate estimateSmartFee() = 0;

    //! Get dust relay fee.
    virtual CFeeRate getDustRelayFee() = 0;

    //! Get the standardness policy the node applies now.
    virtual StandardPolicy getStandardPolicy() = 0;

    //! Replace the standardness policy. It applies to the next transaction
    //! the node checks; the mempool is not rechecked.
    virtual void setStandardPolicy(const StandardPolicy &policy) = 0;

    //! Whether setStandardPolicy() works without a restart.
    virtual bool appliesPolicyAtOnce() = 0;

    //! Execute rpc command.
    virtual UniValue executeRpc(Config &config, const std::string &command,
                                const UniValue &params,
                                const std::string &uri) = 0;

    //! List rpc commands.
    virtual std::vector<std::string> listRpcCommands() = 0;

    //! Set RPC timer interface if unset.
    virtual void rpcSetTimerInterfaceIfUnset(RPCTimerInterface *iface) = 0;

    //! Unset RPC timer interface.
    virtual void rpcUnsetTimerInterface(RPCTimerInterface *iface) = 0;

    //! Get unspent outputs associated with a transaction.
    virtual bool getUnspentOutput(const COutPoint &output, Coin &coin) = 0;

    //! Get the name and version the node tells its peers.
    virtual std::string getUserAgent() = 0;

    //! Get the directory of the block files.
    virtual fs::path getBlocksDir() = 0;

    //! Return default wallet directory.
    virtual std::string getWalletDir() = 0;

    //! Return available wallets in wallet directory.
    virtual std::vector<std::string> listWalletDir() = 0;

    //! Return interfaces for accessing wallets (if any).
    virtual std::vector<std::unique_ptr<Wallet>> getWallets() = 0;

    //! Register handler for init messages.
    using InitMessageFn = std::function<void(const std::string &message)>;
    virtual std::unique_ptr<Handler> handleInitMessage(InitMessageFn fn) = 0;

    //! Register handler for message box messages.
    using MessageBoxFn =
        std::function<bool(const std::string &message,
                           const std::string &caption, unsigned int style)>;
    virtual std::unique_ptr<Handler> handleMessageBox(MessageBoxFn fn) = 0;

    //! Register handler for question messages.
    using QuestionFn = std::function<bool(
        const std::string &message, const std::string &non_interactive_message,
        const std::string &caption, unsigned int style)>;
    virtual std::unique_ptr<Handler> handleQuestion(QuestionFn fn) = 0;

    //! Register handler for progress messages.
    using ShowProgressFn = std::function<void(
        const std::string &title, int progress, bool resume_possible)>;
    virtual std::unique_ptr<Handler> handleShowProgress(ShowProgressFn fn) = 0;

    //! Register handler for load wallet messages.
    using LoadWalletFn = std::function<void(std::unique_ptr<Wallet> wallet)>;
    virtual std::unique_ptr<Handler> handleLoadWallet(LoadWalletFn fn) = 0;

    //! Register handler for number of connections changed messages.
    using NotifyNumConnectionsChangedFn =
        std::function<void(int new_num_connections)>;
    virtual std::unique_ptr<Handler>
    handleNotifyNumConnectionsChanged(NotifyNumConnectionsChangedFn fn) = 0;

    //! Register handler for network active messages.
    using NotifyNetworkActiveChangedFn =
        std::function<void(bool network_active)>;
    virtual std::unique_ptr<Handler>
    handleNotifyNetworkActiveChanged(NotifyNetworkActiveChangedFn fn) = 0;

    //! Register handler for notify alert messages.
    using NotifyAlertChangedFn = std::function<void()>;
    virtual std::unique_ptr<Handler>
    handleNotifyAlertChanged(NotifyAlertChangedFn fn) = 0;

    //! Register handler for ban list messages.
    using BannedListChangedFn = std::function<void()>;
    virtual std::unique_ptr<Handler>
    handleBannedListChanged(BannedListChangedFn fn) = 0;

    //! Register handler for block tip messages.
    using NotifyBlockTipFn =
        std::function<void(bool initial_download, int height,
                           int64_t block_time, BlockHash block_hash, double verification_progress)>;
    virtual std::unique_ptr<Handler>
    handleNotifyBlockTip(NotifyBlockTipFn fn) = 0;

    //! Register handler for header tip messages.
    using NotifyHeaderTipFn =
        std::function<void(bool initial_download, int height,
                           int64_t block_time, BlockHash block_hash, double verification_progress)>;
    virtual std::unique_ptr<Handler>
    handleNotifyHeaderTip(NotifyHeaderTipFn fn) = 0;

    //! Register handler for double spend proof messages.
    using NotifyTransactionDoubleSpentFn =
        std::function<void(const TxId txId, const DspId dspId)>;
    virtual std::unique_ptr<Handler>
    handleNotifyTransactionDoubleSpent(NotifyTransactionDoubleSpentFn fn) = 0;
};

//! Node implementations designed to run in-process as a library behind
//! interfaces::Node.
enum class NodeLibrary {
    BCHN,
    Knuth,
};

//! Descriptor for a node-as-library backend.
//! Each backend runs in-process behind interfaces::Node. A backend that comes
//! in a library of its own can run only where that library loads.
struct NodeLibraryBackend {
    NodeLibrary id;
    const char *key;
    const char *display_name;
    std::unique_ptr<Node> (*create)();
    //! Why the backend cannot run here, or empty when it can. Null for a
    //! backend that is part of the program.
    std::string (*why_unavailable)();

    std::string whyUnavailable() const { return why_unavailable ? why_unavailable() : std::string(); }
    bool isAvailable() const { return whyUnavailable().empty(); }
};

//! Return every registered node-as-library backend, whether it can run or not.
std::vector<NodeLibraryBackend> ListNodeLibraryBackends();

//! Look up a registered node-as-library backend by its persisted key
//! (for example "bchn" or "knuth"). Returns nullptr when unknown.
const NodeLibraryBackend *FindNodeLibraryBackend(const std::string &key);

//! Whether a registered node-as-library backend can run here.
bool IsNodeLibraryAvailable(const std::string &key);

//! Instantiate the named in-process node library behind interfaces::Node.
//! Returns nullptr when the key is unknown or the backend cannot run here.
std::unique_ptr<Node> MakeNodeLibrary(const std::string &key);

//! Return implementation of Node interface.
std::unique_ptr<Node> MakeNode();

//! Return Knuth behind the Node interface, or nullptr when its library does
//! not load here (interfaces/knuth.cpp).
std::unique_ptr<Node> MakeKnuthNode();

//! Why MakeKnuthNode() returns nullptr, or empty when it does not.
std::string WhyKnuthIsUnavailable();

} // namespace interfaces
