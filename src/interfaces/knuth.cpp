// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <interfaces/node.h>

#include <chainparams.h>
#include <chainparamsbase.h>
#include <coins.h>
#include <compat.h>
#include <config.h>
#include <consensus/validation.h>
#include <fs.h>
#include <init.h>
#include <interfaces/chain.h>
#include <interfaces/handler.h>
#include <interfaces/wallet.h>
#include <knuth/library.h>
#include <knuth/options.h>
#include <logging.h>
#include <net.h>
#include <net_processing.h>
#include <netaddress.h>
#include <netbase.h>
#include <node/context.h>
#include <policy/fees.h>
#include <policy/policy.h>
#include <primitives/block.h>
#include <rpc/protocol.h>
#include <rpc/server.h>
#include <shutdown.h>
#include <sync.h>
#include <ui_interface.h>
#include <util/system.h>
#include <util/threadnames.h>
#include <util/time.h>
#include <validation.h>
#include <warnings.h>

#include <univalue.h>

#include <boost/signals2/signal.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <thread>
#include <utility>

namespace interfaces {

namespace {

    /** How often the node is asked for its state. */
    constexpr uint32_t POLL_MILLISECONDS = 500;
    /** Knuth keeps its database files and connections open: more than the limit some systems start with. */
    constexpr int FILE_DESCRIPTORS = 4096;
    constexpr int64_t BLOCK_SECONDS = 600;

    void AppendText(void *context, const char *text, size_t size) {
        static_cast<std::string *>(context)->append(text, size);
    }

    void AppendName(void *context, const char *text, size_t size) {
        static_cast<std::vector<std::string> *>(context)->emplace_back(text, size);
    }

    std::string Trim(const std::string &text) {
        const size_t end = text.find_last_not_of(" \r\n");
        return end == std::string::npos ? "" : text.substr(0, end + 1);
    }

    BlockHash ToBlockHash(const uint8_t (&bytes)[32]) {
        uint256 hash;
        std::copy(std::begin(bytes), std::end(bytes), hash.begin());
        return BlockHash(hash);
    }

    struct Peer {
        NodeId id;
        knuth_bridge_peer info;
        std::string address;
        std::string user_agent;
        int64_t connected_since;
    };

    void AppendPeer(void *context, const knuth_bridge_peer *info) {
        Peer peer{0, *info, info->address, info->user_agent, 0};
        peer.info.address = nullptr;
        peer.info.user_agent = nullptr;
        static_cast<std::vector<Peer> *>(context)->push_back(std::move(peer));
    }

    /**
     * Knuth as the node of this program, in the same process. The settings, the data directory, its lock and the log
     * are those of this program; the chain, the connections and the RPC methods are those of Knuth, with its files in
     * a folder of their own. There is no wallet: the wallet of BCHN reads the chain of BCHN.
     *
     * A thread asks the node for its state and keeps the answers, so that the calls of the GUI return at once.
     */
    class KnuthNode : public Node {
    public:
        explicit KnuthNode(const knuth::Library &library) : m_library(library) {}
        ~KnuthNode() override { StopNode(); }

