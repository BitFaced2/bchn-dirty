// Copyright (c) 2026 The Bitcoin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/test/optiontests.h>

#include <amount.h>
#include <interfaces/node.h>
#include <policy/policy.h>
#include <qt/optionsmodel.h>
#include <util/moneystr.h>
#include <util/system.h>

#include <QSettings>
#include <QTest>

namespace {
const char *const POLICY_KEYS[] = {"nMaxStandardTxSize", "fPermitNonStdScripts",
                                   "fPermitBareMultisig", "nDataCarrierSize",
                                   "nDustRelayFeePerKB"};
const char *const POLICY_ARGS[] = {"-maxstandardtxsize", "-permitnonstdscripts",
                                   "-permitbaremultisig", "-datacarriersize",
                                   "-dustrelayfee"};
const OptionsModel::OptionID POLICY_IDS[] = {
    OptionsModel::MaxStandardTxSize, OptionsModel::PermitNonStdScripts,
    OptionsModel::PermitBareMultisig, OptionsModel::DataCarrierSize,
    OptionsModel::DustRelayFeePerKB};

void ClearPolicyState() {
    QSettings settings;
    for (const char *key : POLICY_KEYS) {
        settings.remove(key);
    }
    for (const char *arg : POLICY_ARGS) {
        gArgs.ClearArg(arg);
    }
    SetStandardPolicy(StandardPolicy::BchnDefaults());
}

void StoreAllPolicyKeys() {
    QSettings settings;
    settings.setValue("nMaxStandardTxSize", 700000);
    settings.setValue("fPermitNonStdScripts", true);
    settings.setValue("fPermitBareMultisig", false);
    settings.setValue("nDataCarrierSize", 80);
    settings.setValue("nDustRelayFeePerKB", qint64(2000));
}
} // namespace

void OptionTests::init() {
    ClearPolicyState();
}

void OptionTests::cleanup() {
    ClearPolicyState();
}

void OptionTests::policyChangeAppliesAtOnce() {
    OptionsModel model(m_node);
    for (const OptionsModel::OptionID id : POLICY_IDS) {
        QVERIFY(!model.isOverridden(id));
    }

    QVERIFY(model.setData(model.index(OptionsModel::MaxStandardTxSize), 500000));
    QCOMPARE(m_node.getStandardPolicy().max_tx_size, 500000u);
    QCOMPARE(QSettings().value("nMaxStandardTxSize").toInt(), 500000);
    QCOMPARE(model.data(model.index(OptionsModel::MaxStandardTxSize), Qt::EditRole).toInt(), 500000);

    QVERIFY(model.setData(model.index(OptionsModel::PermitNonStdScripts), true));
    QVERIFY(m_node.getStandardPolicy().permit_nonstd_scripts);
    QCOMPARE(QSettings().value("fPermitNonStdScripts").toBool(), true);
    QCOMPARE(model.data(model.index(OptionsModel::PermitNonStdScripts), Qt::EditRole).toBool(), true);

    QVERIFY(model.setData(model.index(OptionsModel::PermitBareMultisig), false));
    QVERIFY(!m_node.getStandardPolicy().permit_bare_multisig);
    QCOMPARE(QSettings().value("fPermitBareMultisig").toBool(), false);
    QCOMPARE(model.data(model.index(OptionsModel::PermitBareMultisig), Qt::EditRole).toBool(), false);

    QVERIFY(model.setData(model.index(OptionsModel::DataCarrierSize), 80));
    QCOMPARE(m_node.getStandardPolicy().max_datacarrier_bytes, 80u);
    QCOMPARE(QSettings().value("nDataCarrierSize").toInt(), 80);
    QCOMPARE(model.data(model.index(OptionsModel::DataCarrierSize), Qt::EditRole).toInt(), 80);

    QVERIFY(model.setData(model.index(OptionsModel::DustRelayFeePerKB), qint64(2000)));
    QVERIFY(m_node.getStandardPolicy().dust_relay_fee == CFeeRate(2000 * SATOSHI));
    QCOMPARE(QSettings().value("nDustRelayFeePerKB").toLongLong(), qint64(2000));
    QCOMPARE(model.data(model.index(OptionsModel::DustRelayFeePerKB), Qt::EditRole).toLongLong(), qint64(2000));

    // Each change left the other fields as they were
    StandardPolicy expected = StandardPolicy::BchnDefaults();
    expected.max_tx_size = 500000;
    expected.permit_nonstd_scripts = true;
    expected.permit_bare_multisig = false;
    expected.max_datacarrier_bytes = 80;
    expected.dust_relay_fee = CFeeRate(2000 * SATOSHI);
    QVERIFY(m_node.getStandardPolicy() == expected);

    // No restart is needed
    QVERIFY(!model.isRestartRequired());
}

