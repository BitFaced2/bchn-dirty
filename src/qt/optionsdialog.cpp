// Copyright (c) 2011-2016 The Bitcoin Core developers
// Copyright (c) 2017-2023 The Bitcoin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#if defined(HAVE_CONFIG_H)
#include <config/bitcoin-config.h>
#endif

#include <qt/forms/ui_optionsdialog.h>
#include <qt/optionsdialog.h>

#include <interfaces/node.h>
#include <netbase.h>
#include <policy/policy.h>
#include <qt/bitcoinunits.h>
#include <qt/guiutil.h>
#include <qt/nodechooser.h>
#include <qt/optionsmodel.h>
#include <qt/pickaxelauncher.h>
#include <qt/pickaxeservice.h>
#include <txdb.h>       // for -dbcache defaults
#include <validation.h> // for MIN_DISK_SPACE_FOR_BLOCK_FILES

#include <QApplication>
#include <QButtonGroup>
#include <QDataWidgetMapper>
#include <QDir>
#include <QFileInfo>
#include <QIntValidator>
#include <QLocale>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QStandardItemModel>
#include <QSystemTrayIcon>
#include <QTimer>

OptionsDialog::OptionsDialog(QWidget *parent, bool enableWallet)
    : QDialog(parent), ui(new Ui::OptionsDialog), model(nullptr),
      mapper(nullptr) {
    ui->setupUi(this);

    /* Main elements init */
    ui->databaseCache->setMinimum(nMinDbCache);
    ui->databaseCache->setMaximum(nMaxDbCache);
    static const uint64_t GiB = 1024 * 1024 * 1024;
    static const uint64_t nMinDiskSpace =
        MIN_DISK_SPACE_FOR_BLOCK_FILES / GiB +
                (MIN_DISK_SPACE_FOR_BLOCK_FILES % GiB)
            ? 1
            : 0;
    ui->pruneSize->setMinimum(nMinDiskSpace);
    ui->threadsScriptVerif->setMinimum(-GetNumCores());
    ui->threadsScriptVerif->setMaximum(GetNumCores());
    ui->pruneWarning->setVisible(false);
    ui->pruneWarning->setStyleSheet("QLabel { color: #E85D6B; }");

    ui->pruneSize->setEnabled(false);
    connect(ui->prune, &QPushButton::toggled, ui->pruneSize,
            &QWidget::setEnabled);

    /* The node, chosen before it starts (qt/nodechooser.h). A change is kept
     * on OK and applies after a restart; read only while one node alone can
     * run. */
    ui->nodeImplementation->setToolTip(
        ui->nodeImplementation->toolTip().arg(PACKAGE_NAME));
    int runnable = 0;
    const auto backends = interfaces::ListNodeLibraryBackends();
    for (const auto &backend : backends) {
        const QString key = QString::fromLatin1(backend.key);
        const QString name = QString::fromUtf8(backend.display_name);
        const QString label =
            backend.isAvailable() ? name : tr("%1 (cannot run here)").arg(name);
        ui->nodeImplementation->addItem(label, key);
        ui->nodeImplementation->setItemData(
            ui->nodeImplementation->count() - 1, NodeChoice::Note(key),
            Qt::ToolTipRole);
        if (backend.isAvailable()) {
            ++runnable;
        }
    }
    if (auto *items = qobject_cast<QStandardItemModel *>(
            ui->nodeImplementation->model())) {
        for (int row = 0; row < ui->nodeImplementation->count(); ++row) {
            const bool available = NodeChoice::IsAvailable(
                ui->nodeImplementation->itemData(row).toString());
            items->item(row)->setEnabled(available);
        }
    }
    ui->nodeImplementation->setCurrentIndex(
        ui->nodeImplementation->findData(NodeChoice::Current()));
    ui->nodeImplementation->setEnabled(runnable > 1);
    const QString knuth = QString::fromLatin1(NodeChoice::KNUTH);
    ui->knuthServices->setVisible(NodeChoice::IsAvailable(knuth));
    for (const NodeChoice::KnuthService &service : NodeChoice::KNUTH_SERVICES) {
        findChild<QCheckBox *>(service.key)
            ->setChecked(QSettings().value(service.key, false).toBool());
    }
    const auto update_services = [this, knuth] {
        ui->knuthServices->setEnabled(
            ui->nodeImplementation->currentData().toString() == knuth);
    };
    connect(ui->nodeImplementation,
            static_cast<void (QComboBox::*)(int)>(
                &QComboBox::currentIndexChanged),
            this, update_services);
    update_services();

/* Network elements init */
#ifndef USE_UPNP
    ui->mapPortUpnp->setEnabled(false);
#endif
#ifndef USE_NATPMP
    ui->mapPortNatpmp->setEnabled(false);
#endif
    connect(this, &QDialog::accepted, [this]() {
        QSettings settings;
        model->node().mapPort(settings.value("fUseUPnP").toBool(), settings.value("fUseNatpmp").toBool());
    });

    ui->proxyIp->setEnabled(false);
    ui->proxyPort->setEnabled(false);
    ui->proxyPort->setValidator(new QIntValidator(1, 65535, this));

    ui->proxyIpTor->setEnabled(false);
    ui->proxyPortTor->setEnabled(false);
    ui->proxyPortTor->setValidator(new QIntValidator(1, 65535, this));

    connect(ui->connectSocks, &QPushButton::toggled, ui->proxyIp,
            &QWidget::setEnabled);
    connect(ui->connectSocks, &QPushButton::toggled, ui->proxyPort,
            &QWidget::setEnabled);
    connect(ui->connectSocks, &QPushButton::toggled, this,
            &OptionsDialog::updateProxyValidationState);

    connect(ui->connectSocksTor, &QPushButton::toggled, ui->proxyIpTor,
            &QWidget::setEnabled);
    connect(ui->connectSocksTor, &QPushButton::toggled, ui->proxyPortTor,
            &QWidget::setEnabled);
    connect(ui->connectSocksTor, &QPushButton::toggled, this,
            &OptionsDialog::updateProxyValidationState);

    /* Transaction policy elements init */
    ui->maxStandardTxSize->setMinimum(MIN_STANDARD_TX_SIZE_SETTING);
    ui->maxStandardTxSize->setMaximum(MAX_STANDARD_TX_SIZE_SETTING);
    ui->dataCarrierSize->setMinimum(0);
    ui->dataCarrierSize->setMaximum(MAX_TX_SIZE);
    QButtonGroup *presets = new QButtonGroup(this);
    presets->addButton(ui->presetFriendly);
    presets->addButton(ui->presetBchn);
    presets->addButton(ui->presetCustom);
    // "Custom" only shows that the fields match no preset
    ui->presetCustom->setAttribute(Qt::WA_TransparentForMouseEvents);
    ui->presetCustom->setFocusPolicy(Qt::NoFocus);
    connect(ui->presetFriendly, &QRadioButton::clicked, [this] {
        applyPreset(StandardPolicyPreset::NonStandardFriendly);
    });
    connect(ui->presetBchn, &QRadioButton::clicked,
            [this] { applyPreset(StandardPolicyPreset::BchnDefaults); });
    for (QCheckBox *box : {ui->permitNonStdScripts, ui->permitBareMultisig}) {
        connect(box, &QCheckBox::toggled, this,
                &OptionsDialog::updatePresetRadios);
    }
    for (QSpinBox *box :
         {ui->maxStandardTxSize, ui->dataCarrierSize, ui->dustRelayFee}) {
        connect(box,
                static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged),
                this, &OptionsDialog::updatePresetRadios);
    }

    /* Mining elements init: these apply at once, not on OK */
    {
        QSettings settings;
        ui->runP2Pool->setChecked(
            settings.value(PICKAXE_RUN_P2POOL_KEY, false).toBool());
        ui->autoUpdatePickaxe->setChecked(
            settings.value(PICKAXE_AUTO_UPDATE_KEY, true).toBool());
    }
    connect(ui->runP2Pool, &QCheckBox::clicked, this,
            &OptionsDialog::runP2PoolClicked);
    connect(ui->autoUpdatePickaxe, &QCheckBox::clicked, this,
            &OptionsDialog::autoUpdatePickaxeClicked);
    updateMiningTab();

    /* Window elements init */
