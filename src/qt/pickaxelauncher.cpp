// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#include <qt/pickaxelauncher.h>

#include <cashaddrenc.h>
#include <chainparams.h>
#include <config.h>
#include <fs.h>
#include <interfaces/node.h>
#include <key_io.h>
#include <netaddress.h>
#include <netbase.h>
#include <qt/guiutil.h>
#include <torcontrol.h>
#include <univalue.h>
#include <util/system.h>

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStringList>
#include <QTimer>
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

const char *const PROJECT_URL = "https://github.com/CyberAshven/pickaxe-miner";

// The Pickaxe release MINE installs
// What: its tag, and the size and SHA-256 of its archive for each platform,
// copied from the release's SHA256SUMS.txt after its Sigstore bundle
// (SHA256SUMS.txt.sigstore.json) verified: signed by
// CyberAshven/pickaxe-miner/.github/workflows/release.yml on a GitHub-hosted
// runner. The download must match both before anything is unpacked.
// Why: the bytes MINE runs are the ones reviewed in this file, whoever holds
// the GitHub account or the download host. After the first install Pickaxe
// updates itself and checks the Sigstore bundle of each update first.
// To move to a newer release: verify its bundle as Pickaxe's
// docs/updates.md shows ("Verifying releases from downstream projects"),
// then change the tag and every line below together.
const char *const PICKAXE_TAG = "pickaxe-miner-v0.0.9";

struct PinnedArchive {
    const char *suffix;
    qint64 size;
    const char *sha256;
};

constexpr PinnedArchive PINNED_ARCHIVES[] = {
    {"linux-x86_64.tar.gz", 83313682,
     "912c17d41c84e82e042c68a518d3948308c75a9b1f301ca9d2f50d5c76dc6f78"},
    {"linux-arm64.tar.gz", 51228127,
     "097550c158c5648c48bab6f1e429c3e8faf7d03807d79677bca7e4d0b407ddc2"},
    {"macos-arm64.tar.gz", 34090230,
     "ed1cd4ef9fa8c1b02ec4da9938dc47118a23185e28022e317c5960c2b9329ec9"},
    {"windows-x86_64.zip", 81849236,
     "396f6b8efece881e79e76b97d6b6540335902d4b0f6aed4c529abb4c816e271e"},
    {"windows-arm64.zip", 45853561,
     "374ccd6d95d2a80b834e8a3e4c8d27d8729655823c0401b44d6e50d0f827ba45"},
};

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

// The pin for this platform's archive, or nothing where Pickaxe publishes no
// build.
const PinnedArchive *PinnedForPlatform() {
    const QString suffix = ArchiveSuffix();
    for (const PinnedArchive &pinned : PINNED_ARCHIVES) {
        if (!suffix.isEmpty() && suffix == QLatin1String(pinned.suffix)) {
            return &pinned;
        }
    }
    return nullptr;
}

// curl downloads Pickaxe: the Qt that release builds link has no HTTPS (its
// depends build turns off TLS and HTTP), while curl ships with Windows 10
// and later, with macOS, and with most Linux systems. On Windows and macOS
// the system copy is named by path, never looked up.
QString CurlProgram() {
#if defined(Q_OS_WIN)
    const QString root =
        qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows"));
    const QString systemCurl =
        QDir(root).filePath(QStringLiteral("System32/curl.exe"));
    return QFileInfo::exists(systemCurl) ? systemCurl : QString();
#elif defined(Q_OS_MAC)
    return QFileInfo::exists(QStringLiteral("/usr/bin/curl"))
               ? QStringLiteral("/usr/bin/curl")
               : QString();
#else
    return QStandardPaths::findExecutable(QStringLiteral("curl"));
#endif
}

// The SHA-256 of the file at path, in lower-case hex; empty when unreadable.
QByteArray FileSha256(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        return QByteArray();
    }
    return hash.result().toHex();
}

} // namespace