void OptionTests::outOfRangeValuesRefused() {
    OptionsModel model(m_node);
    const QModelIndex size = model.index(OptionsModel::MaxStandardTxSize);
    QVERIFY(!model.setData(size, 99999));
    QCOMPARE(m_node.getStandardPolicy().max_tx_size, 100000u);
    QVERIFY(!QSettings().contains("nMaxStandardTxSize"));
    QVERIFY(model.setData(size, 100000));
    QCOMPARE(m_node.getStandardPolicy().max_tx_size, 100000u);
    QVERIFY(model.setData(size, 1000000));
    QCOMPARE(m_node.getStandardPolicy().max_tx_size, 1000000u);
    QVERIFY(!model.setData(size, 1000001));
    QCOMPARE(m_node.getStandardPolicy().max_tx_size, 1000000u);
    QCOMPARE(QSettings().value("nMaxStandardTxSize").toInt(), 1000000);

    const QModelIndex data_size = model.index(OptionsModel::DataCarrierSize);
    QVERIFY(!model.setData(data_size, -1));
    QCOMPARE(m_node.getStandardPolicy().max_datacarrier_bytes, 223u);
    QVERIFY(model.setData(data_size, 0));
    QCOMPARE(m_node.getStandardPolicy().max_datacarrier_bytes, 0u);
    QVERIFY(model.setData(data_size, 1000000));
    QCOMPARE(m_node.getStandardPolicy().max_datacarrier_bytes, 1000000u);
    QVERIFY(!model.setData(data_size, 1000001));
    QCOMPARE(m_node.getStandardPolicy().max_datacarrier_bytes, 1000000u);

    const QModelIndex dust = model.index(OptionsModel::DustRelayFeePerKB);
    QVERIFY(!model.setData(dust, qint64(0)));
    QVERIFY(m_node.getStandardPolicy().dust_relay_fee == CFeeRate(DUST_RELAY_TX_FEE));
    QVERIFY(!QSettings().contains("nDustRelayFeePerKB"));
    QVERIFY(model.setData(dust, qint64(1)));
    QVERIFY(m_node.getStandardPolicy().dust_relay_fee == CFeeRate(1 * SATOSHI));

    QVERIFY(!model.setData(size, QString("not a number")));
    QCOMPARE(m_node.getStandardPolicy().max_tx_size, 1000000u);
}

void OptionTests::unchangedValueNotStored() {
    OptionsModel model(m_node);
    // The live policy is the BCHN defaults; submitting the same values, as
    // the dialog does on OK, stores nothing
    const StandardPolicy defaults = StandardPolicy::BchnDefaults();
    QVERIFY(model.setData(model.index(OptionsModel::MaxStandardTxSize), int(defaults.max_tx_size)));
    QVERIFY(model.setData(model.index(OptionsModel::PermitNonStdScripts), defaults.permit_nonstd_scripts));
    QVERIFY(model.setData(model.index(OptionsModel::PermitBareMultisig), defaults.permit_bare_multisig));
    QVERIFY(model.setData(model.index(OptionsModel::DataCarrierSize), int(defaults.max_datacarrier_bytes)));
    QVERIFY(model.setData(model.index(OptionsModel::DustRelayFeePerKB),
                          qint64(defaults.dust_relay_fee.GetFeePerK() / SATOSHI)));
    for (const char *key : POLICY_KEYS) {
        QVERIFY(!QSettings().contains(key));
    }
    QVERIFY(m_node.getStandardPolicy() == defaults);
}

