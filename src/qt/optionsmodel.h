// Copyright (c) 2011-2016 The Bitcoin Core developers
// Copyright (c) 2017-2021 The Bitcoin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#pragma once

#include <amount.h>

#include <QAbstractListModel>
#include <QSet>

namespace interfaces {
class Node;
}

QT_BEGIN_NAMESPACE
class QSettings;
QT_END_NAMESPACE

extern const char *DEFAULT_GUI_PROXY_HOST;
static constexpr unsigned short DEFAULT_GUI_PROXY_PORT = 9050;

/** Interface from Qt to configuration data structure for Bitcoin client.
   To Qt, the options are presented as a list with the different options
   laid out vertically.
   This can be changed to a tree once the settings become sufficiently
   complex.
 */
class OptionsModel : public QAbstractListModel {
    Q_OBJECT

public:
    explicit OptionsModel(interfaces::Node &node, QObject *parent = nullptr,
                          bool resetSettings = false);

    enum OptionID {
        StartAtStartup,      // bool
        HideTrayIcon,        // bool
        MinimizeToTray,      // bool
        MapPortUPnP,         // bool
        MapPortNatpmp,       // bool
        MinimizeOnClose,     // bool
        ProxyUse,            // bool
        ProxyIP,             // QString
        ProxyPort,           // int
        ProxyUseTor,         // bool
        ProxyIPTor,          // QString
        ProxyPortTor,        // int
        DisplayUnit,         // BitcoinUnits::Unit
        ThirdPartyTxUrls,    // QString
        Language,            // QString
        CoinControlFeatures, // bool
        ThreadsScriptVerif,  // int
        Prune,               // bool
        PruneSize,           // int
        DatabaseCache,       // int
        SpendZeroConfChange, // bool
        Listen,              // bool
        AllowLegacyP2PKH,    // bool
        AllowLegacyP2SH,     // bool
        MaxStandardTxSize,   // int bytes
        PermitNonStdScripts, // bool
        PermitBareMultisig,  // bool
        DataCarrierSize,     // int bytes
        DustRelayFeePerKB,   // qint64 satoshis per kB
        OptionIDRowCount,    // Keep as final entry
    };

    void Init(bool resetSettings = false);
    void Reset();

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index,
                  int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value,
                 int role = Qt::EditRole) override;
    /** Updates current unit in memory, settings and emits
     * displayUnitChanged(newUnit) signal */
    void setDisplayUnit(const QVariant &value);

    /* Explicit getters */
    bool getHideTrayIcon() const { return fHideTrayIcon; }
    bool getMinimizeToTray() const { return fMinimizeToTray; }
    bool getMinimizeOnClose() const { return fMinimizeOnClose; }
    int getDisplayUnit() const { return nDisplayUnit; }
    QString getThirdPartyTxUrls() const { return strThirdPartyTxUrls; }
    bool getCoinControlFeatures() const { return fCoinControlFeatures; }
    const QString &getOverriddenByCommandLine() {
        return strOverriddenByCommandLine;
    }
    /** True when the command line or bitcoin.conf sets this option, so the
     * GUI must not change it. Only the standardness policy options are
     * tracked. */
    bool isOverridden(OptionID id) const { return m_overridden.contains(id); }

    /* Restart flag helper */
    void setRestartRequired(bool fRequired);
    bool isRestartRequired() const;

    // Returns false if this URL is invalid (malformed or not HTTP/HTTPS)
    static bool isValidThirdPartyTxUrlString(QString value);

    interfaces::Node &node() const { return m_node; }

private:
    interfaces::Node &m_node;
    /* Qt-only settings */
    bool fHideTrayIcon;
    bool fMinimizeToTray;
    bool fMinimizeOnClose;
    QString language;
    int nDisplayUnit;
    QString strThirdPartyTxUrls;
    bool fCoinControlFeatures;
    /* settings that were overridden by command-line */
    QString strOverriddenByCommandLine;
    /* standardness policy options set by the command line or bitcoin.conf */
    QSet<int> m_overridden;

    // Add option to list of GUI options overridden through command line/config
    // file
    void addOverriddenOption(const std::string &option);

    // Check settings version and upgrade default values if required
    void checkAndMigrate();

    // Soft-set the standardness policy options from the stored settings and
    // record the ones the command line or bitcoin.conf already sets
    void initStandardPolicyOptions(QSettings &settings);
    // Apply one standardness policy option to the node at once and store it
    bool setStandardPolicyOption(OptionID id, const QVariant &value);
Q_SIGNALS:
    void displayUnitChanged(int unit);
    void coinControlFeaturesChanged(bool);
    void hideTrayIconChanged(bool);
};
