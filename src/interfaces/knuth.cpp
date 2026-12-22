// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <interfaces/node.h>

#include <chain.h>
#include <chainparams.h>
#include <coins.h>
#include <compat.h>
#include <config.h>
#include <consensus/validation.h>
#include <core_io.h>
#include <dsproof/dsproof.h>
#include <fs.h>
#include <httprpc.h>
#include <httpserver.h>
#include <init.h>
#include <interfaces/chain.h>
#include <interfaces/handler.h>
#include <interfaces/wallet.h>
#include <knuth/client.h>
#include <knuth/follower.h>
#include <knuth/library.h>
#include <knuth/options.h>
#include <logging.h>
#include <net.h>
#include <net_processing.h>
#include <netaddress.h>
#include <netbase.h>
#include <node/blockstorage.h>
#include <node/context.h>
#include <policy/fees.h>
#include <policy/policy.h>
#include <primitives/block.h>
#include <rpc/protocol.h>
#include <rpc/register.h>
#include <rpc/server.h>
#include <rpc/util.h>
#include <script/scriptcache.h>
#include <script/sigcache.h>
#include <shutdown.h>
#include <sync.h>
#include <ui_interface.h>
#include <util/moneystr.h>
#include <util/system.h>
#include <util/threadnames.h>
#include <util/time.h>
#include <validation.h>
#include <validationinterface.h>
#include <walletinitinterface.h>
#include <warnings.h>

#include <univalue.h>

#include <boost/signals2/signal.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <optional>
#include <thread>
#include <utility>

class CWallet;
fs::path GetWalletDir();
std::vector<fs::path> ListWalletDir();
std::vector<std::shared_ptr<CWallet>> GetWallets();

namespace interfaces {

namespace {

    /** How often the node is asked for its state. */
    constexpr auto POLL_INTERVAL = std::chrono::milliseconds(500);
    /** How long the chain of this program follows that of Knuth before the state is shown again. */
    constexpr auto FOLLOW_BUDGET = std::chrono::milliseconds(500);
    constexpr int64_t MEMPOOL_CHECK_SECONDS = 60;
    constexpr int64_t FLUSH_SECONDS = 60 * 60;
    /** Knuth keeps its database files and connections open: more than the limit some systems start with. */
    constexpr int FILE_DESCRIPTORS = 4096;
    constexpr int64_t BLOCK_SECONDS = 600;

    /**
     * RPC methods of this program that ask no node but for its headers and coins. They answer the same whichever node
     * runs. Those of the wallet come with the wallet, and all others are those of Knuth.
     */
    const char *const OWN_METHODS[] = {"combinepsbt",
                                       "combinerawtransaction",
                                       "converttopsbt",
                                       "createmultisig",
                                       "createpsbt",
                                       "createrawtransaction",
                                       "decodepsbt",
                                       "decoderawtransaction",
                                       "decodescript",
                                       "echo",
                                       "echojson",
                                       "finalizepsbt",
                                       "getmemoryinfo",
                                       "logging",
                                       "signmessagewithprivkey",
                                       "signrawtransactionwithkey",
                                       "validateaddress",
                                       "verifymessage",
                                       "waitforblock",
                                       "waitforblockheight",
                                       "waitfornewblock"};

    /** The Knuth that answers the RPC methods. */
    std::atomic<knuth::Client *> g_client{nullptr};

    /** The RPC methods of BCHN, whether the node that runs has them or not. */
    const CRPCTable &BchnMethods() {
        static const CRPCTable table = [] {
            CRPCTable methods;
            RegisterAllContextFreeRPCCommands(methods);
            return methods;
        }();
        return table;
    }

    UniValue CallKnuth(Config &config, const JSONRPCRequest &request) {
        if (request.fHelp) {
            // Knuth names its methods and their parameters after BCHN and has no text of its own.
            if (const ContextFreeRPCCommand *const method = BchnMethods()[request.strMethod]) {
                return method->call(config, request);
            }
            throw std::runtime_error(request.strMethod);
        }
        knuth::Client *const client = g_client;
        if (!client) {
            throw JSONRPCError(RPC_CLIENT_NOT_CONNECTED, "Knuth is not running");
        }
        return client->Call(request.strMethod, UniValue(request.params));
    }

