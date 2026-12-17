// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace interfaces {
class Node;
}

class QProgressDialog;
class QWidget;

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

private:
    QString installDir() const;
    QString installedExecutable() const;
    std::optional<QString> proxyUrl() const;
    void download(const QString &proxy);
    void unpack(const QString &download);
    void launch(const QString &executable);
    bool arguments(QStringList &out);
    QString blockNotices();
    bool payoutAddress(QString &out);
    void fail(const QString &message);
    void finish();

    QWidget *m_parent;
    interfaces::Node &m_node;
    WalletName m_walletName;
    QProgressDialog *m_progress{nullptr};
    bool m_busy{false};
};
