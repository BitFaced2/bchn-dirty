// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#include <qt/pickaxelauncher.h>

#include <cashaddrenc.h>
#include <chainparams.h>
#include <config.h>
#include <fs.h>
#include <interfaces/node.h>
#include <key_io.h>
#include <qt/guiutil.h>
#include <univalue.h>
#include <util/system.h>

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QStringList>
#include <QUrl>
#include <QWidget>

namespace {

// BCHN Dirty's host fee: a share of the mining Pickaxe does when it is started
// from here, paid on-chain to HOST_ADDRESS in the blocks and claims it wins.
// It comes out of the miner's share, never out of Pickaxe's donation, and
// Pickaxe shows it in its Advanced settings. An empty address means no fee.
// The fee is a percent of the work, at most 10, with up to two decimals.
const char *const HOST_ADDRESS = "";
const char *const HOST_FEE_PERCENT = "2";

const char *const RELEASES_LATEST =
    "https://api.github.com/repos/CyberAshven/pickaxe-miner/releases/latest";
const char *const PROJECT_URL = "https://github.com/CyberAshven/pickaxe-miner";

constexpr qint64 MAX_ARCHIVE_BYTES = 512LL * 1024 * 1024;
constexpr qint64 MAX_RELEASE_JSON_BYTES = 4LL * 1024 * 1024;
constexpr qint64 MAX_SUMS_BYTES = 64LL * 1024;
constexpr int TRANSFER_TIMEOUT_MS = 30000;

// Release downloads come only from GitHub, over https.
bool AllowedUrl(const QUrl &url) {
    static const QStringList hosts{
        QStringLiteral("api.github.com"), QStringLiteral("github.com"),
        QStringLiteral("objects.githubusercontent.com"),
        QStringLiteral("release-assets.githubusercontent.com")};
    return url.scheme() == QLatin1String("https") &&
           hosts.contains(url.host().toLower());
}

// The end of this platform's archive name in a Pickaxe release, such as
// "linux-x86_64.tar.gz". Empty where Pickaxe publishes no build.
QString ArchiveSuffix() {
#if defined(Q_OS_WIN)
#if defined(Q_PROCESSOR_ARM_64)
    return QStringLiteral("windows-arm64.zip");
#elif defined(Q_PROCESSOR_X86_64)
    return QStringLiteral("windows-x86_64.zip");
#else
    return QString();
#endif
#elif defined(Q_OS_MAC)
#if defined(Q_PROCESSOR_ARM_64)
    return QStringLiteral("macos-arm64.tar.gz");
#else
    return QString();
#endif
#elif defined(Q_OS_LINUX)
#if defined(Q_PROCESSOR_ARM_64)
    return QStringLiteral("linux-arm64.tar.gz");
#elif defined(Q_PROCESSOR_X86_64)
    return QStringLiteral("linux-x86_64.tar.gz");
#else
    return QString();
#endif
#else
    return QString();
#endif
}

QString ExecutableName() {
#if defined(Q_OS_WIN)
    return QStringLiteral("pickaxe-gui.exe");
#else
    return QStringLiteral("pickaxe-gui");
#endif
}

// The network Pickaxe calls this node's, or empty: Pickaxe mines on mainnet
// and Chipnet only.
QString PickaxeNetwork() {
    const std::string &id = Params().NetworkIDString();
    if (id == CBaseChainParams::MAIN) {
        return QStringLiteral("mainnet");
    }
    if (id == CBaseChainParams::CHIPNET) {
        return QStringLiteral("chipnet");
    }
    return QString();
}

// Where Pickaxe reaches a ZMQ address this node binds: an address that
// binds every interface is reached on loopback.
QString ZmqForPickaxe(const QString &address) {
    for (const char *any : {"tcp://*:", "tcp://0.0.0.0:", "tcp://[::]:"}) {
        const QString prefix = QString::fromLatin1(any);
        if (address.startsWith(prefix)) {
            return QStringLiteral("tcp://127.0.0.1:") + address.mid(prefix.size());
        }
    }
    return address;
}

// Where the choice of payout is kept. QSettings are per network here.
const char *const PAYOUT_KEY = "pickaxe/payout";
// Kept as the choice when the miner types an address in Pickaxe.
const char *const PAYOUT_OWN = "own";

bool IsSha256Hex(const QByteArray &hex) {
    if (hex.size() != 64) {
        return false;
    }
    for (const char c : hex) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

bool IsSafeTag(const QString &tag) {
    const QLatin1String prefix("pickaxe-miner-v");
    if (!tag.startsWith(prefix) || tag.contains(QLatin1String(".."))) {
        return false;
    }
    const QString suffix = tag.mid(prefix.size());
    if (suffix.isEmpty()) {
        return false;
    }
    for (const QChar ch : suffix) {
        const ushort u = ch.unicode();
        if (!((u >= '0' && u <= '9') || (u >= 'a' && u <= 'z') ||
              (u >= 'A' && u <= 'Z') || u == '.' || u == '-' || u == '_')) {
            return false;
        }
    }
    return true;
}

// Finds ExecutableName() under root, skipping hidden/internal dot folders
// such as Pickaxe's .pickaxe-old-<time> swap backups (which Windows does
// not mark with FILE_ATTRIBUTE_HIDDEN). Picks the shallowest match.
QString FindExecutable(const QString &root) {
    const QDir rootDir(root);
    QString best;
    int bestDepth = -1;
    QDirIterator it(root, {ExecutableName()}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString rel = rootDir.relativeFilePath(path);
        const QStringList parts = rel.split(QLatin1Char('/'));
        bool dotComponent = false;
        for (const QString &part : parts) {
            if (part.startsWith(QLatin1Char('.'))) {
                dotComponent = true;
                break;
            }
        }
        if (dotComponent) {
            continue;
        }
        const int depth = parts.size();
        if (best.isEmpty() || depth < bestDepth ||
            (depth == bestDepth && rel < rootDir.relativeFilePath(best))) {
            best = path;
            bestDepth = depth;
        }
    }
    return best;
}

QString TarProgram() {
#if defined(Q_OS_WIN)
    const QString root =
        qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows"));
    const QString systemTar =
        QDir(root).filePath(QStringLiteral("System32/tar.exe"));
    if (QFileInfo::exists(systemTar)) {
        return systemTar;
    }
#endif
    return QStringLiteral("tar");
}

} // namespace

PickaxeLauncher::PickaxeLauncher(QWidget *parent, interfaces::Node &node,
                                 WalletName walletName)
    : QObject(parent), m_parent(parent), m_node(node),
      m_walletName(std::move(walletName)),
      m_network(new QNetworkAccessManager(this)) {}

QString PickaxeLauncher::installDir() const {
    return GUIUtil::boostPathToQString(GetDataDir(false) / "pickaxe");
}

QString PickaxeLauncher::installedExecutable() const {
    const QString app = QDir(installDir()).filePath(QStringLiteral("app"));
    return FindExecutable(app);
}

void PickaxeLauncher::start() {
    if (m_busy) {
        if (m_progress) {
            m_progress->raise();
        }
        return;
    }
    if (PickaxeNetwork().isEmpty()) {
        QMessageBox::information(
            m_parent, tr("MINE"),
            tr("Pickaxe mines on mainnet and Chipnet. This node runs %1.")
                .arg(QString::fromStdString(Params().NetworkIDString())));
        return;
    }
    if (!gArgs.GetBoolArg("-server", false)) {
        QMessageBox::information(
            m_parent, tr("MINE"),
            tr("Pickaxe mines through this node's RPC server, which is off. "
               "Remove server=0 from bitcoin.conf (or the command line) and "
               "restart the node."));
        return;
    }
    const QString executable = installedExecutable();
    if (!executable.isEmpty()) {
        launch(executable);
        return;
    }
    if (ArchiveSuffix().isEmpty()) {
        QMessageBox::information(
            m_parent, tr("MINE"),
            tr("Pickaxe has no build for this platform yet. See %1.")
                .arg(QString::fromLatin1(PROJECT_URL)));
        return;
    }

    QString fee;
    if (*HOST_ADDRESS != '\0') {
        fee = tr("BCHN Dirty takes a host fee of %1% of the mining it starts "
                 "from here, out of the miner's share.")
                  .arg(QString::fromLatin1(HOST_FEE_PERCENT));
    }
    QMessageBox box(m_parent);
    box.setWindowTitle(tr("MINE"));
    box.setIcon(QMessageBox::Question);
    box.setTextFormat(Qt::RichText);
    box.setText(
        tr("<p>MINE starts <b>Pickaxe Miner by CyberAshven</b> "
           "(<a href=\"%1\">%1</a>), a separate program that mines on this "
           "node: BCH with ASICs on your network over Stratum V2 "
           "(translating SV1 miners to SV2), solo or with P2Pool v2, or "
           "CashTokens with this computer's GPUs.</p>"
           "<p>It is not installed yet. Download its latest release from "
           "GitHub into %2? The download is checked against the release's "
           "SHA-256 checksums before anything is unpacked, and Pickaxe keeps "
           "itself up to date after that.</p>"
           "<p>Pickaxe has its own donation, shown in its Advanced settings. "
           "%3</p>")
            .arg(QString::fromLatin1(PROJECT_URL), installDir().toHtmlEscaped(),
                 fee));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Yes);
    if (box.exec() != QMessageBox::Yes) {
        return;
    }