// What: the Tor variables of contracts C2 for a node whose -onlynet entries
// are all Tor.
// Why: the P2Pool that Pickaxe starts then makes its own P2P connections
// through Tor too, as this node does, instead of from the clearnet address.
QList<QPair<QString, QString>> TorEnvironment(const std::vector<std::string> &onlynet,
                                              const std::string &torcontrol,
                                              const std::string &torpassword) {
    QList<QPair<QString, QString>> out;
    if (onlynet.empty()) {
        return out;
    }
    for (const std::string &name : onlynet) {
        if (ParseNetwork(name) != NET_ONION) {
            return out;
        }
    }
    out.append({QStringLiteral("PICKAXE_P2POOL_ONLYNET"), QStringLiteral("onion")});
    out.append({QStringLiteral("PICKAXE_TOR_CONTROL"),
                QString::fromStdString(torcontrol.empty() ? DEFAULT_TOR_CONTROL
                                                          : torcontrol)});
    if (!torpassword.empty()) {
        out.append({QStringLiteral("PICKAXE_TOR_PASSWORD"),
                    QString::fromStdString(torpassword)});
    }
    return out;
}

QString PickaxeLauncher::network() {
    return PickaxeNetwork();
}

PickaxeLauncher::PickaxeLauncher(QWidget *parent, interfaces::Node &node,
                                 WalletName walletName)
    : QObject(parent), m_parent(parent), m_node(node),
      m_walletName(std::move(walletName)) {}

QString PickaxeLauncher::installDir() const {
    return GUIUtil::boostPathToQString(GetDataDir(false) / "pickaxe");
}

QString PickaxeLauncher::installedExecutable() const {
    const QString app = QDir(installDir()).filePath(QStringLiteral("app"));
    return FindExecutable(app);
}

void PickaxeLauncher::start() {
    if (m_busy) {
        // One window per click: a click while MINE installs only shows the
        // install.
        if (m_progress) {
            m_progress->raise();
        }
        return;
    }
    ensureInstalled([this](const QString &executable) { launch(executable); });
}

void PickaxeLauncher::ensureInstalled(
    std::function<void(const QString &executable)> then) {
    if (m_busy) {
        // An install is under way: then runs when it ends well.
        m_installed.push_back(std::move(then));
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
        then(executable);
        return;
    }
    const PinnedArchive *pinned = PinnedForPlatform();
    if (!pinned) {
        QMessageBox::information(
            m_parent, tr("MINE"),
            tr("Pickaxe has no build for this platform yet. See %1.")
                .arg(QString::fromLatin1(PROJECT_URL)));
        return;
    }
    const std::optional<QString> proxy = proxyUrl();
    if (!proxy) {
        QMessageBox::warning(
            m_parent, tr("MINE"),
            tr("This node reaches the network only through Tor (-onlynet) "
               "but has no proxy for it (-onion or -proxy), so MINE does not "
               "download Pickaxe from GitHub directly."));
        return;
    }

    QString fee;
    if (*HOST_ADDRESS != '\0') {
        fee = tr("BCHN Dirty takes a host fee of %1% of the mining it starts "
                 "from here, out of the miner's share.")
                  .arg(QString::fromLatin1(HOST_FEE_PERCENT));
    }
    const QString route =
        proxy->isEmpty()
            ? QString()
            : tr(" The download goes through %1, the proxy this node uses.")
                  .arg(proxy->toHtmlEscaped());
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
           "<p>It is not installed yet. Download %2 from GitHub into %3? "
           "The download must match the size and SHA-256 that BCHN Dirty "
           "carries for this release before anything is unpacked. After "
           "that, Pickaxe keeps itself up to date and checks the signature "
           "of each update first.%4</p>"
           "<p>Pickaxe has its own donation, shown in its Advanced settings. "
           "%5</p>")
            .arg(QString::fromLatin1(PROJECT_URL),
                 QString::fromLatin1(PICKAXE_TAG),
                 installDir().toHtmlEscaped(), route, fee));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Yes);
    if (box.exec() != QMessageBox::Yes) {
        return;
    }
    m_installed.push_back(std::move(then));
    download(*proxy);
}