        bool parseParameters(int argc, const char *const argv[], std::string &error) override {
            return gArgs.ParseParameters(argc, argv, error);
        }
        bool softSetArg(const std::string &arg, const std::string &value) override {
            return gArgs.SoftSetArg(arg, value);
        }
        bool softSetBoolArg(const std::string &arg, bool value) override { return gArgs.SoftSetBoolArg(arg, value); }
        bool readConfigFiles(std::string &error) override {
            if (!gArgs.ReadConfigFiles(error)) {
                return false;
            }
            gArgs.ForceSetArg("-disablewallet", "1");
            return true;
        }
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
        bool appInitMain(Config &, RPCServer &, HTTPRPCRequestProcessor &) override {
            if (!OpenLog()) {
                return false;
            }
            LogPrintf("Running Knuth %s from %s\n", m_library.version(), m_library.path);
            RaiseFileDescriptorLimit(FILE_DESCRIPTORS);

            const auto node = CreateNode();
            if (!node) {
                return false;
            }
            uiInterface.InitMessage(_("Starting Knuth..."));
            std::string error;
            if (!m_library.start(node.get(), &AppendText, &error)) {
                return InitError(strprintf(_("Knuth did not start: %s. See %s."), Trim(error),
                                           (Folder() / "debug.log").string()));
            }
            {
                LOCK(m_mutex);
                m_node = node;
            }
            Poll(*node);
            m_poll_thread = std::thread([this, node] { PollUntilStopped(*node); });
            uiInterface.InitMessage(_("Done loading"));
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
        UniValue executeRpc(Config &, const std::string &command, const UniValue &params,
                            const std::string &) override {
            if (command == "stop") {
                StartShutdown();
                return PACKAGE_NAME " stopping";
            }
            UniValue::Object request;
            request.emplace_back("jsonrpc", "1.0");
            request.emplace_back("id", 0);
            request.emplace_back("method", command);
            request.emplace_back("params", params);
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
        std::vector<std::string> listRpcCommands() override {
            std::vector<std::string> names;
            if (const auto node = GetNode()) {
                m_library.rpc_methods(node.get(), &AppendName, &names);
                names.push_back("stop");
            }
            return names;
        }
        void rpcSetTimerInterfaceIfUnset(RPCTimerInterface *) override {}
        void rpcUnsetTimerInterface(RPCTimerInterface *) override {}
        bool getUnspentOutput(const COutPoint &, Coin &) override { return false; }
        std::string getUserAgent() override { return strprintf("/Knuth:%s/", m_library.version()); }
        fs::path getBlocksDir() override { return Folder() / "chain" / "blocks"; }
        std::string getWalletDir() override { return ""; }
        std::vector<std::string> listWalletDir() override { return {}; }
        std::vector<std::unique_ptr<Wallet>> getWallets() override { return {}; }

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
            return MakeHandler(m_block_tip_changed.connect(fn));
        }
        std::unique_ptr<Handler> handleNotifyHeaderTip(NotifyHeaderTipFn fn) override {
            return MakeHandler(m_header_tip_changed.connect(fn));
        }
        // No wallet and no double spend proofs: these never fire.
        std::unique_ptr<Handler> handleLoadWallet(LoadWalletFn) override {
            return MakeHandler(boost::signals2::connection());
        }
        std::unique_ptr<Handler> handleNotifyTransactionDoubleSpent(NotifyTransactionDoubleSpentFn) override {
            return MakeHandler(boost::signals2::connection());
        }

    private:
        using NodePtr = std::shared_ptr<knuth_bridge>;

        /** Beside the folder BCHN keeps its blocks in, so -blocksdir moves the chain of either. */
        static fs::path Folder() { return GetBlocksDir().parent_path() / "knuth"; }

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

        /** Knuth runs on without its RPC server when the port is taken, and a client would then reach whoever has it. */
        static bool IsPortFree(uint16_t port) {
            const CService address = LookupNumeric("127.0.0.1", port);
            const auto target = address.GetSockAddr();
            SOCKET socket = CreateSocket(address);
            if (!target || socket == INVALID_SOCKET) {
                return false;
            }
            // As a server does: connections that just closed are not in the way.
            const int on = 1;
            setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&on), sizeof(on));
            const bool is_free = bind(socket, reinterpret_cast<const sockaddr *>(&target->first), target->second) == 0;
            CloseSocket(socket);
            return is_free;
        }

        NodePtr CreateNode() {
            knuth::RpcLogin login;
            const bool server = gArgs.GetBoolArg("-server", false);
            if (server) {
                login.port = gArgs.GetArg("-rpcport", BaseParams().RPCPort());
                login.user = gArgs.GetArg("-rpcuser", "");
                login.password = gArgs.GetArg("-rpcpassword", "");
                if (login.password.empty()) {
                    // The cookie of BCHN, at its usual place, so that every client finds it. Shutdown() removes it.
                    std::string cookie;
                    if (!GenerateAuthCookie(&cookie)) {
                        InitError(_("The RPC authentication cookie could not be written."));
                        return nullptr;
                    }
                    const size_t colon = cookie.find(':');
                    login.user = cookie.substr(0, colon);
                    login.password = cookie.substr(colon + 1);
                }
            }

            const fs::path folder = Folder();
            std::string error;
            knuth::Options options;
            try {
                fs::create_directories(folder);
            } catch (const fs::filesystem_error &e) {
                InitError(strprintf(_("The folder %s could not be made: %s"), folder.string(), e.what()));
                return nullptr;
            }
            if (!knuth::MakeOptions(gArgs, Params(), GetStandardPolicy(), folder, server ? &login : nullptr, options,
                                    error)) {
                InitError(error);
                return nullptr;
            }
            for (const std::string &note : options.notes) {
                LogPrintf("%s\n", note);
            }
            SetProxies();

            std::vector<const char *> argv;
            for (const std::string &option : options.options) {
                argv.push_back(option.c_str());
            }
            NodePtr node(m_library.create(argv.size(), argv.data(), &AppendText, &error), m_library.destroy);
            if (!node) {
                InitError(strprintf(_("Knuth refused its settings: %s"), Trim(error)));
                return nullptr;
            }
            if (server && !IsPortFree(login.port)) {
                InitError(strprintf(_("The RPC port %d is in use. Another node may be running."), login.port));
                return nullptr;
            }
            return node;
        }