#ifdef Q_OS_MAC
    /* remove Window tab on Mac */
    ui->tabWidget->removeTab(ui->tabWidget->indexOf(ui->tabWindow));
#endif

    /* remove Wallet tab in case of -disablewallet */
    if (!enableWallet) {
        ui->tabWidget->removeTab(ui->tabWidget->indexOf(ui->tabWallet));
    }

    /* Display elements init */
    QDir translations(":translations");

    ui->bitcoinAtStartup->setToolTip(
        ui->bitcoinAtStartup->toolTip().arg(PACKAGE_NAME));
    ui->bitcoinAtStartup->setText(
        ui->bitcoinAtStartup->text().arg(PACKAGE_NAME));

    ui->openBitcoinConfButton->setToolTip(
        ui->openBitcoinConfButton->toolTip().arg(PACKAGE_NAME));

    ui->lang->setToolTip(ui->lang->toolTip().arg(PACKAGE_NAME));
    ui->lang->addItem(QString("(") + tr("default") + QString(")"),
                      QVariant(""));
    for (const QString &langStr : translations.entryList()) {
        QLocale locale(langStr);

        /** check if the locale name consists of 2 parts (language_country) */
        if (langStr.contains("_")) {
            /** display language strings as "native language - native country
             * (locale name)", e.g. "Deutsch - Deutschland (de)" */
            ui->lang->addItem(locale.nativeLanguageName() + QString(" - ") +
                                  locale.nativeCountryName() + QString(" (") +
                                  langStr + QString(")"),
                              QVariant(langStr));
        } else {
            /** display language strings as "native language (locale name)",
             * e.g. "Deutsch (de)" */
            ui->lang->addItem(locale.nativeLanguageName() + QString(" (") +
                                  langStr + QString(")"),
                              QVariant(langStr));
        }
    }
    ui->thirdPartyTxUrls->setPlaceholderText("https://example.com/tx/%s");

    ui->unit->setModel(new BitcoinUnits(this));

    /* Widget-to-option mapper */
    mapper = new QDataWidgetMapper(this);
    mapper->setSubmitPolicy(QDataWidgetMapper::ManualSubmit);
    mapper->setOrientation(Qt::Vertical);

    GUIUtil::ItemDelegate *delegate = new GUIUtil::ItemDelegate(mapper);
    connect(delegate, &GUIUtil::ItemDelegate::keyEscapePressed, this,
            &OptionsDialog::reject);
    mapper->setItemDelegate(delegate);

    /* setup/change UI elements when proxy IPs are invalid/valid */
    ui->proxyIp->setCheckValidator(new ProxyAddressValidator(parent));
    ui->proxyIpTor->setCheckValidator(new ProxyAddressValidator(parent));
    connect(ui->proxyIp, &QValidatedLineEdit::validationDidChange, this,
            &OptionsDialog::updateProxyValidationState);
    connect(ui->proxyIpTor, &QValidatedLineEdit::validationDidChange, this,
            &OptionsDialog::updateProxyValidationState);
    connect(ui->proxyPort, &QLineEdit::textChanged, this,
            &OptionsDialog::updateProxyValidationState);
    connect(ui->proxyPortTor, &QLineEdit::textChanged, this,
            &OptionsDialog::updateProxyValidationState);

    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        ui->hideTrayIcon->setChecked(true);
        ui->hideTrayIcon->setEnabled(false);
        ui->minimizeToTray->setChecked(false);
        ui->minimizeToTray->setEnabled(false);
    }
}