    m_busy = true;
    m_progress = new QProgressDialog(tr("Looking up the latest Pickaxe release..."),
                                     tr("Cancel"), 0, 0, m_parent);
    m_progress->setWindowTitle(tr("MINE"));
    m_progress->setMinimumDuration(0);
    m_progress->setAutoClose(false);
    m_progress->setAutoReset(false);
    m_progress->show();
    fetchRelease();
}

QNetworkReply *PickaxeLauncher::get(const QString &url, qint64 maxBytes) {
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("BCHN-Dirty-MINE"));
    if (QUrl(url).host() == QLatin1String("api.github.com")) {
        request.setRawHeader("Accept", "application/vnd.github+json");
    }
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::UserVerifiedRedirectPolicy);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    request.setTransferTimeout(TRANSFER_TIMEOUT_MS);
#endif
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::redirected, reply, [this, reply](const QUrl &to) {
        if (AllowedUrl(to)) {
            Q_EMIT reply->redirectAllowed();
        } else {
            m_abortReason = tr("GitHub redirected the download to %1, which "
                               "is not a GitHub release host.")
                                .arg(to.host());
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::downloadProgress, reply,
            [this, reply, maxBytes](qint64 received, qint64) {
                if (received > maxBytes) {
                    m_abortReason = tr("The answer from GitHub is larger "
                                       "than expected.");
                    reply->abort();
                }
            });
    if (m_progress) {
        connect(m_progress, &QProgressDialog::canceled, reply,
                &QNetworkReply::abort);
    }
    return reply;
}

