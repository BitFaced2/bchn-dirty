// Copyright (c) 2011-2016 The Bitcoin Core developers
// Copyright (c) 2017-2021 The Bitcoin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#pragma once

#include <QDialog>
#include <QValidator>

class OptionsModel;
class PickaxeService;
class QValidatedLineEdit;
struct StandardPolicy;
enum class StandardPolicyPreset;

QT_BEGIN_NAMESPACE
class QDataWidgetMapper;
QT_END_NAMESPACE

namespace Ui {
class OptionsDialog;
}

/** Proxy address widget validator, checks for a valid proxy address. */
class ProxyAddressValidator : public QValidator {
    Q_OBJECT

public:
    explicit ProxyAddressValidator(QObject *parent);

    State validate(QString &input, int &pos) const override;
};

/** Preferences dialog. */
class OptionsDialog : public QDialog {
    Q_OBJECT

public:
    explicit OptionsDialog(QWidget *parent, bool enableWallet);
    ~OptionsDialog();

    enum Tab {
        TAB_MAIN,
        TAB_NETWORK,
    };

    void setModel(OptionsModel *model);
    void setMapper();
    void setCurrentTab(OptionsDialog::Tab tab);
    /** The P2Pool service the Mining tab starts and stops. */
    void setPickaxeService(PickaxeService *service);

private Q_SLOTS:
    /* set OK button state (enabled / disabled) */
    void setOkButtonState(bool fState);
    void on_resetButton_clicked();
    void on_openBitcoinConfButton_clicked();
    void on_okButton_clicked();
    void on_cancelButton_clicked();

    void on_hideTrayIcon_stateChanged(int fState);

    void togglePruneWarning(bool enabled);
    void showRestartWarning(bool fPersistent = false);
    void thirdPartyTxWarning(bool fPersistent = false);
    void clearStatusLabel();
    void updateProxyValidationState();
    /* query the networks, for which the default proxy is used */
    void updateDefaultProxyNets();
    /* set the transaction policy fields to a preset's values */
    void applyPreset(StandardPolicyPreset preset);
    /* check the preset radio that matches the transaction policy fields */
    void updatePresetRadios();
    /* show the state of the P2Pool service on the Mining tab */
    void updateMiningTab();
    /* start or stop the P2Pool service, and keep the choice */
    void runP2PoolClicked(bool checked);
    /* turn the updates of Pickaxe and P2Pool on or off */
    void autoUpdatePickaxeClicked(bool checked);

Q_SIGNALS:
    void proxyIpChecks(QValidatedLineEdit *pUiProxyIp, int nProxyPort);

private:
    StandardPolicy policyFromWidgets() const;

    Ui::OptionsDialog *ui;
    OptionsModel *model;
    QDataWidgetMapper *mapper;
    PickaxeService *m_pickaxe_service{nullptr};
};
