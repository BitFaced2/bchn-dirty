// Copyright (c) 2026 The Bitcoin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/test/optiontests.h>

#include <amount.h>
#include <interfaces/node.h>
#include <policy/policy.h>
#include <qt/optionsdialog.h>
#include <qt/optionsmodel.h>
#include <util/moneystr.h>
#include <util/system.h>

#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSpinBox>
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

//! The Transaction policy tab of an OptionsDialog, found by widget name.
struct PolicyTab {
    explicit PolicyTab(OptionsDialog &dialog)
        : friendly(dialog.findChild<QRadioButton *>("presetFriendly")),
          bchn(dialog.findChild<QRadioButton *>("presetBchn")),
          custom(dialog.findChild<QRadioButton *>("presetCustom")),
          nonstd(dialog.findChild<QCheckBox *>("permitNonStdScripts")),
          size(dialog.findChild<QSpinBox *>("maxStandardTxSize")),
          multisig(dialog.findChild<QCheckBox *>("permitBareMultisig")),
          data(dialog.findChild<QSpinBox *>("dataCarrierSize")),
          dust(dialog.findChild<QSpinBox *>("dustRelayFee")),
          ok(dialog.findChild<QPushButton *>("okButton")),
          overridden(dialog.findChild<QLabel *>("overriddenByCommandLineLabel")) {}
    bool complete() const {
        return friendly && bchn && custom && nonstd && size && multisig &&
               data && dust && ok && overridden;
    }
    QRadioButton *friendly, *bchn, *custom;
    QCheckBox *nonstd;
    QSpinBox *size;
    QCheckBox *multisig;
    QSpinBox *data, *dust;
    QPushButton *ok;
    QLabel *overridden;
};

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
    // What init does with that option
    StandardPolicy started = StandardPolicy::BchnDefaults();
    started.permit_nonstd_scripts = true;
    m_node.setStandardPolicy(started);
    OptionsModel model(m_node);
    QVERIFY(model.isOverridden(OptionsModel::PermitNonStdScripts));
    QVERIFY(model.getOverriddenByCommandLine().contains("-permitnonstdscripts=1"));
    QVERIFY(model.setData(model.index(OptionsModel::PermitNonStdScripts), false));
    QVERIFY(!QSettings().contains("fPermitNonStdScripts"));
    QCOMPARE(m_node.getStandardPolicy().permit_nonstd_scripts, true);
}

void OptionTests::resetClearsPolicyKeys() {
    StoreAllPolicyKeys();
    OptionsModel model(m_node);
    model.Reset();
    for (const char *key : POLICY_KEYS) {
        QVERIFY(!QSettings().contains(key));
    }
}

void OptionTests::dialogPresetsApplyOnOk() {
    OptionsModel model(m_node);
    OptionsDialog dialog(nullptr, /* enableWallet */ false);
    dialog.setModel(&model);
    PolicyTab tab(dialog);
    QVERIFY(tab.complete());

    // Each test starts from the BCHN defaults (see ClearPolicyState)
    QVERIFY(tab.bchn->isChecked());
    QCOMPARE(tab.size->value(), 100000);
    QVERIFY(!tab.nonstd->isChecked());
    QCOMPARE(tab.size->minimum(), 100000);
    QCOMPARE(tab.size->maximum(), 1000000);
    QCOMPARE(tab.data->minimum(), 0);
    QCOMPARE(tab.data->maximum(), 1000000);
    QCOMPARE(tab.dust->minimum(), 1);
    QCOMPARE(tab.dust->maximum(), 100000);

    tab.friendly->click();
    QVERIFY(tab.friendly->isChecked());
    QCOMPARE(tab.size->value(), 1000000);
    QVERIFY(tab.nonstd->isChecked());
    QVERIFY(tab.multisig->isChecked());
    QCOMPARE(tab.data->value(), 223);
    QCOMPARE(tab.dust->value(), 1000);
    // Nothing reaches the node before OK
    QVERIFY(m_node.getStandardPolicy() == StandardPolicy::BchnDefaults());
    tab.ok->click();
    QVERIFY(m_node.getStandardPolicy() == StandardPolicy::NonStandardFriendly());

    // A value that matches no preset checks "Custom"
    OptionsDialog dialog2(nullptr, false);
    dialog2.setModel(&model);
    PolicyTab tab2(dialog2);
    QVERIFY(tab2.complete());
    QVERIFY(tab2.friendly->isChecked());
    tab2.data->setValue(80);
    QVERIFY(tab2.custom->isChecked());
    tab2.data->setValue(223);
    QVERIFY(tab2.friendly->isChecked());
    tab2.data->setValue(80);
    tab2.ok->click();
    QCOMPARE(m_node.getStandardPolicy().max_datacarrier_bytes, 80u);
    QCOMPARE(m_node.getStandardPolicy().max_tx_size, 1000000u);

    // "BCHN defaults" brings every field back
    OptionsDialog dialog3(nullptr, false);
    dialog3.setModel(&model);
    PolicyTab tab3(dialog3);
    QVERIFY(tab3.complete());
    QVERIFY(tab3.custom->isChecked());
    tab3.bchn->click();
    QVERIFY(tab3.bchn->isChecked());
    tab3.ok->click();
    QVERIFY(m_node.getStandardPolicy() == StandardPolicy::BchnDefaults());
}

void OptionTests::dialogKeepsOverriddenField() {
    gArgs.ForceSetArg("-maxstandardtxsize", "300000");
    // What init does with that option
    StandardPolicy started = StandardPolicy::BchnDefaults();
    started.max_tx_size = 300000;
    m_node.setStandardPolicy(started);

    OptionsModel model(m_node);
    OptionsDialog dialog(nullptr, false);
    dialog.setModel(&model);
    PolicyTab tab(dialog);
    QVERIFY(tab.complete());
    QVERIFY(!tab.size->isEnabled());
    QCOMPARE(tab.size->value(), 300000);
    QVERIFY(tab.size->toolTip().contains("-maxstandardtxsize"));
    QVERIFY(tab.overridden->text().contains("-maxstandardtxsize=300000"));
    QVERIFY(tab.nonstd->isEnabled());
    QVERIFY(tab.custom->isChecked());

    // A preset changes the other fields only
    tab.friendly->click();
    QCOMPARE(tab.size->value(), 300000);
    QVERIFY(tab.nonstd->isChecked());
    QVERIFY(tab.custom->isChecked());
    tab.ok->click();
    QCOMPARE(m_node.getStandardPolicy().max_tx_size, 300000u);
    QVERIFY(m_node.getStandardPolicy().permit_nonstd_scripts);
    QVERIFY(!QSettings().contains("nMaxStandardTxSize"));
}