OptionsDialog::~OptionsDialog() {
    delete ui;
}

void OptionsDialog::setModel(OptionsModel *_model) {
    this->model = _model;

    if (_model) {
        /* check if client restart is needed and show persistent message */
        if (_model->isRestartRequired()) {
            showRestartWarning(true);
        }

        QString strLabel = _model->getOverriddenByCommandLine();
        if (strLabel.isEmpty()) {
            strLabel = tr("none");
        }
        ui->overriddenByCommandLineLabel->setText(strLabel);

        mapper->setModel(_model);
        setMapper();
        mapper->toFirst();

        updateDefaultProxyNets();

        /* A transaction policy value from the command line or bitcoin.conf
         * wins: show it, but do not let the user change it here */
        const std::pair<QWidget *, std::pair<OptionsModel::OptionID,
                                             const char *>>
            policy_widgets[] = {
                {ui->maxStandardTxSize,
                 {OptionsModel::MaxStandardTxSize, "-maxstandardtxsize"}},
                {ui->permitNonStdScripts,
                 {OptionsModel::PermitNonStdScripts, "-permitnonstdscripts"}},
                {ui->permitBareMultisig,
                 {OptionsModel::PermitBareMultisig, "-permitbaremultisig"}},
                {ui->dataCarrierSize,
                 {OptionsModel::DataCarrierSize, "-datacarriersize"}},
                {ui->dustRelayFee,
                 {OptionsModel::DustRelayFeePerKB, "-dustrelayfee"}},
            };
        for (const auto &[widget, option] : policy_widgets) {
            if (_model->isOverridden(option.first)) {
                widget->setEnabled(false);
                widget->setToolTip(
                    tr("Set by %1 on the command line or in bitcoin.conf")
                        .arg(option.second));
            }
        }
        updatePresetRadios();
    }

    /* warn when one of the following settings changes by user action (placed
     * here so init via mapper doesn't trigger them) */

    /* Main */
    connect(ui->prune, &QCheckBox::clicked, this,
            &OptionsDialog::showRestartWarning);
    connect(ui->prune, &QCheckBox::clicked, this,
            &OptionsDialog::togglePruneWarning);
    connect(ui->pruneSize,
            static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this,
            &OptionsDialog::showRestartWarning);
    connect(ui->databaseCache,
            static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this,
            &OptionsDialog::showRestartWarning);
    connect(ui->threadsScriptVerif,
            static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this,
            &OptionsDialog::showRestartWarning);
    /* Wallet */
    connect(ui->spendZeroConfChange, &QCheckBox::clicked, this,
            &OptionsDialog::showRestartWarning);
    /* Network */
    connect(ui->allowIncoming, &QCheckBox::clicked, this,
            &OptionsDialog::showRestartWarning);
    connect(ui->connectSocks, &QCheckBox::clicked, this,
            &OptionsDialog::showRestartWarning);
    connect(ui->connectSocksTor, &QCheckBox::clicked, this,
            &OptionsDialog::showRestartWarning);
    /* Display */
    connect(
        ui->lang,
        static_cast<void (QValueComboBox::*)()>(&QValueComboBox::valueChanged),
        [this] { showRestartWarning(); });
    connect(ui->thirdPartyTxUrls, &QLineEdit::textChanged,
            [this] { thirdPartyTxWarning(); });
    /* Node */
    connect(ui->nodeImplementation,
            static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
            [this] { showRestartWarning(); });
    for (const NodeChoice::KnuthService &service : NodeChoice::KNUTH_SERVICES) {
        connect(findChild<QCheckBox *>(service.key), &QCheckBox::clicked, this,
                [this] { showRestartWarning(); });
    }
    /* Transaction policy, when the node reads it only as it starts */
    if (_model && !_model->node().appliesPolicyAtOnce()) {
        for (QSpinBox *box : {ui->maxStandardTxSize, ui->dataCarrierSize}) {
            connect(box,
                    static_cast<void (QSpinBox::*)(int)>(
                        &QSpinBox::valueChanged),
                    this, [this] { showRestartWarning(); });
        }
        for (QWidget *widget : std::initializer_list<QWidget *>{
                 ui->permitNonStdScripts, ui->permitBareMultisig,
                 ui->dustRelayFee}) {
            widget->setEnabled(false);
            widget->setToolTip(tr("Knuth has no such setting."));
        }
    }
}