bool PickaxeLauncher::succeeded(QNetworkReply *reply) {
    if (m_progress && m_progress->wasCanceled()) {
        finish();
        return false;
    }
    if (!m_abortReason.isEmpty()) {
        fail(m_abortReason);
        return false;
    }
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || status != 200) {
        fail(tr("Downloading from GitHub failed: %1").arg(reply->errorString()));
        return false;
    }
    return true;
}

void PickaxeLauncher::fetchRelease() {
    QNetworkReply *reply =
        get(QString::fromLatin1(RELEASES_LATEST), MAX_RELEASE_JSON_BYTES);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (!succeeded(reply)) {
            return;
        }
        const QJsonObject release =
            QJsonDocument::fromJson(reply->readAll()).object();
        m_tag = release.value(QStringLiteral("tag_name")).toString();
        if (!IsSafeTag(m_tag)) {
            return fail(tr("The latest Pickaxe release has an unexpected tag."));
        }
        // The archive name carries the version, so the checksum line for it
        // belongs to this release only.
        m_assetName = m_tag + QLatin1Char('-') + ArchiveSuffix();
        QString sumsUrl;
        for (const QJsonValue &value :
             release.value(QStringLiteral("assets")).toArray()) {
            const QJsonObject asset = value.toObject();
            const QString name = asset.value(QStringLiteral("name")).toString();
            const QString url =
                asset.value(QStringLiteral("browser_download_url")).toString();
            if (name == m_assetName) {
                m_assetUrl = url;
                m_assetSize = qint64(asset.value(QStringLiteral("size")).toDouble());
                const QString digest =
                    asset.value(QStringLiteral("digest")).toString();
                if (digest.startsWith(QLatin1String("sha256:"))) {
                    m_githubDigest = digest.mid(7).toLower().toLatin1();
                }
            } else if (name == QLatin1String("SHA256SUMS.txt")) {
                sumsUrl = url;
            }
        }
        if (m_assetUrl.isEmpty() || sumsUrl.isEmpty()) {
            return fail(tr("Release %1 has no %2 or no SHA256SUMS.txt.")
                            .arg(m_tag, m_assetName));
        }
        if (!AllowedUrl(QUrl(m_assetUrl)) || !AllowedUrl(QUrl(sumsUrl))) {
            return fail(tr("Release %1 points outside GitHub.").arg(m_tag));
        }
        if (m_assetSize <= 0 || m_assetSize > MAX_ARCHIVE_BYTES) {
            return fail(tr("%1 has an unexpected size.").arg(m_assetName));
        }
        fetchChecksums(sumsUrl);
    });
}

