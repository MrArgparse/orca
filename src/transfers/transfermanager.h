/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef TRANSFERMANAGER_H
#define TRANSFERMANAGER_H

#include "dolphin_export.h"

#include <KJobTrackerInterface>

#include <QElapsedTimer>
#include <QEventLoopLocker>
#include <QList>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include <memory>

class TransferWindow;

/** One copy or move, running or waiting for its turn. */
struct Transfer {
    QPointer<KJob> job;
    bool waiting = true;
    bool paused = false;
    int mode = 0; // KIO::CopyJob::CopyMode: copy, move or link
    QString ticket; // the file telling other Orca windows about this transfer
    qint64 order = 0;
    QStringList volumes; // what it shares with others: a drive or a server
    QStringList volumeNames;

    int sources = 1;
    QString name;
    QString from;
    QString to;
    QString current; // the file at work
    qulonglong totalBytes = 0, doneBytes = 0;
    qulonglong totalFiles = 0, doneFiles = 0;

    QList<double> samples; // bytes per second, for the graph
    int perSample = 1; // ticks that one sample stands for
    int pending = 0;
    double pendingSum = 0;
    double speed = 0, peak = 0;
    qint64 activeMs = 0;
    qulonglong lastBytes = 0;
    int quietTicks = 0;
};

/**
 * Takes over the progress of copies and moves from KDE's own window: one window lists them all, and
 * those that share a drive or a server take turns. Everything else is left to the tracker that was there.
 */
class DOLPHIN_EXPORT TransferManager : public KJobTrackerInterface
{
    Q_OBJECT

public:
    /** Makes KIO report to it. Called once, when the application starts. */
    static void install();
    static TransferManager *instance(); // null unless installed

    void registerJob(KJob *job) override;
    void unregisterJob(KJob *job) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

    const QList<Transfer *> &transfers() const;
    Transfer *transferFor(const KJob *job) const;
    void showWindow();

    void startNow(Transfer *transfer);
    void setPaused(Transfer *transfer, bool paused);
    void cancel(Transfer *transfer);
    /** Moves a waiting transfer before (-1) or after (1) the waiting one next to it. */
    void move(Transfer *transfer, int by);
    /** Starts what may start now. */
    void schedule();

    static constexpr int TickMs = 500;

Q_SIGNALS:
    void changed(); // the list, or something in it

protected Q_SLOTS:
    void finished(KJob *job) override;
    void suspended(KJob *job) override;
    void resumed(KJob *job) override;
    void description(KJob *job, const QString &title, const QPair<QString, QString> &field1, const QPair<QString, QString> &field2) override;
    void totalAmount(KJob *job, KJob::Unit unit, qulonglong amount) override;
    void processedAmount(KJob *job, KJob::Unit unit, qulonglong amount) override;

private:
    explicit TransferManager(KJobTrackerInterface *fallback, QObject *parent);
    void remove(Transfer *transfer);
    void start(Transfer *transfer);
    void writeTicket(const Transfer &transfer) const;
    void tick();
    void updateWindow();

    KJobTrackerInterface *m_fallback;
    QSet<KJob *> m_passedOn;
    QList<Transfer *> m_transfers;
    QString m_ticketDir;
    QPointer<TransferWindow> m_window;
    QTimer m_tick;
    QElapsedTimer m_sinceTick;
    QTimer m_showDelay;
    int m_questions = 0; // "File Already Exists" and the like, on screen
    int m_serial = 0;
    std::unique_ptr<QEventLoopLocker> m_keepRunning;
};

#endif