void OptionsDialog::setCurrentTab(OptionsDialog::Tab tab) {
    QWidget *tab_widget = nullptr;
    if (tab == OptionsDialog::Tab::TAB_NETWORK) {
        tab_widget = ui->tabNetwork;
    }
    if (tab == OptionsDialog::Tab::TAB_MAIN) {
        tab_widget = ui->tabMain;
    }
    if (tab_widget && ui->tabWidget->currentWidget() != tab_widget) {
        ui->tabWidget->setCurrentWidget(tab_widget);
    }
}

void OptionsDialog::setMapper() {
    /* Main */
    mapper->addMapping(ui->bitcoinAtStartup, OptionsModel::StartAtStartup);
    mapper->addMapping(ui->threadsScriptVerif,
                       OptionsModel::ThreadsScriptVerif);
    mapper->addMapping(ui->databaseCache, OptionsModel::DatabaseCache);
    mapper->addMapping(ui->prune, OptionsModel::Prune);
    mapper->addMapping(ui->pruneSize, OptionsModel::PruneSize);

    /* Wallet */
    mapper->addMapping(ui->spendZeroConfChange,
                       OptionsModel::SpendZeroConfChange);
    mapper->addMapping(ui->coinControlFeatures,
                       OptionsModel::CoinControlFeatures);
    mapper->addMapping(ui->allowLegacyP2PKH,
                       OptionsModel::AllowLegacyP2PKH);

    /* Network */
    mapper->addMapping(ui->mapPortUpnp, OptionsModel::MapPortUPnP);
    mapper->addMapping(ui->mapPortNatpmp, OptionsModel::MapPortNatpmp);
    mapper->addMapping(ui->allowIncoming, OptionsModel::Listen);

    mapper->addMapping(ui->connectSocks, OptionsModel::ProxyUse);
    mapper->addMapping(ui->proxyIp, OptionsModel::ProxyIP);
    mapper->addMapping(ui->proxyPort, OptionsModel::ProxyPort);

    mapper->addMapping(ui->connectSocksTor, OptionsModel::ProxyUseTor);
    mapper->addMapping(ui->proxyIpTor, OptionsModel::ProxyIPTor);
    mapper->addMapping(ui->proxyPortTor, OptionsModel::ProxyPortTor);

/* Window */
#ifndef Q_OS_MAC
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        mapper->addMapping(ui->hideTrayIcon, OptionsModel::HideTrayIcon);
        mapper->addMapping(ui->minimizeToTray, OptionsModel::MinimizeToTray);
    }
    mapper->addMapping(ui->minimizeOnClose, OptionsModel::MinimizeOnClose);