    BlockHash ToBlockHash(const uint8_t (&bytes)[32]) {
        uint256 hash;
        std::copy(std::begin(bytes), std::end(bytes), hash.begin());
        return BlockHash(hash);
    }

    struct Peer : knuth::Client::Peer {
        NodeId id{0};
        int64_t connected_since{0};
    };

    /**
     * Knuth as the node of this program, in the same process. The settings, the data directory, its lock, the log, the
     * wallets and the RPC server are those of this program; the chain, the mempool and the connections are those of
     * Knuth, with its files in a folder of their own.
     *
     * A thread asks the node for its state and keeps the answers, so that the calls of the GUI return at once. It also
     * keeps the chain of this program, which the wallets read, where that of Knuth is.
     */
    class KnuthNode : public Node, private ChainSource {
    public:
        explicit KnuthNode(const knuth::Library &library) : m_client(library) {
            m_context.chain = MakeChain(*this);
        }
        ~KnuthNode() override { StopNode(); }

        bool parseParameters(int argc, const char *const argv[], std::string &error) override {
            return gArgs.ParseParameters(argc, argv, error);
        }
        bool softSetArg(const std::string &arg, const std::string &value) override {
            return gArgs.SoftSetArg(arg, value);
        }
        bool softSetBoolArg(const std::string &arg, bool value) override { return gArgs.SoftSetBoolArg(arg, value); }
        bool readConfigFiles(std::string &error) override { return gArgs.ReadConfigFiles(error); }
        void selectParams(const std::string &network) override { SelectParams(network); }
        uint64_t getAssumedBlockchainSize() override { return Params().AssumedBlockchainSize(); }
        uint64_t getAssumedChainStateSize() override { return Params().AssumedChainStateSize(); }
        std::string getNetwork() override { return Params().NetworkIDString(); }
        void initLogging() override { InitLogging(); }
        void initParameterInteraction() override { InitParameterInteraction(); }
        std::string getWarnings(const std::string &type) override { return GetWarnings(type); }
        bool baseInitialize(Config &config) override {
            // The same lock as BCHN: the two never use one data directory at once.
            return AppInitBasicSetup() && AppInitParameterInteraction(config) && AppInitSanityChecks() &&
                   AppInitLockDataDirectory();
        }
        bool appInitMain(Config &config, RPCServer &, HTTPRPCRequestProcessor &http_rpc_processor) override {
            if (!OpenLog()) {
                return false;
            }
            LogPrintf("Running Knuth %s from %s\n", m_client.GetVersion(), m_client.GetPath());
            RaiseFileDescriptorLimit(FILE_DESCRIPTORS);
            if (!CreateNode()) {
                return false;
            }

            InitSignatureCache();
            InitScriptExecutionCache();
            CScheduler &scheduler = StartScheduler();
            g_wallet_init_interface.Construct(m_context);
            RegisterRpcMethods();
            if (gArgs.GetBoolArg("-server", false)) {
                uiInterface.InitMessage_connect(SetRPCWarmupStatus);
                if (!AppInitServers(config, http_rpc_processor, m_context, /* rest = */ false)) {
                    return InitError(_("Unable to start HTTP server. See debug log for details."));
                }
            }
            for (const auto &client : m_context.chain_clients) {
                if (!client->verify(Params())) {
                    return false;
                }
            }

            uiInterface.InitMessage(_("Starting Knuth..."));
            if (std::string error; !m_client.Start(error)) {
                return InitError(strprintf(_("Knuth did not start: %s. See %s."), error, KnuthLog()));
            }
            uiInterface.InitMessage(_("Loading block index..."));
            if (!LoadChain()) {
                return false;
            }
            for (const auto &client : m_context.chain_clients) {
                if (!client->load(Params())) {
                    return false;
                }
            }
            if (ShutdownRequested()) {
                return false;
            }
            Poll();
            StartBlockNotify();
            {
                LOCK(m_poll_mutex);
                m_is_polling = true;
            }
            m_poll_thread = std::thread([this] { PollUntilStopped(); });
            SetRPCWarmupFinished();
            uiInterface.InitMessage(_("Done loading"));
            for (const auto &client : m_context.chain_clients) {
                client->start(scheduler);
            }
            return true;
        }
        void appShutdown() override {
            Interrupt();
            StopNode();
            Shutdown(m_context);
        }
        void startShutdown() override { StartShutdown(); }
        bool shutdownRequested() override { return ShutdownRequested(); }
        void setupServerArgs() override { SetupServerArgs(); }
        void mapPort(bool, bool) override {}
        bool getProxy(Network net, proxyType &proxy_info) override { return GetProxy(net, proxy_info); }
        size_t getNodeCount(CConnman::NumConnections flags) override {
            LOCK(m_mutex);
            if (flags == CConnman::CONNECTIONS_ALL) {
                return m_status.connections;
            }
            return std::count_if(m_peers.begin(), m_peers.end(), [flags](const Peer &peer) {
                return flags & (peer.info.inbound ? CConnman::CONNECTIONS_IN : CConnman::CONNECTIONS_OUT);
            });
        }
        bool getNodesStats(NodesStats &stats) override {
            stats.clear();
            LOCK(m_mutex);
            for (const Peer &peer : m_peers) {
                stats.emplace_back(ToNodeStats(peer), false, CNodeStateStats());
            }
            return true;
        }
        // Knuth bans on its own and does not take bans from outside.
        bool getBanned(BanTables &banmap) override {
            banmap = {};
            return true;
        }
        bool ban(const CNetAddr &, int64_t) override { return false; }
        bool unban(const CSubNet &) override { return false; }
        bool disconnect(const CNetAddr &net_addr) override {
            std::vector<uint64_t> ids;
            {
                LOCK(m_mutex);
                for (const Peer &peer : m_peers) {
                    if (static_cast<const CNetAddr &>(LookupNumeric(peer.address)) == net_addr) {
                        ids.push_back(peer.info.id);
                    }
                }
            }
            return Disconnect(ids);
        }
        bool disconnect(NodeId id) override {
            std::vector<uint64_t> ids;
            {
                LOCK(m_mutex);
                for (const Peer &peer : m_peers) {
                    if (peer.id == id) {
                        ids.push_back(peer.info.id);
                    }
                }
            }
            return Disconnect(ids);
        }
        int64_t getTotalBytesRecv() override {
            LOCK(m_mutex);
            int64_t total = m_closed_bytes_received;
            for (const Peer &peer : m_peers) {
                total += peer.info.bytes_received;
            }
            return total;
        }
        int64_t getTotalBytesSent() override {
            LOCK(m_mutex);
            int64_t total = m_closed_bytes_sent;
            for (const Peer &peer : m_peers) {
                total += peer.info.bytes_sent;
            }
            return total;
        }
        size_t getMempoolSize() override { return Status().mempool_transactions; }
        size_t getMempoolTotalTxSize() override { return Status().mempool_bytes; }
        // Knuth tells the size of the transactions, not the memory they take.
        size_t getMempoolDynamicUsage() override { return Status().mempool_bytes; }
        bool getHeaderTip(int &height, int64_t &block_time) override {
            const knuth_bridge_status status = Status();
            if (!status.header_time) {
                return false;
            }
            height = status.header_height;
            block_time = status.header_time;
            return true;
        }
        int getNumBlocks() override { return Status().block_height; }
        int64_t getLastBlockTime() override {
            const knuth_bridge_status status = Status();
            return status.block_time ? status.block_time : Params().GenesisBlock().GetBlockTime();
        }
        BlockHash getLastBlockHash() override {
            const knuth_bridge_status status = Status();
            return status.block_time ? ToBlockHash(status.block_hash) : Params().GenesisBlock().GetHash();
        }
        double getVerificationProgress() override { return Progress(Status()); }
        bool isInitialBlockDownload() override { return !Status().synchronized; }
        bool getReindex() override { return false; }
        bool getImporting() override { return false; }
        // Knuth has no switch for its connections.
        void setNetworkActive(bool) override {}
        bool getNetworkActive() override { return true; }
        Amount getMaxTxFee() override { return ::maxTxFee; }
        CFeeRate estimateSmartFee() override { return ::minRelayTxFee; }
        CFeeRate getDustRelayFee() override { return GetStandardPolicy().dust_relay_fee; }
        StandardPolicy getStandardPolicy() override { return GetStandardPolicy(); }
        // Read when the node starts, so a change applies after a restart.
        void setStandardPolicy(const StandardPolicy &policy) override { SetStandardPolicy(policy); }
        bool appliesPolicyAtOnce() override { return false; }
        UniValue executeRpc(Config &config, const std::string &command, const UniValue &params,
                            const std::string &uri) override {
            JSONRPCRequest request;
            request.params = params;
            request.strMethod = command;
            request.URI = uri;
            return ::tableRPC.execute(config, request);
        }
        std::vector<std::string> listRpcCommands() override { return ::tableRPC.listCommands(); }
        void rpcSetTimerInterfaceIfUnset(RPCTimerInterface *iface) override { RPCSetTimerInterfaceIfUnset(iface); }
        void rpcUnsetTimerInterface(RPCTimerInterface *iface) override { RPCUnsetTimerInterface(iface); }
        bool getUnspentOutput(const COutPoint &output, Coin &coin) override {
            const std::optional<Coin> found = FindCoin(output, /* with_mempool = */ false);
            if (found) {
                coin = *found;
            }
            return found.has_value();
        }
        std::string getUserAgent() override { return strprintf("/Knuth:%s/", m_client.GetVersion()); }
        fs::path getBlocksDir() override { return Folder() / "chain" / "blocks"; }
        std::string getWalletDir() override { return GetWalletDir().string(); }
        std::vector<std::string> listWalletDir() override {
            std::vector<std::string> paths;
            for (const fs::path &path : ListWalletDir()) {
                paths.push_back(path.string());
            }
            return paths;
        }
        std::vector<std::unique_ptr<Wallet>> getWallets() override {
            std::vector<std::unique_ptr<Wallet>> wallets;
            for (const std::shared_ptr<CWallet> &wallet : GetWallets()) {
                wallets.push_back(MakeWallet(wallet));
            }
            return wallets;
        }

