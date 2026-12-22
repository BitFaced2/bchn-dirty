// Copyright (c) 2026 The Bitcoin Cash Node developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Not part of the BCHN build: contrib/knuth compiles this file against a pinned
// Knuth release, with the compiler and libraries Knuth asks for.

#include <knuth/bridge.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <asio/as_tuple.hpp>
#include <asio/co_spawn.hpp>
#include <asio/detached.hpp>
#include <asio/strand.hpp>
#include <asio/use_awaitable.hpp>
#include <asio/use_future.hpp>

#include <kth/domain/version.hpp>
#include <kth/node.hpp>
#include <kth/node/executor/executor.hpp>
#include <kth/node/mining/job_store.hpp>
#include <kth/node/mining/work_changes.hpp>
#include <kth/node/parser.hpp>
#include <kth/node/rpc/dispatch.hpp>

#include <spdlog/spdlog.h>

namespace {

using namespace std::chrono_literals;

// How often a call that waits for the node looks whether the node stops.
constexpr auto STOP_CHECK_INTERVAL = 50ms;

void Tell(knuth_bridge_text_fn fn, void *context, std::string_view text) {
    if (fn) {
        fn(context, text.data(), text.size());
    }
}

void Give(knuth_bridge_data_fn fn, void *context, kth::data_chunk const &data) {
    fn(context, data.data(), data.size());
}

// The bytes of an object of Knuth, as nodes send it to each other.
template <typename Object, typename... Format>
kth::data_chunk ToBytes(Object const &object, Format... format) {
    kth::data_chunk bytes(object.serialized_size(format...));
    kth::byte_writer writer(bytes);
    if (!object.to_data(writer, format...)) {
        bytes.clear();
    }
    return bytes;
}

kth::hash_digest ToHash(uint8_t const *bytes) {
    kth::hash_digest hash;
    std::copy_n(bytes, hash.size(), hash.begin());
    return hash;
}

void CopyHash(kth::hash_digest const &hash, uint8_t (&out)[32]) {
    static_assert(sizeof(hash) == sizeof(out));
    std::copy(hash.begin(), hash.end(), out);
}

// Whether the help of Knuth lists an option. Its parser passes over those it
// does not know, and a setting must not get lost that way: the proxy, say.
bool IsKnown(std::string_view help, std::string_view option) {
    for (auto at = help.find(option); at != std::string_view::npos; at = help.find(option, at + 1)) {
        auto const after = at + option.size();
        if (after == help.size() || std::string_view(" ,\n[").contains(help[after])) {
            return true;
        }
    }
    return false;
}

} // namespace

struct knuth_bridge {
    explicit knuth_bridge(kth::node::configuration const &config)
        : executor(config, /* stdout_enabled= */ false), jobs(config.rpc.gbt_cache_size, config.rpc.gbt_store_time) {
        kth::node::rpc::register_builtin_methods(dispatcher);
    }

    // Counts the calls that use the node, so that stop() can wait for them:
    // the node must not go away under a call, and no call may keep the last
    // reference to it.
    class Call {
    public:
        explicit Call(knuth_bridge &bridge_) : bridge(bridge_) {
            std::lock_guard lock(bridge.mutex);
            if (bridge.running) {
                node = bridge.executor.node();
            }
            if (node) {
                ++bridge.calls;
            }
        }
        ~Call() {
            if (node) {
                node.reset();
                {
                    std::lock_guard lock(bridge.mutex);
                    --bridge.calls;
                }
                bridge.calls_changed.notify_all();
            }
        }
        Call(Call const &) = delete;
        Call &operator=(Call const &) = delete;

        explicit operator bool() const { return node != nullptr; }
        kth::node::full_node &operator*() const { return *node; }