void PickaxeLauncher::fetchChecksums(const QString &sumsUrl) {
    m_progress->setLabelText(tr("Downloading the checksums of %1...").arg(m_tag));
    QNetworkReply *reply = get(sumsUrl, MAX_SUMS_BYTES);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (!succeeded(reply)) {
            return;
        }
        int matches = 0;
        const QList<QByteArray> lines = reply->readAll().split('\n');
        for (const QByteArray &line : lines) {
            const QList<QByteArray> parts = line.simplified().split(' ');
            if (parts.size() != 2) {
                continue;
            }
            QByteArray name = parts[1];
            if (name.startsWith('*')) {
                name.remove(0, 1);
            }
            if (QString::fromUtf8(name) == m_assetName) {
                m_expectedSha256 = parts[0].toLower();
                ++matches;
            }
        }
        if (matches != 1 || !IsSha256Hex(m_expectedSha256)) {
            return fail(tr("SHA256SUMS.txt of %1 has no single checksum for %2.")
                            .arg(m_tag, m_assetName));
        }
        if (!m_githubDigest.isEmpty() && m_githubDigest != m_expectedSha256) {
            return fail(tr("SHA256SUMS.txt and GitHub disagree about the "
                           "checksum of %1.")
                            .arg(m_assetName));
        }
        fetchArchive();
    });
}

void PickaxeLauncher::fetchArchive() {
    if (!QDir().mkpath(installDir())) {
        return fail(tr("Could not create %1.").arg(installDir()));
    }
    m_archive.setFileName(
        QDir(installDir()).filePath(m_assetName + QStringLiteral(".part")));
    if (!m_archive.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return fail(tr("Could not write %1.").arg(m_archive.fileName()));
    }
    m_hash.reset();
    m_received = 0;
    m_progress->setLabelText(tr("Downloading %1...").arg(m_assetName));
    m_progress->setRange(0, 1000);
    m_progress->setValue(0);

    QNetworkReply *reply = get(m_assetUrl, m_assetSize);
    const auto take = [this, reply]() {
        const QByteArray chunk = reply->readAll();
        if (chunk.isEmpty()) {
            return;
        }
        m_received += chunk.size();
        if (m_received > m_assetSize) {
            m_abortReason = tr("%1 is larger than GitHub says.").arg(m_assetName);
            reply->abort();
            return;
        }
        m_hash.addData(chunk);
        if (m_archive.write(chunk) != chunk.size()) {
            m_abortReason = tr("Could not write %1.").arg(m_archive.fileName());
            reply->abort();
        }
    };
    connect(reply, &QNetworkReply::readyRead, this, take);
    connect(reply, &QNetworkReply::downloadProgress, this,
            [this](qint64 received, qint64) {
                if (m_progress) {
                    m_progress->setValue(int(received * 1000 / m_assetSize));
                }
            });
    connect(reply, &QNetworkReply::finished, this, [this, reply, take]() {
        reply->deleteLater();
        take();
        m_archive.close();
        if (!succeeded(reply)) {
            return;
        }
        if (m_received != m_assetSize) {
            return fail(tr("The download of %1 is incomplete.").arg(m_assetName));
        }
        if (m_hash.result().toHex() != m_expectedSha256) {
            return fail(tr("%1 does not match its SHA-256 in SHA256SUMS.txt. "
                           "Nothing was unpacked.")
                            .arg(m_assetName));
        }
        unpack();
    });
}