        std::unique_ptr<Handler> handleInitMessage(InitMessageFn fn) override {
            return MakeHandler(::uiInterface.InitMessage_connect(fn));
        }
        std::unique_ptr<Handler> handleMessageBox(MessageBoxFn fn) override {
            return MakeHandler(::uiInterface.ThreadSafeMessageBox_connect(fn));
        }
        std::unique_ptr<Handler> handleQuestion(QuestionFn fn) override {
            return MakeHandler(::uiInterface.ThreadSafeQuestion_connect(fn));
        }
        std::unique_ptr<Handler> handleShowProgress(ShowProgressFn fn) override {
            return MakeHandler(::uiInterface.ShowProgress_connect(fn));
        }
        std::unique_ptr<Handler> handleNotifyNumConnectionsChanged(NotifyNumConnectionsChangedFn fn) override {
            return MakeHandler(::uiInterface.NotifyNumConnectionsChanged_connect(fn));
        }
        std::unique_ptr<Handler> handleNotifyNetworkActiveChanged(NotifyNetworkActiveChangedFn fn) override {
            return MakeHandler(::uiInterface.NotifyNetworkActiveChanged_connect(fn));
        }
        std::unique_ptr<Handler> handleNotifyAlertChanged(NotifyAlertChangedFn fn) override {
            return MakeHandler(::uiInterface.NotifyAlertChanged_connect(fn));
        }
        std::unique_ptr<Handler> handleBannedListChanged(BannedListChangedFn fn) override {
            return MakeHandler(::uiInterface.BannedListChanged_connect(fn));
        }
        std::unique_ptr<Handler> handleNotifyBlockTip(NotifyBlockTipFn fn) override {
            return MakeHandler(::uiInterface.NotifyBlockTip_connect([this, fn](bool downloading,
                                                                               const CBlockIndex *block) {
                fn(downloading, block->nHeight, block->GetBlockTime(), block->GetBlockHash(), Progress(Status()));
            }));
        }
        std::unique_ptr<Handler> handleNotifyHeaderTip(NotifyHeaderTipFn fn) override {
            return MakeHandler(m_header_tip_changed.connect(fn));
        }
        std::unique_ptr<Handler> handleLoadWallet(LoadWalletFn fn) override {
            return MakeHandler(::uiInterface.LoadWallet_connect(
                [fn](std::shared_ptr<CWallet> wallet) { fn(MakeWallet(wallet)); }));
        }
        std::unique_ptr<Handler> handleNotifyTransactionDoubleSpent(NotifyTransactionDoubleSpentFn fn) override {
            return MakeHandler(::uiInterface.NotifyTransactionDoubleSpent_connect(fn));
        }