        // Run a coroutine on the threads of the node and wait for its result.
        // Nothing when the node stops first. The coroutine may outlive this
        // call then, so it must own what it uses, except for the bridge and
        // the node: those stay until its threads are gone.
        template <typename T>
        std::optional<T> Wait(::asio::awaitable<T> awaitable) const {
            return Wait(node->network().thread_pool().get_executor(), std::move(awaitable));
        }
        template <typename Executor, typename T>
        std::optional<T> Wait(Executor const &executor, ::asio::awaitable<T> awaitable) const {
            auto future = ::asio::co_spawn(executor, std::move(awaitable), ::asio::use_future);
            while (future.wait_for(STOP_CHECK_INTERVAL) != std::future_status::ready) {
                std::lock_guard lock(bridge.mutex);
                if (!bridge.running) {
                    return std::nullopt;
                }
            }
            return future.get();
        }

    private:
        knuth_bridge &bridge;
        kth::node::full_node::ptr node;
    };

    // Wake the requests that wait for new work, a held getblocktemplate, on
    // each new block and each new transaction. The bell belongs to the strand.
    void WatchWork() {
        auto const node = executor.node();
        auto &chain = node->chain();
        strand.emplace(::asio::make_strand(::asio::any_io_executor(node->network().thread_pool().get_executor())));
        views = chain.subscribe_chain_view();
        transactions = chain.subscribe_transaction();
        ::asio::co_spawn(*strand, RingOn(views), ::asio::detached);
        ::asio::co_spawn(*strand, RingOn(transactions), ::asio::detached);
    }

    template <typename Channel>
    ::asio::awaitable<void> RingOn(Channel channel) {
        while (channel) {
            auto const received = co_await channel->async_receive(::asio::as_tuple(::asio::use_awaitable));
            if (std::get<0>(received)) {
                co_return;
            }
            bell.ring();
        }
    }

    void Stop() {
        {
            std::unique_lock lock(mutex);
            running = false;
            calls_changed.wait(lock, [this] { return calls == 0; });
        }
        if (auto const node = executor.node(); node && strand) {
            node->chain().unsubscribe_chain_view(views);
            node->chain().unsubscribe_transaction(transactions);
        }
        // They belong to the threads of the node, which end with it.
        transactions.reset();
        views.reset();
        strand.reset();
        executor.stop();
    }

    kth::node::executor executor;
    kth::node::rpc::dispatcher dispatcher;
    kth::node::mining::job_store jobs;
    kth::node::mining::work_bell bell;
    // The requests run on it, as on the one thread of Knuth's own RPC server.
    std::optional<::asio::strand<::asio::any_io_executor>> strand;
    kth::blockchain::block_chain::view_channel_ptr views;
    kth::blockchain::block_chain::transaction_channel_ptr transactions;

    std::mutex mutex;
    std::condition_variable calls_changed;
    bool running{false};
    int calls{0};
    std::chrono::steady_clock::time_point started;
};

namespace {

::asio::awaitable<std::string> AnswerRequest(knuth_bridge &bridge, kth::node::full_node &node, std::string request) {
    // No connection to watch: a request that waits for work ends when it has
    // some, or when the node stops.
    kth::node::rpc::method_context context{node.chain(), bridge.jobs, &node.network(), bridge.started, &bridge.bell};
    co_return co_await bridge.dispatcher.handle(context, request);
}

::asio::awaitable<bool> DisconnectPeer(kth::node::full_node &node, uint64_t id) {
    auto const peer = co_await node.network().peers().find_by_nonce(id);
    if (!peer) {
        co_return false;
    }
    peer->stop();
    co_return true;
}

// Knuth hands a transaction only to the peers it was announced to. Which those
// are is kept with each peer, on the strand of that peer.
::asio::awaitable<void> AnnounceTo(kth::network::peer_session::ptr peer, kth::domain::message::inventory message) {
    auto const version = peer->peer_version();
    auto &known = peer->tx_inventory();
    if (peer->stopped() || !version || !(version->relay() || known.relay_requested())) {
        co_return;
    }
    for (auto const &item : message.inventories()) {
        known.add_announced(item.hash());
    }
    (void)co_await peer->send(message);
}

::asio::awaitable<bool> AnnounceTransaction(kth::node::full_node &node, kth::hash_digest hash) {
    using kth::domain::message::inventory;
    auto const message = inventory::create(kth::hash_list{hash}, inventory::type_id::transaction);
    if (!message) {
        co_return false;
    }
    auto const peers = co_await node.network().peers().all();
    for (auto const &peer : peers) {
        co_await ::asio::co_spawn(peer->get_executor(), AnnounceTo(peer, *message), ::asio::use_awaitable);
    }
    co_return true;
}

} // namespace

