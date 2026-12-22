// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#if defined(HAVE_CONFIG_H)
#include <config/bitcoin-config.h>
#endif

#include <qt/nodechooser.h>

#include <interfaces/node.h>
#include <util/system.h>

#include <QDialogButtonBox>
#include <QHostAddress>
#include <QIcon>
#include <QLabel>
#include <QRadioButton>
#include <QSettings>
#include <QTcpServer>
#include <QVBoxLayout>

#include <algorithm>
#include <string>
#include <vector>

const NodeChoice::KnuthService NodeChoice::KNUTH_SERVICES[3] = {
    {"knuthElectrum",
     {"node.wallet_electrum=127.0.0.1:50001", nullptr},
     50001,
     /* needs_all_blocks = */ true},
    {"knuthFilters",
     {"node.compact_filters=true", "node.input_prefix_filters=true"},
     0,
     /* needs_all_blocks = */ true},
    {"knuthStratumV2",
     {"sv2.enabled=true", nullptr},
     8442,
     /* needs_all_blocks = */ false},
};

bool NodeChoice::IsAvailable(const QString &implementation) {
    return interfaces::IsNodeLibraryAvailable(implementation.toStdString());
}

QString NodeChoice::Note(const QString &implementation) {
    const interfaces::NodeLibraryBackend *backend =
        interfaces::FindNodeLibraryBackend(implementation.toStdString());
    if (!backend || backend->id != interfaces::NodeLibrary::Knuth) {
        return QString();
    }
    const std::string reason = backend->whyUnavailable();
    if (!reason.empty()) {
        return QObject::tr("Knuth cannot run here: %1.")
            .arg(QString::fromStdString(reason));
    }
    return QObject::tr(
        "Your wallet is the same with both nodes. Each downloads and keeps its "
        "own copy of the chain.");
}

QString NodeChoice::Saved() {
    const QString saved =
        QSettings().value(QString::fromLatin1(SETTINGS_KEY)).toString();
    return IsAvailable(saved) ? saved : QString();
}

QString NodeChoice::Current() {
    const QString saved = Saved();
    return saved.isEmpty() ? QString::fromLatin1(BCHN) : saved;
}

bool NodeChoice::Save(const QString &implementation) {
    if (!IsAvailable(implementation)) {
        return false;
    }
    QSettings().setValue(QString::fromLatin1(SETTINGS_KEY), implementation);
    return true;
}

std::unique_ptr<interfaces::Node>
NodeChoice::MakeSelectedNode(const QString &implementation) {
    return interfaces::MakeNodeLibrary(implementation.toStdString());
}

QStringList NodeChoice::AddKnuthServices(ArgsManager &args) {
    QStringList problems;
    const QSettings settings;
    for (const KnuthService &service : KNUTH_SERVICES) {
        if (!settings.value(service.key, false).toBool()) {
            continue;
        }
        if (service.needs_all_blocks && args.GetArg("-prune", 0) != 0) {
            problems << QObject::tr("The Electrum server and the light wallet "
                                    "filters of Knuth need all blocks. They "
                                    "are off while block storage is pruned.");
            continue;
        }
        if (service.port && !QTcpServer().listen(QHostAddress::LocalHost,
                                                 quint16(service.port))) {
            problems << QObject::tr("Another program uses port %1, so Knuth "
                                    "runs without the service on it.")
                            .arg(service.port);
            continue;
        }
        const std::vector<std::string> given = args.GetArgs("-knuth");
        for (const char *option : service.options) {
            if (!option) {
                continue;
            }
            const std::string setting = option;
            const std::string name = setting.substr(0, setting.find('=') + 1);
            if (std::none_of(given.begin(), given.end(),
                             [&name](const std::string &other) {
                                 return other.compare(0, name.size(), name) ==
                                        0;
                             })) {
                args.ForceSetMultiArg("-knuth", setting);
            }
        }
    }
    problems.removeDuplicates();
    return problems;
}

NodeChooserDialog::NodeChooserDialog(QWidget *parent)
    : QDialog(parent), m_bchn(new QRadioButton(this)),
      m_knuth(new QRadioButton(this)) {
    setWindowTitle(tr("Choose a node"));
    auto *layout = new QVBoxLayout(this);
    auto *text = new QLabel(
        tr("Which node should %1 run? It runs inside this program, and no "
           "node starts before you choose. You can change the choice later in "
           "Settings, Options.")
            .arg(PACKAGE_NAME),
        this);
    text->setWordWrap(true);
    layout->addWidget(text);

    m_bchn->setObjectName(QStringLiteral("nodeBchn"));
    m_bchn->setText(tr("Bitcoin Cash Node (BCHN)"));
    m_bchn->setChecked(true);
    layout->addWidget(m_bchn);

    // Shown where it cannot run as well, with the reason.
    const QString knuth = QString::fromLatin1(NodeChoice::KNUTH);
    m_knuth->setObjectName(QStringLiteral("nodeKnuth"));
    m_knuth->setText(tr("Knuth"));
    m_knuth->setEnabled(NodeChoice::IsAvailable(knuth));
    layout->addWidget(m_knuth);
    auto *note = new QLabel(NodeChoice::Note(knuth), this);
    note->setObjectName(QStringLiteral("nodeKnuthNote"));
    note->setWordWrap(true);
    note->setTextFormat(Qt::PlainText);
    note->setIndent(24);
    layout->addWidget(note);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

QString NodeChooserDialog::selected() const {
    if (m_knuth->isChecked()) {
        return QString::fromLatin1(NodeChoice::KNUTH);
    }
    return QString::fromLatin1(NodeChoice::BCHN);
}

bool NodeChooserDialog::pick() {
    if (!NodeChoice::Saved().isEmpty()) {
        return true;
    }
    NodeChooserDialog dialog(nullptr);
    dialog.setWindowIcon(QIcon(":icons/bitcoin"));
    while (dialog.exec() == QDialog::Accepted) {
        if (NodeChoice::Save(dialog.selected())) {
            return true;
        }
    }
    return false;
}