    private:
        // The parts of a node the wallets use.

        bool readBlock(const CBlockIndex &index, CBlock &block) override {
            const BlockHash hash = index.GetBlockHash();
            return m_client.ReadBlock(hash, block) && block.GetHash() == hash;
        }
        void findCoins(std::map<COutPoint, Coin> &coins) override {
            for (auto &[outpoint, coin] : coins) {
                // An output that a transaction of the mempool spends is still one of the chain.
                std::optional<Coin> found = FindCoin(outpoint, true);
                if (!found) {
                    found = FindCoin(outpoint, false);
                }
                if (found) {
                    coin = std::move(*found);
                } else {
                    coin.Clear();
                }
            }
        }
        bool submitTransaction(const CTransactionRef &tx, Amount absurd_fee, CValidationState &state) override {
            if (IsFeeAbove(*tx, absurd_fee)) {
                return state.Invalid(false, REJECT_HIGHFEE, "absurdly-high-fee", FormatMoney(absurd_fee));
            }
            UniValue::Array params;
            params.emplace_back(EncodeHexTx(*tx));
            try {
                m_client.Call("sendrawtransaction", std::move(params));
                return true;
            } catch (const JSONRPCError &error) {
                return state.Invalid(false, REJECT_INVALID, error.message);
            }
        }
        bool relayTransaction(const TxId &txid) override { return m_client.Announce(txid); }
        bool p2pEnabled() override { return true; }
        std::optional<DoubleSpendProof> getDoubleSpendProof(const TxId &txid) override {
            LOCK(m_mutex);
            const auto it = m_double_spend_proofs.find(txid);
            return it == m_double_spend_proofs.end() ? std::nullopt : std::make_optional(it->second);
        }
        void needBlocks(int64_t since) override { m_follower.NeedBlocks(since); }
        void waitForNode() override {
            WAIT_LOCK(m_poll_mutex, lock);
            // The poll in progress may have asked before what the caller knows of.
            const uint64_t wanted = m_polls_started + 1;
            m_polls_wanted = std::max(m_polls_wanted, wanted);
            m_poll_changed.notify_all();
            m_poll_changed.wait(lock, [this, wanted]() EXCLUSIVE_LOCKS_REQUIRED(m_poll_mutex) {
                return !m_is_polling || m_polls_done >= wanted;
            });
        }

