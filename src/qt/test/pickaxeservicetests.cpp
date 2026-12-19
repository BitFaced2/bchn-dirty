// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#include <qt/test/pickaxeservicetests.h>

#include <chainparams.h>
#include <qt/optionsdialog.h>
#include <qt/pickaxelauncher.h>
#include <qt/pickaxeservice.h>

#include <QCheckBox>
#include <QLabel>
#include <QTest>

#include <chrono>

namespace {
using Pairs = QList<QPair<QString, QString>>;
using namespace std::chrono_literals;

// The example status line of contracts C2.
const QByteArray C2_EXAMPLE =
    "pickaxe-status {\"pickaxe\": \"0.0.9\", \"p2pool\": \"v0.0.2-alpha\", "
    "\"signed\": true, \"state\": \"starting\", \"auto_update\": true, "
    "\"last_update\": null}\n";

//! The restart delay in ms, or -1 for no restart.
long long Delay(int exit_code, bool crashed, std::chrono::seconds uptime,
                std::chrono::milliseconds previous) {
    const auto delay = RestartDelay(exit_code, crashed, uptime, previous);
    return delay ? delay->count() : -1;
}
} // namespace

void PickaxeServiceTests::torEnvironmentNone() {
    QCOMPARE(TorEnvironment({}, "", ""), Pairs{});
}

void PickaxeServiceTests::torEnvironmentOnionOnly() {
    const Pairs expected{{"PICKAXE_P2POOL_ONLYNET", "onion"},
                         {"PICKAXE_TOR_CONTROL", "127.0.0.1:9051"}};
    QCOMPARE(TorEnvironment({"onion"}, "", ""), expected);
    // Every entry Tor, named twice, is still Tor only.
    QCOMPARE(TorEnvironment({"onion", "onion"}, "", ""), expected);
}

void PickaxeServiceTests::torEnvironmentMixedIsNotTorOnly() {
    QCOMPARE(TorEnvironment({"onion", "ipv4"}, "", ""), Pairs{});
    QCOMPARE(TorEnvironment({"ipv6", "onion"}, "", ""), Pairs{});
    QCOMPARE(TorEnvironment({"ipv4"}, "10.0.0.2:9151", "pw"), Pairs{});
}

void PickaxeServiceTests::torEnvironmentCustomControlAndPassword() {
    const Pairs expected{{"PICKAXE_P2POOL_ONLYNET", "onion"},
                         {"PICKAXE_TOR_CONTROL", "10.0.0.2:9151"},
                         {"PICKAXE_TOR_PASSWORD", "pw"}};
    QCOMPARE(TorEnvironment({"onion"}, "10.0.0.2:9151", "pw"), expected);
}

void PickaxeServiceTests::parseStatusLine() {
    const std::optional<PickaxeStatus> example =
        ParsePickaxeStatusLine(C2_EXAMPLE);
    QVERIFY(example);
    QCOMPARE(example->pickaxe, QString("0.0.9"));
    QCOMPARE(example->p2pool, QString("v0.0.2-alpha"));
    QCOMPARE(example->signed_release, true);
    QCOMPARE(example->state, QString("starting"));
    QCOMPARE(example->auto_update, true);
    QVERIFY(!example->last_update);
    // Without its line end, as the last line before the pipe closes.
    QVERIFY(ParsePickaxeStatusLine(C2_EXAMPLE.trimmed()));
    // Not a status line, or bad JSON after the prefix.
    QVERIFY(!ParsePickaxeStatusLine("hello\n"));
    QVERIFY(!ParsePickaxeStatusLine("pickaxe-status {not json\n"));
    QVERIFY(!ParsePickaxeStatusLine("pickaxe-status [1, 2]\n"));
    QVERIFY(!ParsePickaxeStatusLine("pickaxe-status\n"));
    QVERIFY(!ParsePickaxeStatusLine(" " + C2_EXAMPLE));
    // A missing or mistyped key, or an unknown state.
    QByteArray no_state = C2_EXAMPLE;
    no_state.replace("\"state\": \"starting\", ", "");
    QVERIFY(!ParsePickaxeStatusLine(no_state));
    QByteArray no_last_update = C2_EXAMPLE;
    no_last_update.replace(", \"last_update\": null", "");
    QVERIFY(!ParsePickaxeStatusLine(no_last_update));
    QByteArray signed_text = C2_EXAMPLE;
    signed_text.replace("\"signed\": true", "\"signed\": \"yes\"");
    QVERIFY(!ParsePickaxeStatusLine(signed_text));
    QByteArray sleeping = C2_EXAMPLE;
    sleeping.replace("\"starting\"", "\"sleeping\"");
    QVERIFY(!ParsePickaxeStatusLine(sleeping));
    // Every state of the contract parses; "rolled back" with a space does not.
    for (const char *state :
         {"starting", "running", "updating", "rolled-back", "stopping"}) {
        QByteArray line = C2_EXAMPLE;
        line.replace("\"starting\"", QByteArray("\"") + state + "\"");
        const std::optional<PickaxeStatus> status = ParsePickaxeStatusLine(line);
        QVERIFY(status);
        QCOMPARE(status->state, QString(state));
    }
    QByteArray spaced = C2_EXAMPLE;
    spaced.replace("\"starting\"", "\"rolled back\"");
    QVERIFY(!ParsePickaxeStatusLine(spaced));
    // p2pool is null until P2Pool is installed.
    QByteArray no_p2pool = C2_EXAMPLE;
    no_p2pool.replace("\"v0.0.2-alpha\"", "null");
    const std::optional<PickaxeStatus> uninstalled =
        ParsePickaxeStatusLine(no_p2pool);
    QVERIFY(uninstalled);
    QVERIFY(uninstalled->p2pool.isEmpty());
    // The update sentence round-trips.
    QByteArray updated = C2_EXAMPLE;
    updated.replace(
        "\"last_update\": null",
        "\"last_update\": \"Updated P2Pool v0.0.1-alpha to v0.0.2-alpha\"");
    const std::optional<PickaxeStatus> after = ParsePickaxeStatusLine(updated);
    QVERIFY(after);
    QVERIFY(after->last_update);
    QCOMPARE(*after->last_update,
             QString("Updated P2Pool v0.0.1-alpha to v0.0.2-alpha"));
}

