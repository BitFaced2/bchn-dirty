// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

#include <memory>

class ArgsManager;
class QRadioButton;

namespace interfaces {
class Node;
} // namespace interfaces

/**
 * Which node BCHN Dirty runs, chosen before any node starts. Knuth comes in a
 * library of its own: where that does not load, it is shown with the reason
 * and cannot be chosen.
 */
namespace NodeChoice {
/** Where the choice is kept (QSettings, the same for every network). */
static constexpr const char *SETTINGS_KEY = "node/implementation";
static constexpr const char *BCHN = "bchn";
static constexpr const char *KNUTH = "knuth";

/** Whether the implementation can run here. */
bool IsAvailable(const QString &implementation);
/**
 * What the user should know before choosing the implementation: how it differs
 * from BCHN, or why it cannot run here. Empty for BCHN.
 */
QString Note(const QString &implementation);
/** The kept choice, or empty when none is kept or it cannot run here. */
QString Saved();
/** The kept choice, or BCHN when none is kept. */
QString Current();
/** Keeps the choice. False, and nothing kept, when it cannot run here. */
bool Save(const QString &implementation);
/** Instantiate the selected in-process node library behind interfaces::Node. */
std::unique_ptr<interfaces::Node>
MakeSelectedNode(const QString &implementation = Current());

/**
 * What Knuth can do for other programs beside its work as a node. Each is off
 * until the user turns it on in Options, for each network by itself.
 */
struct KnuthService {
    const char *key;        //!< QSettings key, and name of the box in Options
    const char *options[2]; //!< for -knuth, the second may be null
    int port;               //!< port it takes on this computer, or 0
    bool needs_all_blocks;  //!< whether pruning turns it off
};
extern const KnuthService KNUTH_SERVICES[3];
/**
 * Adds the options of the services that are on to -knuth, unless they are given
 * there already. Knuth would not start with some that cannot run now, and then
 * there would be no Options to turn them off: those are left out, and returned
 * as the reasons to show.
 */
QStringList AddKnuthServices(ArgsManager &args);
} // namespace NodeChoice

/** Asks which node to run. */
class NodeChooserDialog : public QDialog {
    Q_OBJECT

public:
    explicit NodeChooserDialog(QWidget *parent);

    /** The checked implementation, such as "bchn". */
    QString selected() const;

    /**
     * True at once when a choice is kept. Otherwise asks, keeps the answer
     * and returns true, or returns false when the user cancels, and then no
     * node starts.
     */
    static bool pick();

private:
    QRadioButton *m_bchn;
    QRadioButton *m_knuth;
};