        std::optional<Coin> FindCoin(const COutPoint &outpoint, bool with_mempool) const {
            try {
                return m_client.FindCoin(outpoint, with_mempool);
            } catch (const JSONRPCError &error) {
                LogPrintf("Knuth did not look up %s: %s\n", outpoint.ToString(), error.message);
                return std::nullopt;
            }
        }

        /** Whether a transaction pays more than this. Not known, so false, when an output it spends is not known. */
        bool IsFeeAbove(const CTransaction &tx, Amount limit) const {
            if (limit == Amount::zero()) {
                return false;
            }
            Amount fee = -tx.GetValueOut();
            for (const CTxIn &input : tx.vin) {
                const std::optional<Coin> coin = FindCoin(input.prevout, true);
                if (!coin) {
                    return false;
                }
                fee += coin->GetTxOut().nValue;
            }
            return fee > limit;
        }

        /** Beside the folder BCHN keeps its blocks in, so -blocksdir moves the chain of either. */
        static fs::path Folder() { return GetBlocksDir().parent_path() / "knuth"; }
        static std::string KnuthLog() { return (Folder() / "debug.log").string(); }

        static bool OpenLog() {
            BCLog::Logger &logger = LogInstance();
            if (!logger.m_print_to_file) {
                return true;
            }
            if (gArgs.GetBoolArg("-shrinkdebugfile", logger.DefaultShrinkDebugFile())) {
                logger.ShrinkDebugFile();
            }
            if (!logger.OpenDebugLog()) {
                return InitError(strprintf("Could not open debug log file %s", logger.m_file_path.string()));
            }
            return true;
        }