#endif

    /* Transaction policy */
    mapper->addMapping(ui->permitNonStdScripts,
                       OptionsModel::PermitNonStdScripts);
    mapper->addMapping(ui->maxStandardTxSize, OptionsModel::MaxStandardTxSize);
    mapper->addMapping(ui->permitBareMultisig,
                       OptionsModel::PermitBareMultisig);
    mapper->addMapping(ui->dataCarrierSize, OptionsModel::DataCarrierSize);
    mapper->addMapping(ui->dustRelayFee, OptionsModel::DustRelayFeePerKB);

    /* Display */
    mapper->addMapping(ui->lang, OptionsModel::Language);
    mapper->addMapping(ui->unit, OptionsModel::DisplayUnit);
    mapper->addMapping(ui->thirdPartyTxUrls, OptionsModel::ThirdPartyTxUrls);
}

void OptionsDialog::setOkButtonState(bool fState) {
    ui->okButton->setEnabled(fState);
}

void OptionsDialog::on_resetButton_clicked() {
    if (model) {
        // confirmation dialog
        QMessageBox::StandardButton btnRetVal = QMessageBox::question(
            this, tr("Confirm options reset"),
            tr("Client restart required to activate changes.") + "<br><br>" +
                tr("Client will be shut down. Do you want to proceed?"),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);

        if (btnRetVal == QMessageBox::Cancel) {
            return;
        }

        /* reset all options and close GUI */
        model->Reset();
        QApplication::quit();
    }
}

