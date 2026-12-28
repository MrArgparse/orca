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
class QComboBox;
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

    /**
     * A folder with an icon or color holds a file saying so, which would stop
     * Undo from removing it. To be called before undoing: takes that file out
     * of the folders made here which hold nothing else. What is not removed
     * gets it back with restoreLooks().
     */
    static void aboutToUndo();
    static void restoreLooks();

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
    void fillLooks();

    const QUrl m_location;
    MultiCursorEdit *m_edit;
    QComboBox *m_look;
    QCheckBox *m_multiple;
    QLabel *m_prompt;
    QLabel *m_length;
    QLabel *m_note;
    QPushButton *m_ok;
    int m_pending = 0; // folders still being made
    QList<QUrl> m_made;
    QList<QUrl> m_madeAll;
};