uint32_t knuth_bridge_abi(void) {
    return KNUTH_BRIDGE_ABI;
}

const char *knuth_bridge_version(void) {
    // A string literal, so it ends with a zero.
    return kth::version.data();
}

knuth_bridge *knuth_bridge_create(int argc, const char *const argv[], knuth_bridge_text_fn on_error, void *context) {
    try {
        std::vector<const char *> args{"knuth"};
        args.insert(args.end(), argv, argv + argc);

        kth::node::parser parser(kth::domain::config::network::mainnet);
        auto const help = parser.help_text("knuth");
        for (int i = 0; i < argc; ++i) {
            std::string_view const arg(argv[i]);
            auto const option = arg.substr(0, arg.find('='));
            if (!option.starts_with("--") || !IsKnown(help, option)) {
                Tell(on_error, context, std::string("Knuth has no option ").append(option));
                return nullptr;
            }
        }

        std::ostringstream error;
        if (!parser.parse(int(args.size()), args.data(), error)) {
            Tell(on_error, context, error.str());
            return nullptr;
        }
        auto bridge = std::make_unique<knuth_bridge>(parser.configured);
        if (!parser.configured.network.verbose) {
            // Knuth writes its debug lines to the file as well, gigabytes of
            // them during the first download.
            spdlog::set_level(spdlog::level::info);
        }
        return bridge.release();
    } catch (std::exception const &e) {
        Tell(on_error, context, e.what());
    } catch (...) {
        Tell(on_error, context, "unknown error");
    }
    return nullptr;
}

int knuth_bridge_start(knuth_bridge *node, knuth_bridge_text_fn on_error, void *context) {
    try {
        node->executor.initialize_output("", kth::database::db_mode_type::blocks);
        node->started = std::chrono::steady_clock::now();
        if (auto const ec = node->executor.start(); ec != kth::error::success) {
            Tell(on_error, context, ec.message());
            return 0;
        }
        node->WatchWork();
        std::lock_guard lock(node->mutex);
        node->running = true;
        return 1;
    } catch (std::exception const &e) {
        Tell(on_error, context, e.what());
    } catch (...) {
        Tell(on_error, context, "unknown error");
    }
    return 0;
}

int knuth_bridge_wait_ended(knuth_bridge *node, uint32_t milliseconds) {
    try {
        return node->executor.wait_for_run_completion(std::chrono::milliseconds(milliseconds));
    } catch (...) {
        return 1;
    }
}

void knuth_bridge_stop(knuth_bridge *node) {
    try {
        node->Stop();
    } catch (...) {
        // Destroying the node finishes what was left.
    }
}

void knuth_bridge_destroy(knuth_bridge *node) {
    if (node) {
        knuth_bridge_stop(node);
        delete node;
    }
}

