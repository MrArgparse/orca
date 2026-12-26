/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "dolphin_export.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>

#include <memory>

class KJob;

/**
 * Adds up the files below folders, one folder after the other, when asked to. Hidden files count
 * too. Folders on this computer, mounted shares among them, are read by a thread of their own,
 * which a hanging share can't take the window down with; others are left to KIO.
 */
class DOLPHIN_EXPORT FolderSizeCalculator : public QObject
{
    Q_OBJECT

public:
    explicit FolderSizeCalculator(QObject *parent = nullptr);
    ~FolderSizeCalculator() override;

    /** @p url is what size() will name, @p localPath where it is, if on this computer. */
    void add(const QUrl &url, const QString &localPath);
    /** Forgets everything still being counted. */
    void cancel();
    bool isBusy() const;

Q_SIGNALS:
    /** @p partial while still counting, and at the end if something could not be read. */
    void size(const QUrl &url, qulonglong bytes, bool partial);
    void finished();

private:
    struct State;
    void collect();
    void checkFinished();

    std::shared_ptr<State> m_state;
    QList<QPointer<KJob>> m_jobs;
    QTimer m_timer;
};