        NodePtr GetNode() const {
            LOCK(m_mutex);
            return m_node;
        }

        /** Safe to call at any time and more than once, but not from the poll thread. */
        void StopNode() {
            NodePtr node;
            {
                LOCK(m_mutex);
                node.swap(m_node);
            }
            m_stopping = true;
            if (m_poll_thread.joinable()) {
                m_poll_thread.join();
            }
            if (node) {
                uiInterface.InitMessage(_("Stopping Knuth..."));
                m_library.stop(node.get());
                LogPrintf("Knuth stopped\n");
            }
        }

        void PollUntilStopped(knuth_bridge &node) {
            util::ThreadRename("knuth-poll");
            while (!m_stopping) {
                if (m_library.wait_ended(&node, POLL_MILLISECONDS)) {
                    if (!m_stopping && !ShutdownRequested()) {
                        LogPrintf("Knuth ended by itself\n");
                        uiInterface.ThreadSafeMessageBox(
                            strprintf(_("Knuth stopped because of an error. See %s."),
                                      (Folder() / "debug.log").string()),
                            "", CClientUIInterface::MSG_ERROR);
                        StartShutdown();
                    }
                    return;
                }
                Poll(node);
            }
        }

        void Poll(knuth_bridge &node) {
            knuth_bridge_status status;
            std::vector<Peer> peers;
            if (!m_library.get_status(&node, &status) || !m_library.get_peers(&node, &AppendPeer, &peers)) {
                return;
            }
            knuth_bridge_status previous;
            {
                LOCK(m_mutex);
                previous = m_status;
                m_status = status;
                UpdatePeers(std::move(peers));
            }
            // Outside the lock: a listener may ask for more.
            const bool downloading = !status.synchronized;
            const double progress = Progress(status);
            if (!std::equal(std::begin(status.header_hash), std::end(status.header_hash), previous.header_hash)) {
                m_header_tip_changed(downloading, status.header_height, status.header_time,
                                     ToBlockHash(status.header_hash), progress);
            }
            if (!std::equal(std::begin(status.block_hash), std::end(status.block_hash), previous.block_hash) ||
                status.synchronized != previous.synchronized) {
                m_block_tip_changed(downloading, status.block_height, status.block_time,
                                    ToBlockHash(status.block_hash), progress);
            }
            if (status.connections != previous.connections) {
                uiInterface.NotifyNumConnectionsChanged(status.connections);
            }
        }

        /** Keep the number each peer was given, and the bytes of those that left. */
        void UpdatePeers(std::vector<Peer> &&peers) EXCLUSIVE_LOCKS_REQUIRED(m_mutex) {
            std::map<uint64_t, const Peer *> known;
            for (const Peer &peer : m_peers) {
                known.emplace(peer.info.id, &peer);
            }
            for (Peer &peer : peers) {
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
            m_peers = std::move(peers);
        }

        bool Disconnect(const std::vector<uint64_t> &ids) {
            const auto node = GetNode();
            bool found = false;
            for (const uint64_t id : ids) {
                found |= node && m_library.disconnect(node.get(), id);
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

        const knuth::Library &m_library;
        NodeContext m_context;
        std::thread m_poll_thread;
        std::atomic<bool> m_stopping{false};

        mutable Mutex m_mutex;
        NodePtr m_node GUARDED_BY(m_mutex);
        knuth_bridge_status m_status GUARDED_BY(m_mutex){};
        std::vector<Peer> m_peers GUARDED_BY(m_mutex);
        NodeId m_next_peer_id GUARDED_BY(m_mutex){0};
        int64_t m_closed_bytes_received GUARDED_BY(m_mutex){0};
        int64_t m_closed_bytes_sent GUARDED_BY(m_mutex){0};

        boost::signals2::signal<void(bool, int, int64_t, BlockHash, double)> m_block_tip_changed;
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