int knuth_bridge_get_status(knuth_bridge *bridge, knuth_bridge_status *status) {
    try {
        knuth_bridge::Call const node(*bridge);
        if (!node) {
            return 0;
        }
        auto const &chain = (*node).chain();
        auto const view = chain.chain_view();
        auto const &headers = chain.headers();
        auto const header_height = headers.active_tip_height();
        if (!view || header_height < 0) {
            return 0;
        }
        // The time of the connected tip comes from its header: the view holds
        // the state for the block after it.
        auto const block_index = headers.find(view->tip_hash);
        auto const header_index = headers.active_at(header_height);
        if (block_index == headers.null_index || header_index == headers.null_index) {
            return 0;
        }

        knuth_bridge_status out{};
        out.block_height = int64_t(view->connected_tip_height);
        out.block_time = headers.get_timestamp(block_index);
        CopyHash(view->tip_hash, out.block_hash);
        out.header_height = header_height;
        out.header_time = headers.get_timestamp(header_index);
        CopyHash(headers.get_hash(header_index), out.header_hash);
        out.synchronized = chain.synchronization(*view, header_height).synchronized();
        out.connections = uint32_t((*node).network().connection_count());
        auto const mempool = chain.get_mempool_info();
        out.mempool_transactions = mempool.size;
        out.mempool_bytes = mempool.bytes;
        *status = out;
        return 1;
    } catch (...) {
        return 0;
    }
}

int knuth_bridge_get_peers(knuth_bridge *bridge, knuth_bridge_peer_fn fn, void *context) {
    try {
        knuth_bridge::Call const node(*bridge);
        if (!node) {
            return 0;
        }
        auto const peers = node.Wait((*node).network().peers().all());
        if (!peers) {
            return 0;
        }
        auto const now = std::chrono::steady_clock::now();
        for (auto const &peer : *peers) {
            auto const version = peer->peer_version();
            if (!version) {
                continue;
            }
            auto const address = peer->destination().to_string();
            auto const agent = version->user_agent();
            knuth_bridge_peer out{};
            out.id = peer->nonce();
            out.address = address.c_str();
            out.user_agent = agent.c_str();
            out.services = version->services();
            out.version = version->value();
            out.start_height = version->start_height();
            out.inbound = peer->is_inbound();
            out.relays_transactions = version->relay();
            out.bytes_received = peer->bytes_received();
            out.bytes_sent = peer->bytes_sent();
            out.ping_milliseconds = peer->ping_latency_ms();
            out.connected_seconds =
                uint64_t(std::chrono::duration_cast<std::chrono::seconds>(now - peer->connection_time()).count());
            fn(context, &out);
        }
        return 1;
    } catch (...) {
        return 0;
    }
}

int knuth_bridge_disconnect(knuth_bridge *bridge, uint64_t peer) {
    try {
        knuth_bridge::Call const node(*bridge);
        return node && node.Wait(DisconnectPeer(*node, peer)).value_or(false);
    } catch (...) {
        return 0;
    }
}

int knuth_bridge_rpc(knuth_bridge *bridge, const char *request, size_t size, knuth_bridge_text_fn on_response,
                     void *context) {
    try {
        knuth_bridge::Call const node(*bridge);
        if (!node) {
            return 0;
        }
        auto const response = node.Wait(*bridge->strand, AnswerRequest(*bridge, *node, std::string(request, size)));
        if (!response) {
            return 0;
        }
        Tell(on_response, context, *response);
        return 1;
    } catch (...) {
        return 0;
    }
}

void knuth_bridge_rpc_methods(knuth_bridge *bridge, knuth_bridge_text_fn fn, void *context) {
    try {
        for (auto const &name : bridge->dispatcher.methods()) {
            Tell(fn, context, name);
        }
    } catch (...) {
        // The methods named so far are still methods.
    }
}

int knuth_bridge_get_headers(knuth_bridge *bridge, int64_t first, uint32_t count, knuth_bridge_data_fn fn,
                             void *context) {
    try {
        knuth_bridge::Call const node(*bridge);
        if (!node || first < 0) {
            return 0;
        }
        auto const &chain = (*node).chain();
        auto const &headers = chain.headers();
        auto const view = chain.chain_view();
        if (!view) {
            return 0;
        }
        auto const end = std::min(first + int64_t(count), int64_t(view->connected_tip_height) + 1);
        if (first >= end) {
            return 1;
        }
        // Down from the connected tip: the best headers can be on another
        // branch, whose blocks are still to come.
        auto const last = headers.get_ancestor(headers.find(view->tip_hash), int32_t(end - 1));
        std::vector<kth::database::header_index::index_t> wanted;
        wanted.reserve(size_t(end - first));
        headers.traverse_back(last, size_t(end - first), [&wanted](auto index) {
            wanted.push_back(index);
        });
        if (wanted.size() != size_t(end - first)) {
            return 0;
        }
        std::ranges::reverse(wanted);
        for (auto const index : wanted) {
            Give(fn, context, ToBytes(headers.get_header(index), true));
        }
        return 1;
    } catch (...) {
        return 0;
    }
}

