// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#pragma once

#include <QObject>

/** The choice of node, made before any node starts. */
class NodeChoiceTests : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void init();
    void cleanup();
    void defaultIsBchn();
    void knuthCannotBeSelected();
    void savedValueReadBack();
    void nodeLibraryFactoryMatchesChoice();
    void knuthServicesBecomeOptions();
    void knuthServicesAreKept();
};
