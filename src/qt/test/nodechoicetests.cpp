// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#include <qt/test/nodechoicetests.h>

#include <qt/nodechooser.h>
#include <qt/optionsdialog.h>

#include <interfaces/node.h>

#include <QComboBox>
#include <QLabel>
#include <QRadioButton>
#include <QSettings>
#include <QStandardItemModel>
#include <QTest>

void NodeChoiceTests::init() {
    QSettings().remove(NodeChoice::SETTINGS_KEY);
}

void NodeChoiceTests::cleanup() {
    QSettings().remove(NodeChoice::SETTINGS_KEY);
}

void NodeChoiceTests::defaultIsBchn() {
    // Nothing kept yet: the question is still to be asked, BCHN by default.
    QCOMPARE(NodeChoice::Saved(), QString());
    QCOMPARE(NodeChoice::Current(), QString("bchn"));
    NodeChooserDialog dialog(nullptr);
    QRadioButton *bchn = dialog.findChild<QRadioButton *>("nodeBchn");
    QVERIFY(bchn);
    QVERIFY(bchn->isEnabled());
    QVERIFY(bchn->isChecked());
    QCOMPARE(dialog.selected(), QString("bchn"));
}

// The test program comes without the Knuth library.
void NodeChoiceTests::knuthCannotBeSelected() {
    NodeChooserDialog dialog(nullptr);
    QRadioButton *knuth = dialog.findChild<QRadioButton *>("nodeKnuth");
    QVERIFY(knuth);
    QVERIFY(knuth->isVisibleTo(&dialog));
    QVERIFY(!knuth->isEnabled());
    QLabel *note = dialog.findChild<QLabel *>("nodeKnuthNote");
    QVERIFY(note);
    QVERIFY(note->text().contains("cannot run here"));
    QCOMPARE(note->text(), NodeChoice::Note("knuth"));
    QCOMPARE(NodeChoice::Note("bchn"), QString());
    QTest::mouseClick(knuth, Qt::LeftButton);
    QVERIFY(!knuth->isChecked());
    QCOMPARE(dialog.selected(), QString("bchn"));
    // Knuth is not kept, and a Knuth choice kept while its library was there
    // is asked again here rather than run.
    QVERIFY(!NodeChoice::IsAvailable("knuth"));
    QVERIFY(!NodeChoice::Save("knuth"));
    QVERIFY(!QSettings().contains(NodeChoice::SETTINGS_KEY));
    QSettings().setValue(NodeChoice::SETTINGS_KEY, "knuth");
    QCOMPARE(NodeChoice::Saved(), QString());
    QCOMPARE(NodeChoice::Current(), QString("bchn"));
    QVERIFY(!NodeChoice::Save("anything"));
    // The Options selector shows Knuth, disabled with the reason, and is read
    // only.
    OptionsDialog options(nullptr, /* enableWallet */ false);
    QComboBox *combo = options.findChild<QComboBox *>("nodeImplementation");
    QVERIFY(combo);
    QVERIFY(!combo->isEnabled());
    const int knuth_row = combo->findData(QString("knuth"));
    QVERIFY(knuth_row >= 0);
    auto *items = qobject_cast<QStandardItemModel *>(combo->model());
    QVERIFY(items);
    QVERIFY(!items->item(knuth_row)->isEnabled());
    QCOMPARE(combo->itemText(knuth_row), QString("Knuth (cannot run here)"));
    QCOMPARE(combo->itemData(knuth_row, Qt::ToolTipRole).toString(),
             NodeChoice::Note("knuth"));
    QCOMPARE(combo->currentData().toString(), QString("bchn"));
}

void NodeChoiceTests::savedValueReadBack() {
    QVERIFY(NodeChoice::Save("bchn"));
    QCOMPARE(QSettings().value(NodeChoice::SETTINGS_KEY).toString(),
             QString("bchn"));
    QCOMPARE(NodeChoice::Saved(), QString("bchn"));
    QCOMPARE(NodeChoice::Current(), QString("bchn"));
    // Kept: the question is not asked again (pick() would block if it were).
    QVERIFY(NodeChooserDialog::pick());
    OptionsDialog options(nullptr, false);
    QComboBox *combo = options.findChild<QComboBox *>("nodeImplementation");
    QVERIFY(combo);
    QCOMPARE(combo->currentData().toString(), QString("bchn"));
    QCOMPARE(combo->currentText(), QString("Bitcoin Cash Node (BCHN)"));
}

void NodeChoiceTests::nodeLibraryFactoryMatchesChoice() {
    QVERIFY(NodeChoice::MakeSelectedNode(QString("bchn")) != nullptr);
    QVERIFY(NodeChoice::MakeSelectedNode(QString("knuth")) == nullptr);
    QVERIFY(NodeChoice::MakeSelectedNode(QString("anything")) == nullptr);
    QVERIFY(NodeChoice::MakeSelectedNode(QString()) == nullptr);
    // Default resolves to BCHN when nothing is saved.
    QVERIFY(NodeChoice::MakeSelectedNode() != nullptr);

    OptionsDialog options(nullptr, /* enableWallet */ false);
    QComboBox *combo = options.findChild<QComboBox *>("nodeImplementation");
    QVERIFY(combo);
    const auto backends = interfaces::ListNodeLibraryBackends();
    QCOMPARE(combo->count(), static_cast<int>(backends.size()));
    for (int row = 0; row < combo->count(); ++row) {
        QCOMPARE(combo->itemData(row).toString(),
                 QString::fromLatin1(backends[row].key));
    }
}
