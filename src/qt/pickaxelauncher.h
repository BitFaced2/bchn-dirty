// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QObject>
#include <QString>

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
 * Pickaxe is a separate program (AGPL-3.0). Nothing here links it.
 */
class PickaxeLauncher : public QObject {
    Q_OBJECT

public:
    explicit PickaxeLauncher(QWidget *parent);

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
    void fail(const QString &message);
    void finish();
    QNetworkReply *get(const QString &url, qint64 maxBytes);
    bool succeeded(QNetworkReply *reply);

    QWidget *m_parent;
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
