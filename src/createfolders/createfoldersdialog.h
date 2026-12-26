/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "dolphin_export.h"

#include <QDialog>
#include <QUrl>

class MultiCursorEdit;
class QCheckBox;
class QLabel;
class QPushButton;

/**
 * Deletes itself once it was cancelled or the folders were made.
 * Asks for the name of a new folder, or for several names, one per line. A name with a slash makes
 * folders inside folders.
 */
class DOLPHIN_EXPORT CreateFoldersDialog : public QDialog
{
    Q_OBJECT

public:
    CreateFoldersDialog(const QUrl &location, QWidget *parent);

    /** The names entered, without empty lines and repeats. */
    QStringList names() const;

Q_SIGNALS:
    /** The folders were made. @p urls are those directly in the location. */
    void created(const QList<QUrl> &urls);
    void errorMessage(const QString &message);

public Q_SLOTS:
    void accept() override;
    void reject() override;

protected:
    /** Enter creates the folder when there is one name, Ctrl+Enter always. */
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void setMultiple(bool multiple);
    void update();
    bool isTaken(const QString &name) const;

    const QUrl m_location;
    MultiCursorEdit *m_edit;
    QCheckBox *m_multiple;
    QLabel *m_prompt;
    QLabel *m_length;
    QLabel *m_note;
    QPushButton *m_ok;
    int m_pending = 0; // folders still being made
    QList<QUrl> m_made;
    QList<QUrl> m_madeAll;
};
