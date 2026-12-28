/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef CUSTOMACTIONSDIALOG_H
#define CUSTOMACTIONSDIALOG_H

#include "customactions.h"

#include <QDialog>

class DolphinMainWindow;
class KIconButton;
class KKeySequenceWidget;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;

class CustomActionsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit CustomActionsDialog(DolphinMainWindow *window);

    void accept() override;

private:
    void add(CustomAction action);
    void moveAction(int by);
    void showRow(int row);
    void keep();
    void checkShortcut(const QKeySequence &shortcut);

    DolphinMainWindow *m_window;
    QList<CustomAction> m_actions;
    int m_current = -1;

    QListWidget *m_list;
    QWidget *m_editing;
    QLineEdit *m_name;
    KIconButton *m_icon;
    QPlainTextEdit *m_script;
    QCheckBox *m_menu;
    QCheckBox *m_toolbar;
    QComboBox *m_appears;
    QLineEdit *m_extensions;
    QComboBox *m_run;
    KKeySequenceWidget *m_shortcut;
};

#endif