void PickaxeServiceTests::restartDelays() {
    // Successive crashes from the first: 1 s, doubling, at most 60 s.
    std::chrono::milliseconds previous = 0ms;
    for (const long long expected :
         {1000, 2000, 4000, 8000, 16000, 32000, 60000, 60000}) {
        QCOMPARE(Delay(1, false, 5s, previous), expected);
        previous = std::chrono::milliseconds(expected);
    }
    // A signal (kill -9) counts as a crash, whatever the exit code reads.
    QCOMPARE(Delay(0, true, 5s, 0ms), 1000LL);
    QCOMPARE(Delay(73, true, 5s, 4000ms), 8000LL);
    // The backoff starts again after 10 minutes up, and not a second before.
    QCOMPARE(Delay(1, false, 600s, 32000ms), 1000LL);
    QCOMPARE(Delay(1, false, 599s, 32000ms), 60000LL);
    QCOMPARE(Delay(1, false, 599s, 16000ms), 32000LL);
    // Exit codes of contracts C2.
    QCOMPARE(Delay(75, false, 5s, 8000ms), 0LL);
    QCOMPARE(Delay(0, false, 5s, 8000ms), -1LL);
    QCOMPARE(Delay(73, false, 5s, 0ms), -1LL);
    QCOMPARE(Delay(74, false, 5s, 0ms), 1000LL);
    QCOMPARE(Delay(76, false, 5s, 0ms), 1000LL);
}

void PickaxeServiceTests::statusText() {
    PickaxeStatus status;
    status.pickaxe = "0.0.9";
    status.p2pool = "v0.0.2-alpha";
    status.signed_release = true;
    status.state = "running";
    status.auto_update = true;
    status.last_update = QString("Updated P2Pool v0.0.1-alpha to v0.0.2-alpha");
    QCOMPARE(PickaxeStatusText(status),
             QString("P2Pool v0.0.2-alpha (signed), running. Pickaxe 0.0.9. "
                     "Last update: Updated P2Pool v0.0.1-alpha to "
                     "v0.0.2-alpha"));
    status.signed_release = false;
    status.state = "rolled-back";
    status.last_update.reset();
    QCOMPARE(PickaxeStatusText(status),
             QString("P2Pool v0.0.2-alpha (unsigned), rolled back. Pickaxe "
                     "0.0.9."));
    status.p2pool.clear();
    status.state = "starting";
    QCOMPARE(PickaxeStatusText(status),
             QString("P2Pool not installed yet, starting. Pickaxe 0.0.9."));
}

void PickaxeServiceTests::serviceNotOfferedOffNetwork() {
    SelectParams(CBaseChainParams::REGTEST);
    QCOMPARE(PickaxeLauncher::network(), QString());
    OptionsDialog dialog(nullptr, /* enableWallet */ false);
    QCheckBox *run = dialog.findChild<QCheckBox *>("runP2Pool");
    QCheckBox *update = dialog.findChild<QCheckBox *>("autoUpdatePickaxe");
    QLabel *status = dialog.findChild<QLabel *>("p2poolStatus");
    QVERIFY(run && update && status);
    QVERIFY(!run->isEnabled());
    QCOMPARE(run->toolTip(), QString("Pickaxe mines on mainnet and Chipnet only"));
    QVERIFY(!update->isEnabled());
    QCOMPARE(status->text(), QString("Pickaxe mines on mainnet and Chipnet only"));
    // Still not offered with a service to start.
    dialog.setPickaxeService(nullptr);
    QVERIFY(!run->isEnabled());
}
