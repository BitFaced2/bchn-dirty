// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <chrono>
#include <optional>

class PickaxeLauncher;
class QTimer;

/** Whether the node runs Pickaxe's P2Pool service (QSettings, per network). */
static constexpr const char *PICKAXE_RUN_P2POOL_KEY = "pickaxe/runP2Pool";
/** The last auto-update choice made on the Mining tab (QSettings). */
static constexpr const char *PICKAXE_AUTO_UPDATE_KEY = "pickaxe/autoUpdate";

/** One status line of Pickaxe's P2Pool service (contracts C2). */
struct PickaxeStatus {
    /** The running Pickaxe, such as "0.0.9". */
    QString pickaxe;
    /** The P2Pool version, such as "v0.0.2-alpha"; empty until installed. */
    QString p2pool;
    /** The P2Pool release was signed. */
    bool signed_release{false};
    /** starting, running, updating, rolled-back or stopping. */
    QString state;
    /** P2Pool and Pickaxe both update themselves. */
    bool auto_update{false};
    /** One sentence about the last P2Pool update. */
    std::optional<QString> last_update;
};

/**
 * The status in a "pickaxe-status <json>" line, with or without its line end.
 * Nothing for any other line, bad JSON, a missing or mistyped key, or an
 * unknown state.
 */
std::optional<PickaxeStatus> ParsePickaxeStatusLine(const QByteArray &line);

/**
 * How long to wait before starting the service again after it ended
 * (contracts C2): nothing after exit 0 (stopped on request) or 73 (another
 * instance runs), at once after 75 (Pickaxe updated itself), else 1 s,
 * doubling up to 60 s, and 1 s again after 10 minutes up.
 */
std::optional<std::chrono::milliseconds>
RestartDelay(int exit_code, bool crashed, std::chrono::seconds uptime,
             std::chrono::milliseconds previous);

/** The status in one line for the Mining tab. */
QString PickaxeStatusText(const PickaxeStatus &status);

/**
 * Pickaxe's always-on P2Pool service, `pickaxe-gui stratum-v2 serve
 * --own-p2pool --service`, run as a child of this node (contracts C2). It is
 * started again when it ends unexpectedly, and stopped by closing its stdin.
 * Its status lines on stdout set lastStatus(); its stderr goes to debug.log.
 */
class PickaxeService : public QObject {
    Q_OBJECT

public:
    PickaxeService(QObject *parent, PickaxeLauncher &launcher);
    ~PickaxeService();

    /** Installs Pickaxe if needed (MINE's consent and download), then runs
     * the service on this node. Does nothing when it already runs. */
    void start();
    /** Closes the service's stdin, waits up to 15 s, then kills it. */
    void stop();
    bool running() const;
    std::optional<PickaxeStatus> lastStatus() const;
    /** Why the service does not run, in one sentence, or empty. */
    QString note() const;
    PickaxeLauncher &launcher() const { return m_launcher; }

Q_SIGNALS:
    void statusChanged();

private:
    void run(const QString &executable);
    void spawn();
    void finished(int exit_code, QProcess::ExitStatus status);
    void readStatus();
    void readLog(bool all);
    void setNote(const QString &note);

    PickaxeLauncher &m_launcher;
    QProcess *m_process{nullptr};
    QTimer *m_restart;
    /** start() was called and stop() was not since. */
    bool m_wanted{false};
    /** Tells a start's install callback whether it is still the latest. */
    quint64 m_generation{0};
    QString m_executable;
    QStringList m_arguments;
    std::chrono::milliseconds m_previous_delay{0};
    QElapsedTimer m_uptime;
    std::optional<PickaxeStatus> m_status;
    QString m_note;
    QByteArray m_stderr;
};