int knuth_bridge_get_block(knuth_bridge *bridge, const uint8_t hash[32], knuth_bridge_data_fn fn, void *context) {
    try {
        knuth_bridge::Call const node(*bridge);
        if (!node) {
            return 0;
        }
        auto const &chain = (*node).chain();
        auto const &headers = chain.headers();
        auto const wanted = ToHash(hash);
        auto const index = headers.find(wanted);
        if (index == headers.null_index) {
            return 0;
        }
        auto const height = headers.get_height(index);
        if (headers.active_at(height) == index) {
            // As it is stored. The caller checks the hash: the chain may have
            // changed since the line above.
            if (auto const raw = chain.fetch_blocks_raw(uint32_t(height), uint32_t(height)); raw && !raw->empty()) {
                Give(fn, context, raw->front());
                return 1;
            }
            return 0;
        }
        auto const block = node.Wait(chain.fetch_block(wanted));
        if (!block || !*block) {
            return 0;
        }
        Give(fn, context, ToBytes<kth::domain::chain::block>(*(*block)->first));
        return 1;
    } catch (...) {
        return 0;
    }
}

int knuth_bridge_get_transactions(knuth_bridge *bridge, uint64_t after, uint32_t limit, knuth_bridge_data_fn fn,
                                  void *context, uint64_t *last) {
    try {
        knuth_bridge::Call const node(*bridge);
        if (!node) {
            return 0;
        }
        auto &chain = (*node).chain();
        bool const all = after == KNUTH_BRIDGE_ALL_TRANSACTIONS;
        auto const admitted =
            node.Wait(all ? chain.mempool_snapshot() : chain.mempool_admitted_after(after, limit));
        if (!admitted) {
            return 0;
        }
        for (auto const &entry : admitted->entries) {
            Give(fn, context, ToBytes(*entry.tx, true));
        }
        // A full answer may have left some out: go on after its last one.
        *last = !all && admitted->entries.size() >= limit ? admitted->entries.back().entry_id : admitted->last;
        return 1;
    } catch (...) {
        return 0;
    }
}

int knuth_bridge_has_transaction(knuth_bridge *bridge, const uint8_t hash[32]) {
    try {
        knuth_bridge::Call const node(*bridge);
        return node && (*node).chain().get_mempool_transaction(ToHash(hash)).has_value();
    } catch (...) {
        return 0;
    }
}

int knuth_bridge_announce_transaction(knuth_bridge *bridge, const uint8_t hash[32]) {
    try {
        knuth_bridge::Call const node(*bridge);
        return node && node.Wait(AnnounceTransaction(*node, ToHash(hash))).value_or(false);
    } catch (...) {
        return 0;
    }
}

int knuth_bridge_get_double_spend_proofs(knuth_bridge *bridge, knuth_bridge_proof_fn fn, void *context) {
    try {
        knuth_bridge::Call const node(*bridge);
        if (!node) {
            return 0;
        }
        auto const proofs = node.Wait((*node).chain().fetch_ds_proofs());
        if (!proofs || !*proofs) {
            return 0;
        }
        auto const &pool = (*node).chain().mempool_ref();
        for (auto const &proof : **proofs) {
            auto const transaction = pool.spender({proof->out_point().hash(), proof->out_point().index()});
            if (!transaction) {
                continue;
            }
            auto const bytes = ToBytes(*proof, 0);
            fn(context, transaction->data(), bytes.data(), bytes.size());
        }
        return 1;
    } catch (...) {
        return 0;
    }
}