void OptionsDialog::on_openBitcoinConfButton_clicked() {
    /* explain the purpose of the config file */
    QMessageBox::information(
        this, tr("Configuration options"),
        tr("The configuration file is used to specify advanced user options "
           "which override GUI settings. Additionally, any command-line "
           "options will override this configuration file."));

    /* show an error if there was some problem opening the file */
    if (!GUIUtil::openBitcoinConf()) {
        QMessageBox::critical(
            this, tr("Error"),
            tr("The configuration file could not be opened."));
    }
}

void OptionsDialog::on_okButton_clicked() {
    mapper->submit();
    const QString node = ui->nodeImplementation->currentData().toString();
    if (node != NodeChoice::Current() && NodeChoice::Save(node) && model) {
        model->setRestartRequired(true);
    }
    for (const NodeChoice::KnuthService &service : NodeChoice::KNUTH_SERVICES) {
        QSettings settings;
        const bool on = findChild<QCheckBox *>(service.key)->isChecked();
        if (settings.value(service.key, false).toBool() != on) {
            settings.setValue(service.key, on);
            if (model) {
                model->setRestartRequired(true);
            }
        }
    }
    accept();
    updateDefaultProxyNets();
}

void OptionsDialog::on_cancelButton_clicked() {
    reject();
}

void OptionsDialog::on_hideTrayIcon_stateChanged(int fState) {
    if (fState) {
        ui->minimizeToTray->setChecked(false);
        ui->minimizeToTray->setEnabled(false);
    } else {
        ui->minimizeToTray->setEnabled(true);
    }
}

void OptionsDialog::togglePruneWarning(bool enabled) {
    ui->pruneWarning->setVisible(!ui->pruneWarning->isVisible());
}

void OptionsDialog::showRestartWarning(bool fPersistent) {
    ui->statusLabel->setStyleSheet("QLabel { color: #E85D6B; }");

    if (fPersistent) {
        ui->statusLabel->setText(
            tr("Client restart required to activate changes."));
    } else {
        ui->statusLabel->setText(
            tr("This change would require a client restart."));
        // clear non-persistent status label after 10 seconds
        // TODO: should perhaps be a class attribute, if we extend the use of
        // statusLabel
        QTimer::singleShot(10000, this, &OptionsDialog::clearStatusLabel);
    }
}

void OptionsDialog::thirdPartyTxWarning(bool fPersistent)
{
    QString str = ui->thirdPartyTxUrls->displayText();

    if (!OptionsModel::isValidThirdPartyTxUrlString(str)) {
        ui->statusLabel->setStyleSheet("QLabel { color: #E85D6B; }");
        ui->statusLabel->setText(tr("Not a valid HTTP or HTTPS URL."));
    } else { // It is a valid URL
        showRestartWarning(fPersistent);
    }
}

void OptionsDialog::clearStatusLabel() {
    ui->statusLabel->clear();
    if (model && model->isRestartRequired()) {
        showRestartWarning(true);
    }
}

void OptionsDialog::updateProxyValidationState() {
    QValidatedLineEdit *pUiProxyIp = ui->proxyIp;
    QValidatedLineEdit *otherProxyWidget =
        (pUiProxyIp == ui->proxyIpTor) ? ui->proxyIp : ui->proxyIpTor;
    if (pUiProxyIp->isValid() &&
        (!ui->proxyPort->isEnabled() || ui->proxyPort->text().toInt() > 0) &&
        (!ui->proxyPortTor->isEnabled() ||
         ui->proxyPortTor->text().toInt() > 0)) {
        // Only enable ok button if both proxys are valid
        setOkButtonState(otherProxyWidget->isValid());
        clearStatusLabel();
    } else {
        setOkButtonState(false);
        ui->statusLabel->setStyleSheet("QLabel { color: #E85D6B; }");
        ui->statusLabel->setText(tr("The supplied proxy address is invalid."));
    }
}