        /** What other parts of the program ask getProxy() for, as BCHN sets it. */
        static void SetProxies() {
            const bool randomize = gArgs.GetBoolArg("-proxyrandomize", true);
            const auto set = [randomize](const std::string &text, std::initializer_list<Network> networks) {
                const CService address = LookupNumeric(text, 9050);
                if (address.IsValid()) {
                    for (const Network network : networks) {
                        SetProxy(network, proxyType(address, randomize));
                    }
                }
            };
            set(gArgs.GetArg("-proxy", ""), {NET_IPV4, NET_IPV6, NET_ONION});
            set(gArgs.GetArg("-onion", ""), {NET_ONION});
        }

        bool CreateNode() {
            const fs::path folder = Folder();
            std::string error;
            knuth::Options options;
            try {
                fs::create_directories(folder);
            } catch (const fs::filesystem_error &e) {
                return InitError(strprintf(_("The folder %s could not be made: %s"), folder.string(), e.what()));
            }
            if (!knuth::MakeOptions(gArgs, Params(), GetStandardPolicy(), folder, options, error)) {
                return InitError(error);
            }
            for (const std::string &note : options.notes) {
                LogPrintf("%s\n", note);
            }
            SetProxies();
            if (!m_client.Create(options.options, error)) {
                return InitError(strprintf(_("Knuth refused its settings: %s"), error));
            }
            return true;
        }

        /** The same RPC methods for every client, whichever node runs: from bitcoin-cli, the console and the wallet. */
        void RegisterRpcMethods() {
            // The table keeps pointers, for as long as the program runs.
            static std::deque<ContextFreeRPCCommand> commands;
            for (const char *const name : OWN_METHODS) {
                tableRPC.appendCommand(name, BchnMethods()[name]);
            }
            for (const std::string &name : m_client.GetMethods()) {
                const ContextFreeRPCCommand *const like = BchnMethods()[name];
                commands.emplace_back(like ? like->category : "knuth", name, &CallKnuth,
                                      like ? like->argNames : std::vector<std::string>());
                tableRPC.appendCommand(name, &commands.back());
            }
            for (const auto &client : m_context.chain_clients) {
                client->registerRpcs();
            }
            g_client = &m_client;
            g_rpc_node = &m_context;
        }

