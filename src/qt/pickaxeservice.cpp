// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#include <qt/pickaxeservice.h>

#include <logging.h>
#include <qt/pickaxelauncher.h>
#include <util/system.h>

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QPointer>
#include <QTimer>

#include <algorithm>

namespace {

using namespace std::chrono_literals;

const char *const STATUS_PREFIX = "pickaxe-status ";

// A status line is a few hundred bytes; stdout without a line end past this
// is not one, and stderr past this is logged as it stands.
constexpr qint64 MAX_LINE = 64 * 1024;

QString Translate(const char *text) {
    return QCoreApplication::translate("PickaxeService", text);
}

QString NoteOffNetwork() {
    return Translate("Pickaxe mines on mainnet and Chipnet only");
}

QString NoteTorWithoutProxy() {
    return Translate("Not started: this node uses only Tor but has no proxy "
                     "for it (-onion or -proxy)");
}

void LogLine(QByteArray line) {
    while (line.endsWith('\r')) {
        line.chop(1);
    }
    if (!line.isEmpty()) {
        LogPrintf("pickaxe: %s\n", line.toStdString());
    }
}

} // namespace

std::optional<PickaxeStatus> ParsePickaxeStatusLine(const QByteArray &line) {
    if (!line.startsWith(STATUS_PREFIX)) {
        return std::nullopt;
    }
    QByteArray json = line.mid(int(qstrlen(STATUS_PREFIX)));
    while (json.endsWith('\n') || json.endsWith('\r')) {
        json.chop(1);
    }
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return std::nullopt;
    }
    const QJsonObject object = document.object();
    // A missing key reads as undefined, which is neither a value nor null.
    const QJsonValue pickaxe = object.value(QStringLiteral("pickaxe"));
    const QJsonValue p2pool = object.value(QStringLiteral("p2pool"));
    const QJsonValue signed_release = object.value(QStringLiteral("signed"));
    const QJsonValue state = object.value(QStringLiteral("state"));
    const QJsonValue auto_update = object.value(QStringLiteral("auto_update"));
    const QJsonValue last_update = object.value(QStringLiteral("last_update"));
    if (!pickaxe.isString() || !(p2pool.isString() || p2pool.isNull()) ||
        !signed_release.isBool() || !state.isString() ||
        !auto_update.isBool() ||
        !(last_update.isString() || last_update.isNull())) {
        return std::nullopt;
    }
    const QString state_text = state.toString();
    const QStringList states{QStringLiteral("starting"), QStringLiteral("running"),
                             QStringLiteral("updating"),
                             QStringLiteral("rolled-back"),
                             QStringLiteral("stopping")};
    if (!states.contains(state_text)) {
        return std::nullopt;
    }
    PickaxeStatus status;
    status.pickaxe = pickaxe.toString();
    status.p2pool = p2pool.toString();
    status.signed_release = signed_release.toBool();
    status.state = state_text;
    status.auto_update = auto_update.toBool();
    if (last_update.isString()) {
        status.last_update = last_update.toString();
    }
    return status;
}

std::optional<std::chrono::milliseconds>
RestartDelay(int exit_code, bool crashed, std::chrono::seconds uptime,
             std::chrono::milliseconds previous) {
    if (!crashed) {
        if (exit_code == 0 || exit_code == 73) {
            return std::nullopt;
        }
        if (exit_code == 75) {
            return 0ms;
        }
    }
    if (previous == 0ms || uptime >= 600s) {
        return 1000ms;
    }
    return std::min<std::chrono::milliseconds>(previous * 2, 60000ms);
}