// How MINE and Pickaxe reach GitHub
// What: through the SOCKS5 proxy this node connects through (-proxy, also
// when set in Options), or, when -onlynet leaves only Tor, its Tor proxy
// (-onion); the proxy resolves names (socks5h), as it does for the node.
// Empty: directly. Nothing: the node reaches the network only through Tor
// and has no proxy for it, so nothing may go out directly.
// Why: a node behind Tor should not show its address to GitHub when MINE
// downloads Pickaxe, nor when Pickaxe checks for updates.
std::optional<QString> PickaxeLauncher::proxyUrl() const {
    const auto socks = [](const proxyType &proxy) {
        return QStringLiteral("socks5h://") +
               QString::fromStdString(proxy.proxy.ToStringIPPort());
    };
    proxyType proxy;
    if (m_node.getProxy(NET_IPV4, proxy) && proxy.IsValid()) {
        return socks(proxy);
    }
    bool clearnet = true;
    if (gArgs.IsArgSet("-onlynet")) {
        clearnet = false;
        for (const std::string &name : gArgs.GetArgs("-onlynet")) {
            const Network net = ParseNetwork(name);
            if (net == NET_IPV4 || net == NET_IPV6) {
                clearnet = true;
            }
        }
    }
    if (clearnet) {
        return QString();
    }
    if (m_node.getProxy(NET_ONION, proxy) && proxy.IsValid()) {
        return socks(proxy);
    }
    return std::nullopt;
}

void PickaxeLauncher::download(const QString &proxy) {
    const PinnedArchive *pinned = PinnedForPlatform();
    const QString curl = CurlProgram();
    if (curl.isEmpty()) {
        return fail(tr("MINE downloads Pickaxe with curl, which this computer "
                       "does not have. Install curl and click MINE again, or "
                       "install Pickaxe yourself from %1.")
                        .arg(QString::fromLatin1(PROJECT_URL)));
    }
    if (!QDir().mkpath(installDir())) {
        return fail(tr("Could not create %1.").arg(installDir()));
    }
    const QString tag = QString::fromLatin1(PICKAXE_TAG);
    const QString name = tag + QLatin1Char('-') + QLatin1String(pinned->suffix);
    const QString url = QString::fromLatin1(PROJECT_URL) +
                        QStringLiteral("/releases/download/") + tag +
                        QLatin1Char('/') + name;
    const QString part = QDir(installDir()).filePath(name + QStringLiteral(".part"));
    QFile::remove(part);

    m_busy = true;
    m_progress = new QProgressDialog(tr("Downloading %1...").arg(name),
                                     tr("Cancel"), 0, 1000, m_parent);
    m_progress->setWindowTitle(tr("MINE"));
    m_progress->setMinimumDuration(0);
    m_progress->setAutoClose(false);
    m_progress->setAutoReset(false);
    m_progress->setValue(0);
    m_progress->show();

    // --disable (first) skips any .curlrc. https only, also after
    // redirects; at most the pinned size; a stalled transfer ends.
    QStringList args{QStringLiteral("--disable"),
                     QStringLiteral("--proto"),
                     QStringLiteral("=https"),
                     QStringLiteral("--proto-redir"),
                     QStringLiteral("=https"),
                     QStringLiteral("--fail"),
                     QStringLiteral("--location"),
                     QStringLiteral("--max-redirs"),
                     QStringLiteral("5"),
                     QStringLiteral("--silent"),
                     QStringLiteral("--show-error"),
                     QStringLiteral("--max-filesize"),
                     QString::number(pinned->size),
                     QStringLiteral("--connect-timeout"),
                     QStringLiteral("60"),
                     QStringLiteral("--speed-limit"),
                     QStringLiteral("1024"),
                     QStringLiteral("--speed-time"),
                     QStringLiteral("120"),
                     QStringLiteral("--output"),
                     part};
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (!proxy.isEmpty()) {
        args << QStringLiteral("--proxy") << proxy;
        // A NO_PROXY list must not send GitHub around the proxy.
        env.remove(QStringLiteral("NO_PROXY"));
        env.remove(QStringLiteral("no_proxy"));
    }
    args << url;

    auto *process = new QProcess(this);
    process->setProgram(curl);
    process->setArguments(args);
    process->setProcessEnvironment(env);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    auto *ticker = new QTimer(process);
    connect(ticker, &QTimer::timeout, this, [this, part, size = pinned->size]() {
        if (m_progress) {
            m_progress->setValue(
                int(qMin<qint64>(QFileInfo(part).size(), size) * 1000 / size));
        }
    });
    ticker->start(250);
    connect(m_progress, &QProgressDialog::canceled, process, &QProcess::kill);
    connect(process, &QProcess::errorOccurred, this,
            [this, process, part, curl](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart) {
                    return;
                }
                process->deleteLater();
                QFile::remove(part);
                fail(tr("Could not run %1 to download Pickaxe.").arg(curl));
            });
    connect(process,
            QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, process, part, name, pinned](int code,
                                                QProcess::ExitStatus status) {
                process->deleteLater();
                if (m_progress && m_progress->wasCanceled()) {
                    QFile::remove(part);
                    return finish();
                }
                if (status != QProcess::NormalExit || code != 0) {
                    QFile::remove(part);
                    return fail(
                        tr("Downloading %1 failed: %2")
                            .arg(name, QString::fromLocal8Bit(
                                           process->readAllStandardError())
                                           .trimmed()));
                }
                if (QFileInfo(part).size() != pinned->size ||
                    FileSha256(part) != QByteArray(pinned->sha256)) {
                    QFile::remove(part);
                    return fail(tr("%1 does not match the size and SHA-256 "
                                   "BCHN Dirty carries for it. Nothing was "
                                   "unpacked.")
                                    .arg(name));
                }
                unpack(part);
            });
    process->start();
}

