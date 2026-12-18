// Copyright (c) 2026 The Bitcoin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#pragma once

#include <QObject>

namespace interfaces {
class Node;
}

/** The standardness policy options of OptionsModel. */
class OptionTests : public QObject {
    Q_OBJECT
public:
    explicit OptionTests(interfaces::Node &node) : m_node(node) {}

private Q_SLOTS:
    void init();
    void cleanup();
    void policyChangeAppliesAtOnce();
    void outOfRangeValuesRefused();
    void unchangedValueNotStored();
    void storedKeysReachTheNode();
    void absentKeysSetNothing();
    void commandLinePolicyWins();
    void commandLineWinsWithoutStoredKey();
    void resetClearsPolicyKeys();
    void dialogPresetsApplyOnOk();
    void dialogKeepsOverriddenField();

private:
    interfaces::Node &m_node;
};