QString PickaxeStatusText(const PickaxeStatus &status) {
    QString state = status.state;
    state.replace(QLatin1Char('-'), QLatin1Char(' '));
    QString text =
        status.p2pool.isEmpty()
            ? Translate("P2Pool not installed yet, %1.").arg(state)
            : Translate("P2Pool %1 (%2), %3.")
                  .arg(status.p2pool,
                       status.signed_release ? Translate("signed")
                                             : Translate("unsigned"),
                       state);
    text += QLatin1Char(' ') + Translate("Pickaxe %1.").arg(status.pickaxe);
    if (status.last_update) {
        text += QLatin1Char(' ') +
                Translate("Last update: %1").arg(*status.last_update);
    }
    return text;
}

PickaxeService::PickaxeService(QObject *parent, PickaxeLauncher &launcher)
    : QObject(parent), m_launcher(launcher), m_restart(new QTimer(this)) {
    m_restart->setSingleShot(true);
    connect(m_restart, &QTimer::timeout, this, &PickaxeService::spawn);
}

PickaxeService::~PickaxeService() {
    if (m_process) {
        stop();
    }
}

void PickaxeService::start() {
    if (m_process || m_restart->isActive()) {
        return;
    }
    // A newer start or a stop makes the install callback of this one stale.
    const quint64 generation = ++m_generation;
    if (PickaxeLauncher::network().isEmpty()) {
        return setNote(NoteOffNetwork());
    }
    if (!gArgs.GetBoolArg("-server", false)) {
        return setNote(Translate("Not started: the RPC server of this node is "
                                 "off (server=0)"));
    }
    if (!m_launcher.environment()) {
        return setNote(NoteTorWithoutProxy());
    }
    setNote(Translate("Not started: Pickaxe is not installed"));
    QPointer<PickaxeService> self(this);
    m_launcher.ensureInstalled([self, generation](const QString &executable) {
        if (self && self->m_generation == generation) {
            self->run(executable);
        }
    });
}

void PickaxeService::run(const QString &executable) {
    if (m_process || m_restart->isActive()) {
        return;
    }
    QStringList node;
    if (!m_launcher.nodeArguments(node)) {
        return setNote(Translate("Not started: no payout was chosen"));
    }
    m_executable = executable;
    m_arguments = QStringList{QStringLiteral("stratum-v2"),
                              QStringLiteral("serve"),
                              QStringLiteral("--own-p2pool"),
                              QStringLiteral("--service")} +
                  node;
    m_previous_delay = 0ms;
    m_wanted = true;
    spawn();
}

void PickaxeService::spawn() {
    if (!m_wanted || m_process) {
        return;
    }
    // The environment is read again for each start, so a proxy removed
    // since keeps a Tor-only node from starting the service.
    const std::optional<QProcessEnvironment> environment =
        m_launcher.environment();
    if (!environment) {
        m_wanted = false;
        return setNote(NoteTorWithoutProxy());
    }
    // After exit 75 the updated Pickaxe is in place of the old one.
    const QString found = m_launcher.installedExecutable();
    if (!found.isEmpty()) {
        m_executable = found;
    }
    QProcess *process = new QProcess(this);
    process->setProgram(m_executable);
    process->setArguments(m_arguments);
    process->setWorkingDirectory(QFileInfo(m_executable).absolutePath());
    process->setProcessEnvironment(*environment);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(process, &QProcess::readyReadStandardOutput, this,
            &PickaxeService::readStatus);
    connect(process, &QProcess::readyReadStandardError, this,
            [this] { readLog(false); });
    connect(process,
            QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            &PickaxeService::finished);
    connect(process, &QProcess::errorOccurred, this,
            [this, process](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart || process != m_process) {
                    return;
                }
                LogPrintf("pickaxe: could not start %s: %s\n",
                          m_executable.toStdString(),
                          process->errorString().toStdString());
                m_process = nullptr;
                process->deleteLater();
                m_wanted = false;
                setNote(Translate("Not started: could not run %1")
                            .arg(m_executable));
            });
    m_process = process;
    m_stderr.clear();
    m_status.reset();
    LogPrintf("pickaxe: starting the P2Pool service: %s %s\n",
              m_executable.toStdString(),
              m_arguments.join(QLatin1Char(' ')).toStdString());
    m_uptime.start();
    // Read and write: the service stops when this end of its stdin closes.
    process->start(QIODevice::ReadWrite);
    setNote(QString());
}