void OptionsDialog::updateDefaultProxyNets() {
    proxyType proxy;
    std::string strProxy;
    QString strDefaultProxyGUI;

    model->node().getProxy(NET_IPV4, proxy);
    strProxy = proxy.proxy.ToStringIP() + ":" + proxy.proxy.ToStringPort();
    strDefaultProxyGUI = ui->proxyIp->text() + ":" + ui->proxyPort->text();
    (strProxy == strDefaultProxyGUI.toStdString())
        ? ui->proxyReachIPv4->setChecked(true)
        : ui->proxyReachIPv4->setChecked(false);

    model->node().getProxy(NET_IPV6, proxy);
    strProxy = proxy.proxy.ToStringIP() + ":" + proxy.proxy.ToStringPort();
    strDefaultProxyGUI = ui->proxyIp->text() + ":" + ui->proxyPort->text();
    (strProxy == strDefaultProxyGUI.toStdString())
        ? ui->proxyReachIPv6->setChecked(true)
        : ui->proxyReachIPv6->setChecked(false);

    model->node().getProxy(NET_ONION, proxy);
    strProxy = proxy.proxy.ToStringIP() + ":" + proxy.proxy.ToStringPort();
    strDefaultProxyGUI = ui->proxyIp->text() + ":" + ui->proxyPort->text();
    (strProxy == strDefaultProxyGUI.toStdString())
        ? ui->proxyReachTor->setChecked(true)
        : ui->proxyReachTor->setChecked(false);
}

StandardPolicy OptionsDialog::policyFromWidgets() const {
    return {uint32_t(ui->maxStandardTxSize->value()),
            ui->permitNonStdScripts->isChecked(),
            ui->permitBareMultisig->isChecked(),
            uint32_t(ui->dataCarrierSize->value()),
            CFeeRate(int64_t(ui->dustRelayFee->value()) * SATOSHI)};
}

void OptionsDialog::applyPreset(StandardPolicyPreset preset) {
    if (preset == StandardPolicyPreset::Custom) {
        return;
    }
    const StandardPolicy policy =
        preset == StandardPolicyPreset::NonStandardFriendly
            ? StandardPolicy::NonStandardFriendly()
            : StandardPolicy::BchnDefaults();
    // A field set on the command line or in bitcoin.conf keeps its value
    if (ui->maxStandardTxSize->isEnabled()) {
        ui->maxStandardTxSize->setValue(policy.max_tx_size);
    }
    if (ui->permitNonStdScripts->isEnabled()) {
        ui->permitNonStdScripts->setChecked(policy.permit_nonstd_scripts);
    }
    if (ui->permitBareMultisig->isEnabled()) {
        ui->permitBareMultisig->setChecked(policy.permit_bare_multisig);
    }
    if (ui->dataCarrierSize->isEnabled()) {
        ui->dataCarrierSize->setValue(policy.max_datacarrier_bytes);
    }
    if (ui->dustRelayFee->isEnabled()) {
        ui->dustRelayFee->setValue(
            int(policy.dust_relay_fee.GetFeePerK() / SATOSHI));
    }
    updatePresetRadios();
}

void OptionsDialog::updatePresetRadios() {
    switch (DetectPreset(policyFromWidgets())) {
        case StandardPolicyPreset::NonStandardFriendly:
            ui->presetFriendly->setChecked(true);
            break;
        case StandardPolicyPreset::BchnDefaults:
            ui->presetBchn->setChecked(true);
            break;
        case StandardPolicyPreset::Custom:
            ui->presetCustom->setChecked(true);
            break;
    }
}

ProxyAddressValidator::ProxyAddressValidator(QObject *parent)
    : QValidator(parent) {}

QValidator::State ProxyAddressValidator::validate(QString &input,
                                                  int &pos) const {
    Q_UNUSED(pos);
    // Validate the proxy
    CService serv(LookupNumeric(input.toStdString(), DEFAULT_GUI_PROXY_PORT));
    proxyType addrProxy = proxyType(serv, true);
    if (addrProxy.IsValid()) {
        return QValidator::Acceptable;
    }

    return QValidator::Invalid;
}

void OptionsDialog::setPickaxeService(PickaxeService *service) {
    if (m_pickaxe_service) {
        disconnect(m_pickaxe_service, nullptr, this, nullptr);
    }
    m_pickaxe_service = service;
    if (service) {
        connect(service, &PickaxeService::statusChanged, this,
                &OptionsDialog::updateMiningTab);
    }
    updateMiningTab();
}

