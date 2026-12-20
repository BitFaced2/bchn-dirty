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
        tr("Which node library should %1 run? The chosen node runs in-process "
           "as the built-in node library, and no node starts before you "
           "choose. You can see the choice later in Settings, Options, and "
           "change it there once another node library can run.")
            .arg(PACKAGE_NAME),
        this);
    text->setWordWrap(true);
    layout->addWidget(text);

    m_bchn->setObjectName(QStringLiteral("nodeBchn"));
    m_bchn->setText(tr("Bitcoin Cash Node (BCHN)"));
    m_bchn->setChecked(true);
    layout->addWidget(m_bchn);

    // Shown so that it can be found; it cannot be chosen until it runs here.
    m_knuth->setObjectName(QStringLiteral("nodeKnuth"));
    m_knuth->setText(tr("Knuth (Coming soon)"));
    m_knuth->setToolTip(
        tr("Coming soon — Knuth will run in-process as a node library once "
           "available."));
    m_knuth->setEnabled(
        NodeChoice::IsAvailable(QString::fromLatin1(NodeChoice::KNUTH)));
    layout->addWidget(m_knuth);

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
