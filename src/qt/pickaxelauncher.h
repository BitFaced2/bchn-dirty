// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#pragma once

#include <QList>
#include <QObject>
#include <QPair>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace interfaces {
class Node;
}

class QProgressDialog;
class QWidget;

/**
 * The environment that makes a P2Pool started by Pickaxe follow this node's
 * Tor-only rule (contracts C2): PICKAXE_P2POOL_ONLYNET=onion and
 * PICKAXE_TOR_CONTROL (torcontrol, or 127.0.0.1:9051 when empty), plus
 * PICKAXE_TOR_PASSWORD when torpassword is not empty. Nothing unless every
 * -onlynet entry is Tor.
 */
QList<QPair<QString, QString>> TorEnvironment(const std::vector<std::string> &onlynet,
                                              const std::string &torcontrol,
                                              const std::string &torpassword);

/**
 * The MINE button: starts Pickaxe Miner by CyberAshven
 * (https://github.com/CyberAshven/pickaxe-miner) against this node.
 *
 * The first click asks, then downloads the Pickaxe release pinned in
 * pickaxelauncher.cpp for this platform into <datadir>/pickaxe with the
 * system curl (Qt here has no HTTPS), through the SOCKS5 proxy this node
 * uses, if any. The archive must match the size and SHA-256 pinned for it
 * before it is unpacked; then its window starts. Later clicks start the
 * installed copy. Pickaxe updates itself from its own releases, checking the
 * Sigstore signature of each, so this only installs the first copy.
 *
 * Pickaxe always mines on this node: it is started with this node's RPC
 * login (cookie or rpcuser and rpcpassword), ZMQ block notices, network and
 * proxy, and takes CashToken jobs from the node rather than from a Fulcrum
 * server. The first time, the miner chooses to be paid to a new address of
 * the open wallet or to type one in Pickaxe. Pickaxe starts the profile it
 * last started, so after its first Start each click mines at once.
 *
 * Pickaxe is a separate program (AGPL-3.0). Nothing here links it.
 */
class PickaxeLauncher : public QObject {
    Q_OBJECT

public:
    /** The open wallet's name, or nothing when no wallet is open. */
    using WalletName = std::function<std::optional<QString>()>;

    PickaxeLauncher(QWidget *parent, interfaces::Node &node,
                    WalletName walletName);

    /** Start the installed Pickaxe, or offer to install it first. */
    void start();

    /**
     * The arguments that point Pickaxe at this node: --network, --node-rpc,
     * --node-zmq, --source node and, unless the miner types the payout in
     * Pickaxe, --address. False when the miner cancels the payout question.
     */
    bool nodeArguments(QStringList &out);
    /**
     * Pickaxe's environment: this node's RPC login, its proxy, the host fee
     * and the Tor variables of TorEnvironment(). Nothing when the node
     * reaches the network only through Tor and has no proxy for it.
     */
    std::optional<QProcessEnvironment> environment() const;
    /**
     * Runs then with the installed executable, at once when Pickaxe is
     * installed, else after the miner agrees and the pinned release is
     * downloaded and unpacked. then does not run when the miner cancels, the
     * install fails or this node cannot run Pickaxe (the reason is shown).
     */
    void ensureInstalled(std::function<void(const QString &executable)> then);
    /** The installed pickaxe-gui, or empty when Pickaxe is not installed. */
    QString installedExecutable() const;
    /**
     * The payout for Pickaxe's first profile, asked once per network and
     * kept: empty when the miner types it in Pickaxe or no wallet is open.
     * False when the miner cancels.
     */
    bool payoutAddress(QString &out);
    /** "mainnet" or "chipnet", or empty: Pickaxe mines on those only. */
    static QString network();

private:
    QString installDir() const;
    std::optional<QString> proxyUrl() const;
    void download(const QString &proxy);
    void unpack(const QString &download);
    void launch(const QString &executable);
    bool arguments(QStringList &out);
    QString blockNotices();
    void fail(const QString &message);
    void finish();

    QWidget *m_parent;
    interfaces::Node &m_node;
    WalletName m_walletName;
    QProgressDialog *m_progress{nullptr};
    bool m_busy{false};
    /** What runs once the install that is under way ends well. */
    std::vector<std::function<void(const QString &)>> m_installed;
};