void PickaxeService::finished(int exit_code, QProcess::ExitStatus status) {
    if (!m_process) {
        return;
    }
    readStatus();
    readLog(true);
    m_process->deleteLater();
    m_process = nullptr;
    const bool crashed = status == QProcess::CrashExit;
    const auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::milliseconds(m_uptime.elapsed()));
    if (crashed) {
        LogPrintf("pickaxe: the P2Pool service ended abnormally after %d s\n",
                  uptime.count());
    } else {
        LogPrintf("pickaxe: the P2Pool service exited with code %d after %d s\n",
                  exit_code, uptime.count());
    }
    if (!m_wanted) {
        return setNote(QString());
    }
    const std::optional<std::chrono::milliseconds> delay =
        RestartDelay(exit_code, crashed, uptime, m_previous_delay);
    if (!delay) {
        m_wanted = false;
        return setNote(
            !crashed && exit_code == 73
                ? Translate("P2Pool is already running, started elsewhere")
                : Translate("The service stopped by itself"));
    }
    m_previous_delay = *delay;
    if (!crashed && exit_code == 75) {
        setNote(Translate("Pickaxe updated itself. Starting it again."));
    } else {
        setNote(Translate("The service stopped unexpectedly. Starting it again "
                          "in %1 s.")
                    .arg(delay->count() / 1000.0));
    }
    LogPrintf("pickaxe: starting the P2Pool service again in %d ms\n",
              delay->count());
    m_restart->start(int(delay->count()));
}

void PickaxeService::stop() {
    m_wanted = false;
    ++m_generation;
    m_restart->stop();
    QProcess *process = m_process;
    if (!process) {
        return setNote(QString());
    }
    LogPrintf("pickaxe: stopping the P2Pool service\n");
    // Contracts C2: the service stops when its stdin closes. finished()
    // runs inside waitForFinished() and lets the process go.
    process->closeWriteChannel();
    if (!process->waitForFinished(15000) && m_process == process) {
        LogPrintf("pickaxe: the P2Pool service did not stop within 15 s; "
                  "killing it\n");
        process->kill();
        process->waitForFinished(5000);
    }
    if (m_process == process) {
        disconnect(process, nullptr, this, nullptr);
        m_process = nullptr;
        process->deleteLater();
    }
    setNote(QString());
}

bool PickaxeService::running() const {
    return m_process && m_process->state() != QProcess::NotRunning;
}

std::optional<PickaxeStatus> PickaxeService::lastStatus() const {
    return m_status;
}

QString PickaxeService::note() const {
    return m_note;
}

void PickaxeService::readStatus() {
    if (!m_process) {
        return;
    }
    bool changed = false;
    // A line without its end waits for the rest.
    while (m_process->canReadLine()) {
        const QByteArray line = m_process->readLine();
        if (std::optional<PickaxeStatus> status = ParsePickaxeStatusLine(line)) {
            m_status = std::move(status);
            changed = true;
        }
    }
    if (m_process->bytesAvailable() > MAX_LINE) {
        m_process->readAll();
    }
    if (changed) {
        Q_EMIT statusChanged();
    }
}

void PickaxeService::readLog(bool all) {
    if (!m_process) {
        return;
    }
    m_stderr += m_process->readAllStandardError();
    int end;
    while ((end = m_stderr.indexOf('\n')) >= 0) {
        LogLine(m_stderr.left(end));
        m_stderr.remove(0, end + 1);
    }
    if (all || m_stderr.size() > MAX_LINE) {
        LogLine(m_stderr);
        m_stderr.clear();
    }
}

void PickaxeService::setNote(const QString &note) {
    m_note = note;
    Q_EMIT statusChanged();
}
