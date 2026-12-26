/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "views/tooltips/infotip.h"

#include <QDialog>

class QCheckBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QWidget;

/** Where the file types and the text of their tooltips are set. */
class InfoTipsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit InfoTipsDialog(QWidget *parent = nullptr);
    void accept() override;

private:
    void showType(int row);
    void keepShown();
    void add(InfoTip::Type type);

    QListWidget *m_list;
    QWidget *m_own; // name and extensions, for the user's types
    QLineEdit *m_name;
    QLineEdit *m_extensions;
    QCheckBox *m_disabled;
    QPlainTextEdit *m_editor;
    QPushButton *m_insert;
    QPushButton *m_delete;
    QList<InfoTip::Type> m_types;
    QList<QPushButton *> m_styleButtons;
    int m_shown = -1;
};