void PickaxeLauncher::unpack() {
    const QDir base(installDir());
    const QString archive = base.filePath(m_assetName);
    const QString staging = base.filePath(QStringLiteral("staging"));
    QFile::remove(archive);
    if (!QFile::rename(m_archive.fileName(), archive)) {
        return fail(tr("Could not move %1 into place.").arg(m_assetName));
    }
    QDir(staging).removeRecursively();
    if (!QDir().mkpath(staging)) {
        QFile::remove(archive);
        return fail(tr("Could not create %1.").arg(staging));
    }
    m_progress->setLabelText(tr("Unpacking %1...").arg(m_assetName));
    m_progress->setRange(0, 0);

    // tar ships with Linux, macOS and Windows 10 and later, and reads both
    // the .tar.gz and the .zip archives. It refuses absolute paths and ".."
    // in member names by default.
    auto *tar = new QProcess(this);
    tar->setProgram(TarProgram());
    tar->setArguments({QStringLiteral("-xf"), archive, QStringLiteral("-C"),
                       staging});
    connect(m_progress, &QProgressDialog::canceled, tar, &QProcess::kill);
    connect(tar, &QProcess::errorOccurred, this,
            [this, tar, archive, staging](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart) {
                    return;
                }
                tar->deleteLater();
                QFile::remove(archive);
                QDir(staging).removeRecursively();
                fail(tr("Could not run tar to unpack %1.").arg(m_assetName));
            });
    connect(tar, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this,
            [this, tar, archive, staging](int code, QProcess::ExitStatus status) {
                tar->deleteLater();
                QFile::remove(archive);
                if (m_progress && m_progress->wasCanceled()) {
                    QDir(staging).removeRecursively();
                    return finish();
                }
                if (status != QProcess::NormalExit || code != 0) {
                    QDir(staging).removeRecursively();
                    return fail(tr("Unpacking %1 failed: %2")
                                    .arg(m_assetName,
                                         QString::fromLocal8Bit(
                                             tar->readAllStandardError())
                                             .trimmed()));
                }
                if (FindExecutable(staging).isEmpty()) {
                    QDir(staging).removeRecursively();
                    return fail(tr("%1 has no %2.").arg(m_assetName, ExecutableName()));
                }
                const QString app =
                    QDir(installDir()).filePath(QStringLiteral("app"));
                QDir(app).removeRecursively();
                if (!QDir().rename(staging, app)) {
                    return fail(tr("Could not move Pickaxe into %1.").arg(app));
                }
                finish();
                const QString executable = installedExecutable();
                if (executable.isEmpty()) {
                    return fail(tr("Pickaxe was unpacked but %1 is missing.")
                                    .arg(ExecutableName()));
                }
                launch(executable);
            });
    tar->start();
}

void PickaxeLauncher::launch(const QString &executable) {
    QStringList args;
    if (!arguments(args)) {
        return;
    }
    QProcess process;
    process.setProgram(executable);
    process.setArguments(args);
    process.setWorkingDirectory(QFileInfo(executable).absolutePath());
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // Pickaxe finds a node at 127.0.0.1:8332 (or 48332 on chipnet) and reads
    // BCHN's cookie from BCHN's default folder; this names the cookie of this
    // node's own data folder, wherever it is.
    const fs::path cookie = AbsPathForConfigVal(
        fs::path(gArgs.GetArg("-rpccookiefile", ".cookie")));
    if (!env.contains(QStringLiteral("PICKAXE_NODE_RPC_COOKIE")) &&
        fs::exists(cookie)) {
        env.insert(QStringLiteral("PICKAXE_NODE_RPC_COOKIE"),
                   GUIUtil::boostPathToQString(cookie));
    }
    // Pickaxe checks the host address against the session's network and
    // refuses to start on a mismatch, so a mainnet host fee stays on mainnet.
    if (*HOST_ADDRESS != '\0' &&
        Params().NetworkIDString() == CBaseChainParams::MAIN) {
        env.insert(QStringLiteral("PICKAXE_HOST_ADDRESS"),
                   QString::fromLatin1(HOST_ADDRESS));
        env.insert(QStringLiteral("PICKAXE_HOST_FEE"),
                   QString::fromLatin1(HOST_FEE_PERCENT));
    }
    process.setProcessEnvironment(env);
    if (!process.startDetached()) {
        QMessageBox::warning(m_parent, tr("MINE"),
                             tr("Could not start %1.").arg(executable));
    }
}

// pickaxe-gui gui --start: every mode on this node. The node and the job
// source win over a saved profile's; the payout fills a first profile only
// (Pickaxe's docs/node-requirements.md, "Started by a node").
bool PickaxeLauncher::arguments(QStringList &out) {
    QString payout;
    if (!payoutAddress(payout)) {
        return false;
    }
    const int port = gArgs.GetArg("-rpcport", BaseParams().RPCPort());
    out = QStringList{QStringLiteral("gui"),
                      QStringLiteral("--start"),
                      QStringLiteral("--network"),
                      PickaxeNetwork(),
                      QStringLiteral("--node-rpc"),
                      QStringLiteral("http://127.0.0.1:%1").arg(port),
                      QStringLiteral("--node-zmq"),
                      blockNotices(),
                      QStringLiteral("--source"),
                      QStringLiteral("node")};
    if (!payout.isEmpty()) {
        out << QStringLiteral("--address") << payout;
    }
    return true;
}

