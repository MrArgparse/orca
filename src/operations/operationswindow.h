/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef OPERATIONSWINDOW_H
#define OPERATIONSWINDOW_H

#include "operationslog.h"

#include <QDialog>

class QSpinBox;
class QTreeWidget;

class OperationsWindow : public QDialog
{
    Q_OBJECT

public:
    explicit OperationsWindow(QWidget *parent);

private:
    void fill();

    QTreeWidget *m_list;
    QSpinBox *m_keep;
    /** Counts the fillings, so that a late answer about an older list is dropped */
    int m_generation = 0;
};

#endif
