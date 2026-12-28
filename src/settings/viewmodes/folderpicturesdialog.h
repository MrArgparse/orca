/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef FOLDERPICTURESDIALOG_H
#define FOLDERPICTURESDIALOG_H

#include <QDialog>

class QCheckBox;
class QListWidget;
class QRadioButton;

class FolderPicturesDialog : public QDialog
{
    Q_OBJECT

public:
    explicit FolderPicturesDialog(QWidget *parent);

    void accept() override;

private:
    QCheckBox *m_enabled;
    QListWidget *m_names;
    QCheckBox *m_onShares;
    QRadioButton *m_onFolder;
    QRadioButton *m_pictureOnly;
    QCheckBox *m_previewBorder;
    QCheckBox *m_previewTilt;
};

#endif
