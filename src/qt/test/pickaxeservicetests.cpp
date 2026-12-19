// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#include <qt/test/pickaxeservicetests.h>

#include <qt/pickaxelauncher.h>

#include <QTest>

namespace {
using Pairs = QList<QPair<QString, QString>>;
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
