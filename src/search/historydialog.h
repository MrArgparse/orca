/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QDialog>

class QLineEdit;
class QPushButton;
class QTreeWidget;

namespace Search
{
/** Every past search, with how often and when it was used; to search again, change or remove. */
class HistoryDialog : public QDialog
{
    Q_OBJECT

public:
    /** Without @p canSearch there is nothing to search in, and no button for it. */
    explicit HistoryDialog(QWidget *parent, bool canSearch);

Q_SIGNALS:
    void searchRequested(const QString &term);

private:
    void fill();
    void updateButtons();
    void search();

    QLineEdit *m_filter;
    QTreeWidget *m_list;
    QPushButton *m_search = nullptr;
    QPushButton *m_edit;
    QPushButton *m_remove;
    bool m_filling = false;
};
}
