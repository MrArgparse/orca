/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef BATCHRENAMEDIALOG_H
#define BATCHRENAMEDIALOG_H

#include "batchrename.h"

#include <KFileItem>

#include <QDialog>

#include <atomic>
#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTreeWidget;
class QTreeWidgetItem;

/**
 * Undo and Redo of those renames. KDE keeps one list of a batch and goes through it from the top
 * in both directions. Orca hands it the list backwards, so that Undo works when one rename
 * depended on another; Redo of such a batch can't work then, and is refused.
 */
namespace BatchRenameUndo
{
DOLPHIN_EXPORT void record(const QList<QUrl> &from, const QList<QUrl> &to);
DOLPHIN_EXPORT void undoing(); // before KDE's undo
DOLPHIN_EXPORT void redoing(); // before KDE's redo
DOLPHIN_EXPORT bool refusesRedo();
}

/** Renames several items at once, showing every new name before anything happens. */
class DOLPHIN_EXPORT BatchRenameDialog : public QDialog
{
    Q_OBJECT

public:
    /** @p hidden: whether hidden files inside folders are listed too, as the view shows them. */
    BatchRenameDialog(const KFileItemList &items, QWidget *parent, bool hidden = false);
    ~BatchRenameDialog() override;

    /** More than this is not listed, and not renamed */
    static constexpr int MaximumRows = 10000;

Q_SIGNALS:
    /** The items which have a new name now, also when a later one failed. */
    void renamed(const QList<QUrl> &from, const QList<QUrl> &to);

private:
    /** Something found inside a folder */
    struct Found {
        QString name;
        bool folder = false;
        QList<Found> inside;
    };
    struct Scan {
        QSet<QString> existing; // "folder/name" of everything next to what may be renamed
        QHash<int, QList<Found>> inside; // by the index in m_items
        bool tooMany = false;
    };
    struct Row {
        QUrl url;
        bool folder;
        QTreeWidgetItem *node;
    };

    /** Reads the folders aside, then fills the list */
    void scan();
    void fill(const Scan &scan);
    void remembered();
    void remember();

    BatchRename::Rules rules() const;
    void preview();
    void start();

    const KFileItemList m_items;
    QSet<QString> m_existing;
    bool m_listed = false; // whether m_existing is filled in yet
    const bool m_hidden;
    bool m_tooMany = false;
    QList<Row> m_rows; // what the list shows, from the top
    std::shared_ptr<std::atomic_bool> m_stop; // ends the reading which is under way
    QList<BatchRename::Entry> m_entries; // one for each row
    BatchRename::Plan m_plan;

    QLineEdit *m_newName;
    QLineEdit *m_search;
    QLineEdit *m_replacement;
    QCheckBox *m_regex;
    QCheckBox *m_matchCase;
    QCheckBox *m_allMatches;
    QComboBox *m_scope;
    QComboBox *m_case;
    QLineEdit *m_prefix;
    QLineEdit *m_suffix;
    QCheckBox *m_number;
    QComboBox *m_numberPlace;
    QSpinBox *m_start;
    QSpinBox *m_step;
    QSpinBox *m_digits;
    QCheckBox *m_inside;
    QCheckBox *m_remember;
    QTreeWidget *m_preview;
    QLabel *m_status;
    QPushButton *m_rename = nullptr; // set last: there is nothing to preview before
};

#endif
