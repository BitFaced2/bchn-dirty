// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace interfaces {
class Node;
}

class QNetworkAccessManager;
class QNetworkReply;
class QProgressDialog;
class QWidget;

/**
 * The MINE button: starts Pickaxe Miner by CyberAshven
 * (https://github.com/CyberAshven/pickaxe-miner) against this node.
 *
 * The first click asks, then downloads Pickaxe's latest release for this
 * platform into <datadir>/pickaxe, checks its SHA-256 against the release's
 * SHA256SUMS.txt (and GitHub's own digest of the file), unpacks it and starts
 * its window. Later clicks start the installed copy. Pickaxe updates itself
 * from its own releases, so this only installs the first copy.
 *
 * Pickaxe always mines on this node: it is started with this node's RPC,
 * cookie, ZMQ block notices and network, and takes CashToken jobs from the
 * node rather than from a Fulcrum server. The first time, the miner chooses
 * to be paid to a new address of the open wallet or to type one in Pickaxe.
 * Pickaxe starts the profile it last started, so after its first Start each
 * click mines at once.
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
    void fetchRelease();
    void fetchChecksums(const QString &sumsUrl);
    void fetchArchive();
    void unpack();
    void launch(const QString &executable);
    bool arguments(QStringList &out);
    QString blockNotices();
    bool payoutAddress(QString &out);
    void fail(const QString &message);
    void finish();
    QNetworkReply *get(const QString &url, qint64 maxBytes);
    bool succeeded(QNetworkReply *reply);

    QWidget *m_parent;
    interfaces::Node &m_node;
    WalletName m_walletName;
    QNetworkAccessManager *m_network;
    QProgressDialog *m_progress{nullptr};
    bool m_busy{false};

    QString m_tag;
    QString m_assetName;
    QString m_assetUrl;
    qint64 m_assetSize{0};
    QByteArray m_githubDigest;
    QByteArray m_expectedSha256;
    QFile m_archive;
    qint64 m_received{0};
    QString m_abortReason;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
};