// This node's ZMQ new-block notices as they run (not as configured: a port
// that did not bind is not listed), or "off" so that Pickaxe never listens to
// another node's notices.
QString PickaxeLauncher::blockNotices() {
    try {
        const UniValue notifiers =
            m_node.executeRpc(::GetMutableConfig(), "getzmqnotifications",
                              UniValue(UniValue::Array()), "");
        for (const UniValue &notifier : notifiers.get_array()) {
            if (notifier["type"].get_str() == "pubhashblock") {
                return ZmqForPickaxe(
                    QString::fromStdString(notifier["address"].get_str()));
            }
        }
    } catch (const UniValue &) {
        // Built without ZMQ: the call does not exist.
    } catch (const std::exception &) {
    }
    return QStringLiteral("off");
}

// The payout for Pickaxe's first profile: a new address of the open wallet,
// or nothing when the miner types one in Pickaxe. Asked once per network and
// kept; false when the miner cancels MINE.
bool PickaxeLauncher::payoutAddress(QString &out) {
    QSettings settings;
    const QString saved =
        settings.value(QString::fromLatin1(PAYOUT_KEY)).toString();
    if (saved == QLatin1String(PAYOUT_OWN)) {
        return true;
    }
    if (!saved.isEmpty() &&
        IsValidDestinationString(saved.toStdString(), Params())) {
        out = saved;
        return true;
    }
    const std::optional<QString> wallet =
        m_walletName ? m_walletName() : std::nullopt;
    if (!wallet) {
        // No wallet open: Pickaxe's setup asks for the address.
        return true;
    }
    const QString name =
        wallet->isEmpty() ? tr("the default wallet") : tr("wallet \"%1\"").arg(*wallet);
    QMessageBox box(m_parent);
    box.setWindowTitle(tr("MINE"));
    box.setIcon(QMessageBox::Question);
    box.setText(tr("Where should Pickaxe pay what it mines?"));
    box.setInformativeText(
        tr("A new address of %1, labelled \"Pickaxe mining\", or an address "
           "you type in Pickaxe's setup. You can change it in Pickaxe at any "
           "time.")
            .arg(name));
    QPushButton *fromWallet =
        box.addButton(tr("New address of %1").arg(name), QMessageBox::AcceptRole);
    QPushButton *own =
        box.addButton(tr("I will type my own"), QMessageBox::ActionRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(fromWallet);
    box.exec();
    if (box.clickedButton() == own) {
        settings.setValue(QString::fromLatin1(PAYOUT_KEY),
                          QString::fromLatin1(PAYOUT_OWN));
        return true;
    }
    if (box.clickedButton() != fromWallet) {
        return false;
    }
    try {
        UniValue::Array params;
        params.emplace_back("Pickaxe mining");
        const std::string uri =
            "/wallet/" + QUrl::toPercentEncoding(*wallet).toStdString();
        const std::string address =
            m_node
                .executeRpc(::GetMutableConfig(), "getnewaddress",
                            UniValue(std::move(params)), uri)
                .get_str();
        // Pickaxe takes CashAddr; the node may hand out legacy addresses.
        const CTxDestination dest = DecodeDestination(address, Params());
        if (!IsValidDestination(dest)) {
            throw std::runtime_error("the wallet gave no valid address");
        }
        out = QString::fromStdString(EncodeCashAddr(dest, Params()));
    } catch (const UniValue &error) {
        QMessageBox::warning(
            m_parent, tr("MINE"),
            tr("Could not get an address from %1: %2. Pickaxe will ask for one.")
                .arg(name, QString::fromStdString(
                               error["message"].isStr()
                                   ? error["message"].get_str()
                                   : UniValue::stringify(error))));
        return true;
    } catch (const std::exception &error) {
        QMessageBox::warning(
            m_parent, tr("MINE"),
            tr("Could not get an address from %1: %2. Pickaxe will ask for one.")
                .arg(name, QString::fromStdString(error.what())));
        return true;
    }
    settings.setValue(QString::fromLatin1(PAYOUT_KEY), out);
    return true;
}

void PickaxeLauncher::fail(const QString &message) {
    if (m_archive.isOpen()) {
        m_archive.close();
    }
    if (m_archive.fileName().endsWith(QLatin1String(".part"))) {
        QFile::remove(m_archive.fileName());
    }
    finish();
    QMessageBox::warning(m_parent, tr("MINE"), message);
}

void PickaxeLauncher::finish() {
    m_busy = false;
    m_abortReason.clear();
    if (m_progress) {
        m_progress->deleteLater();
        m_progress = nullptr;
    }
}
