// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#if defined(HAVE_CONFIG_H)
#include <config/bitcoin-config.h>
#endif

#include <qt/nodechooser.h>

#include <interfaces/node.h>

#include <QDialogButtonBox>
#include <QIcon>
#include <QLabel>
#include <QRadioButton>
#include <QSettings>
#include <QVBoxLayout>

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
        "Knuth has no wallet here yet: your wallet stays as it is and opens "
        "again with Bitcoin Cash Node. Knuth downloads and keeps its own copy "
        "of the chain.");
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