        /** Bring the chain of this program to where that of Knuth is, before any wallet reads it. */
        bool LoadChain() {
            m_follower.InitChain(fPruneMode ? knuth::PRUNE_KEEP_BLOCKS : 0);
            while (!m_follower.FollowChain(POLL_INTERVAL)) {
                if (ShutdownRequested()) {
                    return false;
                }
                if (m_client.HasEnded()) {
                    return InitError(strprintf(_("Knuth stopped because of an error. See %s."), KnuthLog()));
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return true;
        }

        /** Safe to call at any time and more than once, but not from the poll thread. */
        void StopNode() {
            {
                LOCK(m_poll_mutex);
                m_stopping = true;
            }
            m_poll_changed.notify_all();
            if (m_poll_thread.joinable()) {
                m_poll_thread.join();
                knuth::Follower::Flush();
                uiInterface.InitMessage(_("Stopping Knuth..."));
            }
            if (m_client.Stop()) {
                LogPrintf("Knuth stopped\n");
            }
            g_client = nullptr;
        }

        void PollUntilStopped() {
            util::ThreadRename("knuth-poll");
            while (BeginPoll()) {
                if (m_client.HasEnded()) {
                    LogPrintf("Knuth ended by itself\n");
                    uiInterface.ThreadSafeMessageBox(
                        strprintf(_("Knuth stopped because of an error. See %s."), KnuthLog()), "",
                        CClientUIInterface::MSG_ERROR);
                    StartShutdown();
                    break;
                }
                Poll();
                {
                    LOCK(m_poll_mutex);
                    m_polls_done = m_polls_started;
                }
                m_poll_changed.notify_all();
            }
            {
                LOCK(m_poll_mutex);
                m_is_polling = false;
            }
            m_poll_changed.notify_all();
        }

        /** Wait until it is time for a poll, or someone waits for one. Returns false when the node stops. */
        bool BeginPoll() {
            WAIT_LOCK(m_poll_mutex, lock);
            m_poll_changed.wait_for(lock, m_is_behind ? std::chrono::milliseconds(0) : POLL_INTERVAL,
                                    [this]() EXCLUSIVE_LOCKS_REQUIRED(m_poll_mutex) {
                                        return m_stopping || m_polls_wanted > m_polls_started;
                                    });
            ++m_polls_started;
            return !m_stopping;
        }

        void Poll() {
            knuth_bridge_status status;
            std::vector<knuth::Client::Peer> peers;
            if (!m_client.GetStatus(status) || !m_client.GetPeers(peers)) {
                return;
            }
            const bool is_there = m_follower.FollowChain(FOLLOW_BUDGET);
            const CBlockIndex *const tip = WITH_LOCK(cs_main, return ::ChainActive().Tip());
            // The state is that of the chain here: the GUI looks for changes in the wallets when it moves.
            m_is_behind = !is_there && tip->nHeight < status.block_height;
            if (tip->nHeight + 1 < status.block_height) {
                status.synchronized = false;
            }
            status.block_height = tip->nHeight;
            status.block_time = tip->GetBlockTime();
            std::copy(tip->GetBlockHash().begin(), tip->GetBlockHash().end(), status.block_hash);
            m_follower.FollowMempool();
            UpdateDoubleSpendProofs();

            knuth_bridge_status previous;
            {
                LOCK(m_mutex);
                previous = m_status;
                m_status = status;
                UpdatePeers(std::move(peers));
            }
            const bool is_new_block =
                !std::equal(std::begin(status.block_hash), std::end(status.block_hash), previous.block_hash);
            ServeWallets(status, is_new_block);

            // Outside the lock: a listener may ask for more.
            const bool downloading = !status.synchronized;
            if (!std::equal(std::begin(status.header_hash), std::end(status.header_hash), previous.header_hash)) {
                m_header_tip_changed(downloading, status.header_height, status.header_time,
                                     ToBlockHash(status.header_hash), Progress(status));
            }
            if (is_new_block || status.synchronized != previous.synchronized) {
                uiInterface.NotifyBlockTip(downloading, tip);
            }
            if (status.connections != previous.connections) {
                uiInterface.NotifyNumConnectionsChanged(status.connections);
            }
        }

        /** What BCHN tells the wallets now and then, and at each new block. */
        void ServeWallets(const knuth_bridge_status &status, bool is_new_block) {
            const int64_t now = GetTime();
            if (is_new_block) {
                m_block_changed_at = now;
            }
            if (is_new_block || now >= m_wallets_served_at + MEMPOOL_CHECK_SECONDS) {
                m_wallets_served_at = now;
                for (const auto &wallet : getWallets()) {
                    m_follower.CheckMempool(wallet->getMempoolTxs());
                }
                if (status.synchronized) {
                    // The wallets send again what no block has taken for a while.
                    LOCK(cs_main);
                    GetMainSignals().Broadcast(m_block_changed_at, nullptr);
                }
            }
            if (now >= m_flushed_at + FLUSH_SECONDS) {
                m_flushed_at = now;
                knuth::Follower::Flush();
            }
        }

        void UpdateDoubleSpendProofs() {
            std::map<TxId, DoubleSpendProof> proofs;
            if (!DoubleSpendProof::IsEnabled() || !m_client.GetDoubleSpendProofs(proofs)) {
                return;
            }
            std::vector<std::pair<TxId, DspId>> added;
            {
                LOCK(m_mutex);
                for (const auto &[txid, proof] : proofs) {
                    if (!m_double_spend_proofs.count(txid)) {
                        added.emplace_back(txid, proof.GetId());
                    }
                }
                m_double_spend_proofs = std::move(proofs);
            }
            for (const auto &[txid, proof_id] : added) {
                for (const auto &wallet : getWallets()) {
                    if (const CTransactionRef tx = wallet->getTx(txid)) {
                        GetMainSignals().TransactionDoubleSpent(tx, proof_id);
                        break;
                    }
                }
            }
        }

        /** Keep the number each peer was given, and the bytes of those that left. */
        void UpdatePeers(std::vector<knuth::Client::Peer> &&peers) EXCLUSIVE_LOCKS_REQUIRED(m_mutex) {
            std::map<uint64_t, const Peer *> known;
            for (const Peer &peer : m_peers) {
                known.emplace(peer.info.id, &peer);
            }
            std::vector<Peer> updated;
            for (knuth::Client::Peer &info : peers) {
                Peer &peer = updated.emplace_back(Peer{std::move(info)});
                const auto it = known.find(peer.info.id);
                if (it == known.end()) {
                    peer.id = m_next_peer_id++;
                    peer.connected_since = GetTime() - int64_t(peer.info.connected_seconds);
                } else {
                    peer.id = it->second->id;
                    peer.connected_since = it->second->connected_since;
                    known.erase(it);
                }
            }
            for (const auto &[id, peer] : known) {
                m_closed_bytes_received += peer->info.bytes_received;
                m_closed_bytes_sent += peer->info.bytes_sent;
            }
            m_peers = std::move(updated);
        }

        bool Disconnect(const std::vector<uint64_t> &ids) {
            bool found = false;
            for (const uint64_t id : ids) {
                found |= m_client.Disconnect(id);
            }
            return found;
        }

        knuth_bridge_status Status() const {
            LOCK(m_mutex);
            return m_status;
        }

        /** Blocks connected out of those that should exist by now. */
        static double Progress(const knuth_bridge_status &status) {
            if (status.synchronized) {
                return 1.0;
            }
            const int64_t missing = std::max<int64_t>(GetTime() - status.header_time, 0) / BLOCK_SECONDS;
            const int64_t expected = std::max<int64_t>(status.header_height + missing, 1);
            return std::min(double(status.block_height) / expected, 1.0);
        }

        static CNodeStats ToNodeStats(const Peer &peer) {
            CNodeStats stats{};
            stats.nodeid = peer.id;
            stats.nServices = ServiceFlags(peer.info.services);
            stats.fRelayTxes = peer.info.relays_transactions;
            stats.nTimeConnected = peer.connected_since;
            stats.addrName = peer.address;
            stats.nVersion = peer.info.version;
            stats.cleanSubVer = SanitizeString(peer.user_agent);
            stats.fInbound = peer.info.inbound;
            stats.nStartingHeight = peer.info.start_height;
            stats.nSendBytes = peer.info.bytes_sent;
            stats.nRecvBytes = peer.info.bytes_received;
            stats.dPingTime = peer.info.ping_milliseconds / 1000.0;
            stats.dMinPing = stats.dPingTime;
            stats.addr = CAddress(LookupNumeric(peer.address), stats.nServices);
            return stats;
        }

        knuth::Client m_client;
        knuth::Follower m_follower{m_client};
        NodeContext m_context;
        std::thread m_poll_thread;

        Mutex m_poll_mutex;
        std::condition_variable m_poll_changed;
        bool m_stopping GUARDED_BY(m_poll_mutex){false};
        bool m_is_polling GUARDED_BY(m_poll_mutex){false};
        uint64_t m_polls_wanted GUARDED_BY(m_poll_mutex){0};
        uint64_t m_polls_started GUARDED_BY(m_poll_mutex){0};
        uint64_t m_polls_done GUARDED_BY(m_poll_mutex){0};
        // Of the poll thread alone, once it runs.
        bool m_is_behind{false};
        int64_t m_block_changed_at{0};
        int64_t m_wallets_served_at{0};
        int64_t m_flushed_at{GetTime()};

        mutable Mutex m_mutex;
        knuth_bridge_status m_status GUARDED_BY(m_mutex){};
        std::vector<Peer> m_peers GUARDED_BY(m_mutex);
        std::map<TxId, DoubleSpendProof> m_double_spend_proofs GUARDED_BY(m_mutex);
        NodeId m_next_peer_id GUARDED_BY(m_mutex){0};
        int64_t m_closed_bytes_received GUARDED_BY(m_mutex){0};
        int64_t m_closed_bytes_sent GUARDED_BY(m_mutex){0};

        boost::signals2::signal<void(bool, int, int64_t, BlockHash, double)> m_header_tip_changed;
    };

} // namespace

std::unique_ptr<Node> MakeKnuthNode() {
    std::string reason;
    const knuth::Library *library = knuth::GetLibrary(reason);
    return library ? std::make_unique<KnuthNode>(*library) : nullptr;
}

std::string WhyKnuthIsUnavailable() {
    std::string reason;
    return knuth::GetLibrary(reason) ? "" : reason;
}

} // namespace interfaces
