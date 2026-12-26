/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef LAYOUTSDIALOG_H
#define LAYOUTSDIALOG_H

#include "layouts.h"

#include <QDialog>

#include <functional>

class QListWidget;
class QRadioButton;

class LayoutsDialog : public QDialog
{
    Q_OBJECT

public:
    /** @p current gives what the window looks like now. */
    LayoutsDialog(std::function<Layout()> current, QWidget *parent);

private:
    void fill(int row);

    QList<Layout> m_layouts;
    QListWidget *m_list;
    QRadioButton *m_lastTime;
    QRadioButton *m_default;
};

#endif