void OptionsDialog::updateMiningTab() {
    if (PickaxeLauncher::network().isEmpty()) {
        const QString reason = tr("Pickaxe mines on mainnet and Chipnet only");
        ui->runP2Pool->setEnabled(false);
        ui->runP2Pool->setToolTip(reason);
        ui->autoUpdatePickaxe->setEnabled(false);
        ui->p2poolStatus->setText(reason);
        return;
    }
    ui->runP2Pool->setEnabled(m_pickaxe_service != nullptr);
    if (!m_pickaxe_service) {
        ui->autoUpdatePickaxe->setEnabled(false);
        return;
    }
    ui->autoUpdatePickaxe->setEnabled(
        !m_pickaxe_service->launcher().installedExecutable().isEmpty());
    const std::optional<PickaxeStatus> status = m_pickaxe_service->lastStatus();
    if (m_pickaxe_service->running()) {
        if (status) {
            ui->autoUpdatePickaxe->setChecked(status->auto_update);
        }
        ui->p2poolStatus->setText(status ? PickaxeStatusText(*status)
                                         : tr("Starting..."));
        return;
    }
    const QString note = m_pickaxe_service->note();
    ui->p2poolStatus->setText(note.isEmpty() ? tr("Not running.") : note);
}

void OptionsDialog::runP2PoolClicked(bool checked) {
    QSettings().setValue(PICKAXE_RUN_P2POOL_KEY, checked);
    if (!m_pickaxe_service) {
        return;
    }
    if (checked) {
        m_pickaxe_service->start();
    } else {
        // Up to 15 s while P2Pool stops.
        QApplication::setOverrideCursor(Qt::WaitCursor);
        m_pickaxe_service->stop();
        QApplication::restoreOverrideCursor();
    }
    updateMiningTab();
}

void OptionsDialog::autoUpdatePickaxeClicked(bool checked) {
    const QString executable =
        m_pickaxe_service ? m_pickaxe_service->launcher().installedExecutable()
                          : QString();
    if (executable.isEmpty()) {
        ui->autoUpdatePickaxe->setChecked(!checked);
        return;
    }
    // Contracts C2: one checkbox for both settings of Pickaxe. --no-tui:
    // started without a terminal on a Linux desktop, Pickaxe would otherwise
    // open one to run the command in.
    const auto set = [&executable](const QString &what, bool on,
                                   QString &error) {
        const QStringList args{what,
                               QStringLiteral("set"),
                               QStringLiteral("--auto-update"),
                               on ? QStringLiteral("on") : QStringLiteral("off"),
                               QStringLiteral("--no-tui")};
        QProcess process;
        process.setProgram(executable);
        process.setArguments(args);
        process.setWorkingDirectory(QFileInfo(executable).absolutePath());
        process.start();
        process.closeWriteChannel();
        const bool finished = process.waitForFinished(30000);
        if (finished && process.exitStatus() == QProcess::NormalExit &&
            process.exitCode() == 0) {
            return true;
        }
        QString reason =
            QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
        if (!finished && process.state() != QProcess::NotRunning) {
            process.kill();
            process.waitForFinished(1000);
            reason = tr("It did not finish within 30 seconds.");
        } else if (reason.isEmpty()) {
            reason = process.errorString();
        }
        error = tr("%1 failed: %2")
                    .arg(QFileInfo(executable).fileName() + QLatin1Char(' ') +
                             args.join(QLatin1Char(' ')),
                         reason);
        return false;
    };
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    const QStringList settings{QStringLiteral("p2pool"), QStringLiteral("update")};
    int done = 0;
    while (done < settings.size() && set(settings[done], checked, error)) {
        ++done;
    }
    if (!error.isEmpty()) {
        // Put back what was changed, so the two settings stay together.
        QString ignored;
        for (int i = 0; i < done; ++i) {
            set(settings[i], !checked, ignored);
        }
    }
    QApplication::restoreOverrideCursor();
    if (!error.isEmpty()) {
        ui->autoUpdatePickaxe->setChecked(!checked);
        QMessageBox::warning(this, tr("Mining"), error);
        return;
    }
    QSettings().setValue(PICKAXE_AUTO_UPDATE_KEY, checked);
}