void PickaxeLauncher::unpack(const QString &download) {
    const QDir base(installDir());
    QString name = QFileInfo(download).fileName();
    name.chop(int(qstrlen(".part")));
    const QString archive = base.filePath(name);
    const QString staging = base.filePath(QStringLiteral("staging"));
    QFile::remove(archive);
    if (!QFile::rename(download, archive)) {
        QFile::remove(download);
        return fail(tr("Could not move %1 into place.").arg(name));
    }
    QDir(staging).removeRecursively();
    if (!QDir().mkpath(staging)) {
        QFile::remove(archive);
        return fail(tr("Could not create %1.").arg(staging));
    }
    m_progress->setLabelText(tr("Unpacking %1...").arg(name));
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
            [this, tar, archive, staging, name](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart) {
                    return;
                }
                tar->deleteLater();
                QFile::remove(archive);
                QDir(staging).removeRecursively();
                fail(tr("Could not run tar to unpack %1.").arg(name));
            });
    connect(tar, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this,
            [this, tar, archive, staging, name](int code,
                                                QProcess::ExitStatus status) {
                tar->deleteLater();
                QFile::remove(archive);
                if (m_progress && m_progress->wasCanceled()) {
                    QDir(staging).removeRecursively();
                    return finish();
                }
                if (status != QProcess::NormalExit || code != 0) {
                    QDir(staging).removeRecursively();
                    return fail(tr("Unpacking %1 failed: %2")
                                    .arg(name, QString::fromLocal8Bit(
                                                   tar->readAllStandardError())
                                                   .trimmed()));
                }
                if (FindExecutable(staging).isEmpty()) {
                    QDir(staging).removeRecursively();
                    return fail(tr("%1 has no %2.").arg(name, ExecutableName()));
                }
                const QString app =
                    QDir(installDir()).filePath(QStringLiteral("app"));
                QDir(app).removeRecursively();
                if (!QDir().rename(staging, app)) {
                    return fail(tr("Could not move Pickaxe into %1.").arg(app));
                }
                const auto installed = std::move(m_installed);
                finish();
                const QString executable = installedExecutable();
                if (executable.isEmpty()) {
                    return fail(tr("Pickaxe was unpacked but %1 is missing.")
                                    .arg(ExecutableName()));
                }
                for (const auto &then : installed) {
                    then(executable);
                }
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
    const std::optional<QProcessEnvironment> env = environment();
    if (!env) {
        QMessageBox::warning(
            m_parent, tr("MINE"),
            tr("This node reaches the network only through Tor (-onlynet) "
               "but has no proxy for it (-onion or -proxy), so MINE does not "
               "start Pickaxe, which would check for updates directly."));
        return;
    }
    process.setProcessEnvironment(*env);
    if (!process.startDetached()) {
        QMessageBox::warning(m_parent, tr("MINE"),
                             tr("Could not start %1.").arg(executable));
    }
}

std::optional<QProcessEnvironment> PickaxeLauncher::environment() const {
    const std::optional<QString> proxy = proxyUrl();
    if (!proxy) {
        return std::nullopt;
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // The login of this node, whatever the environment holds: Pickaxe tries
    // PICKAXE_NODE_RPC_USER and _PASSWORD before a cookie. A node with
    // -rpcpassword (in bitcoin.conf or on the command line) writes no
    // cookie; any other node writes one, wherever -datadir and
    // -rpccookiefile put it. Pickaxe alone sees this environment.
    env.remove(QStringLiteral("PICKAXE_NODE_RPC_USER"));
    env.remove(QStringLiteral("PICKAXE_NODE_RPC_PASSWORD"));
    env.remove(QStringLiteral("PICKAXE_NODE_RPC_COOKIE"));
    if (!gArgs.GetArg("-rpcpassword", "").empty()) {
        env.insert(QStringLiteral("PICKAXE_NODE_RPC_USER"),
                   QString::fromStdString(gArgs.GetArg("-rpcuser", "")));
        env.insert(QStringLiteral("PICKAXE_NODE_RPC_PASSWORD"),
                   QString::fromStdString(gArgs.GetArg("-rpcpassword", "")));
    } else {
        const fs::path cookie = AbsPathForConfigVal(
            fs::path(gArgs.GetArg("-rpccookiefile", ".cookie")));
        if (fs::exists(cookie)) {
            env.insert(QStringLiteral("PICKAXE_NODE_RPC_COOKIE"),
                       GUIUtil::boostPathToQString(cookie));
        }
    }
    // Pickaxe's update checks and downloads go through this node's proxy
    // too (Pickaxe 0.0.8 and later read PICKAXE_PROXY).
    if (!proxy->isEmpty()) {
        env.insert(QStringLiteral("PICKAXE_PROXY"), *proxy);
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
    // A node that reaches the network only through Tor keeps the P2Pool
    // that Pickaxe starts on Tor as well (contracts C2).
    for (const QString &name :
         {QStringLiteral("PICKAXE_P2POOL_ONLYNET"),
          QStringLiteral("PICKAXE_TOR_CONTROL"),
          QStringLiteral("PICKAXE_TOR_PASSWORD")}) {
        env.remove(name);
    }
    for (const auto &[name, value] :
         TorEnvironment(gArgs.GetArgs("-onlynet"), gArgs.GetArg("-torcontrol", ""),
                        gArgs.GetArg("-torpassword", ""))) {
        env.insert(name, value);
    }
    return env;
}

// pickaxe-gui gui --start: every mode on this node. The node and the job
// source win over a saved profile's; the payout fills a first profile only
// (Pickaxe's docs/node-requirements.md, "Started by a node").
bool PickaxeLauncher::arguments(QStringList &out) {
    QStringList node;
    if (!nodeArguments(node)) {
        return false;
    }
    out = QStringList{QStringLiteral("gui"), QStringLiteral("--start")} + node;
    return true;
}

// The part of Pickaxe's command line that names this node, shared by MINE's
// window and the P2Pool service (contracts C2).
bool PickaxeLauncher::nodeArguments(QStringList &out) {
    QString payout;
    if (!payoutAddress(payout)) {
        return false;
    }
    const int port = gArgs.GetArg("-rpcport", BaseParams().RPCPort());
    out = QStringList{QStringLiteral("--network"),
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
    finish();
    QMessageBox::warning(m_parent, tr("MINE"), message);
}

void PickaxeLauncher::finish() {
    m_busy = false;
    // Cancelled or failed: nothing waits for this install any more.
    m_installed.clear();
    if (m_progress) {
        m_progress->deleteLater();
        m_progress = nullptr;
    }
}
