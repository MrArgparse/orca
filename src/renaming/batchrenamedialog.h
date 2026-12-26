/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef BATCHRENAMEDIALOG_H
#define BATCHRENAMEDIALOG_H

#include "batchrename.h"

#include <KFileItem>

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTreeWidget;

/** Renames several items at once, showing every new name before anything happens. */
class DOLPHIN_EXPORT BatchRenameDialog : public QDialog
{
    Q_OBJECT

public:
    BatchRenameDialog(const KFileItemList &items, QWidget *parent);

Q_SIGNALS:
    /** The items which have a new name now, also when a later one failed. */
    void renamed(const QList<QUrl> &from, const QList<QUrl> &to);

private:
    BatchRename::Rules rules() const;
    void preview();
    void start();

    const KFileItemList m_items;
    QSet<QString> m_existing;
    bool m_listed = false; // whether m_existing is filled in yet
    QList<BatchRename::Entry> m_entries;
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
    QTreeWidget *m_preview;
    QLabel *m_status;
    QPushButton *m_rename;
};

#endif