void OptionTests::storedKeysReachTheNode() {
    StoreAllPolicyKeys();
    OptionsModel model(m_node);
    for (const OptionsModel::OptionID id : POLICY_IDS) {
        QVERIFY(!model.isOverridden(id));
    }
    QVERIFY(!model.getOverriddenByCommandLine().contains("-maxstandardtxsize"));
    // init.cpp reads these options when the node starts
    QCOMPARE(gArgs.GetArg("-maxstandardtxsize", ""), std::string("700000"));
    QCOMPARE(gArgs.GetBoolArg("-permitnonstdscripts", false), true);
    QCOMPARE(gArgs.GetBoolArg("-permitbaremultisig", true), false);
    QCOMPARE(gArgs.GetArg("-datacarriersize", ""), std::string("80"));
    Amount dust;
    QVERIFY(ParseMoney(gArgs.GetArg("-dustrelayfee", ""), dust));
    QVERIFY(dust == 2000 * SATOSHI);
}

void OptionTests::absentKeysSetNothing() {
    OptionsModel model(m_node);
    // Nothing is set, so the per-network default applies
    for (const char *arg : POLICY_ARGS) {
        QVERIFY(!gArgs.IsArgSet(arg));
    }
    for (const OptionsModel::OptionID id : POLICY_IDS) {
        QVERIFY(!model.isOverridden(id));
    }
}

void OptionTests::commandLinePolicyWins() {
    QSettings().setValue("nMaxStandardTxSize", 700000);
    gArgs.ForceSetArg("-maxstandardtxsize", "300000");
    OptionsModel model(m_node);
    QVERIFY(model.isOverridden(OptionsModel::MaxStandardTxSize));
    QVERIFY(model.getOverriddenByCommandLine().contains("-maxstandardtxsize=300000"));
    QVERIFY(!model.isOverridden(OptionsModel::PermitNonStdScripts));
    QVERIFY(!model.isOverridden(OptionsModel::DataCarrierSize));

    m_node.setStandardPolicy(StandardPolicy::BchnDefaults());
    QVERIFY(model.setData(model.index(OptionsModel::MaxStandardTxSize), 900000));
    QCOMPARE(m_node.getStandardPolicy().max_tx_size, 100000u);
    QCOMPARE(QSettings().value("nMaxStandardTxSize").toInt(), 700000);
    QCOMPARE(gArgs.GetArg("-maxstandardtxsize", ""), std::string("300000"));

    // An option that is not overridden still changes at once
    QVERIFY(model.setData(model.index(OptionsModel::DataCarrierSize), 80));
    QCOMPARE(m_node.getStandardPolicy().max_datacarrier_bytes, 80u);
}

void OptionTests::commandLineWinsWithoutStoredKey() {
    gArgs.ForceSetArg("-permitnonstdscripts", "1");
    OptionsModel model(m_node);
    QVERIFY(model.isOverridden(OptionsModel::PermitNonStdScripts));
    QVERIFY(model.getOverriddenByCommandLine().contains("-permitnonstdscripts=1"));
    QVERIFY(model.setData(model.index(OptionsModel::PermitNonStdScripts), false));
    QVERIFY(!QSettings().contains("fPermitNonStdScripts"));
    QCOMPARE(m_node.getStandardPolicy().permit_nonstd_scripts, false);
}

void OptionTests::resetClearsPolicyKeys() {
    StoreAllPolicyKeys();
    OptionsModel model(m_node);
    model.Reset();
    for (const char *key : POLICY_KEYS) {
        QVERIFY(!QSettings().contains(key));
    }
}
