// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#pragma once

#include <QObject>

/** MINE's shared launch settings and the P2Pool service Pickaxe runs. */
class PickaxeServiceTests : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void torEnvironmentNone();
    void torEnvironmentOnionOnly();
    void torEnvironmentMixedIsNotTorOnly();
    void torEnvironmentCustomControlAndPassword();
    void parseStatusLine();
    void restartDelays();
    void statusText();
    void serviceNotOfferedOffNetwork();
};
