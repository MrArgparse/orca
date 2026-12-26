/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "transfermanager.h"

#include "operations/operationslog.h"

#include "dolphin_generalsettings.h"
#include "transferwindow.h"

#include <KIO/CopyJob>
#include <KIO/JobTracker>
#include <KJobWidgets>
#include <KLocalizedString>
#include <KMountPoint>

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <cerrno>
#include <csignal>

namespace
{
TransferManager *s_instance = nullptr;

struct Volume {
    QString key; // equal for what has to take turns
    QString name; // what to call it
    QString mount;
};

Volume volumeOf(const QUrl &url)
{
    if (!url.isLocalFile()) {
        const QString host = url.host().isEmpty() ? url.scheme() : url.host();
        return {QLatin1String("host:") + host, host, host};
    }
    QString path = url.toLocalFile();
    while (!QFileInfo::exists(path) && path.size() > 1) {
        path = QFileInfo(path).path(); // a destination that is yet to be made
    }
    const auto mount = KMountPoint::currentMountPoints().findByPath(path);
    if (!mount) {
        return {QStringLiteral("disk:?"), path, path};
    }
    const QString source = mount->mountedFrom();
    if (source.startsWith(QLatin1String("//"))) { // SMB: all shares of one server
        const QString host = source.section(QLatin1Char('/'), 2, 2);
        return {QLatin1String("host:") + host, host, mount->mountPoint()};
    }
    if (mount->mountType().startsWith(QLatin1String("nfs"))) {
        const QString host = source.section(QLatin1Char(':'), 0, 0);
        return {QLatin1String("host:") + host, host, mount->mountPoint()};
    }
    QString device = source;
    if (source.startsWith(QLatin1String("/dev/"))) {
        // The disk rather than the partition
        const QString real = QFileInfo(source).canonicalFilePath();
        const QString sys = QFileInfo(QLatin1String("/sys/class/block/") + QFileInfo(real.isEmpty() ? source : real).fileName()).canonicalFilePath();
        if (!sys.isEmpty()) {
            device = QFileInfo(sys + QLatin1String("/partition")).exists() ? QFileInfo(QFileInfo(sys).path()).fileName() : QFileInfo(sys).fileName();
        }
    }
    const QString name = mount->mountPoint() == QLatin1String("/") ? i18nc("@info a drive", "the system drive") : mount->mountPoint();
    return {QLatin1String("disk:") + device, name, mount->mountPoint()};
}

struct Ticket {
    qint64 order = 0;
    bool running = false;
    QStringList volumes;
};

/** The transfers of every Orca window, dropping those whose window is gone. */
QHash<QString, Ticket> readTickets(const QString &dir)
{
    QHash<QString, Ticket> tickets;
    const QStringList files = QDir(dir).entryList({QStringLiteral("*.ticket")}, QDir::Files);
    for (const QString &name : files) {
        const QStringList parts = name.chopped(7).split(QLatin1Char('-'));
        const pid_t pid = parts.value(0).toInt();
        if (pid <= 0 || (::kill(pid, 0) != 0 && errno == ESRCH)) {
            QFile::remove(dir + name);
            continue;
        }
        QFile file(dir + name);
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QList<QByteArray> lines = file.readAll().split('\n');
        if (lines.size() >= 3) {
            tickets.insert(dir + name,
                           {lines.at(1).toLongLong(), lines.at(0) == "R", QString::fromUtf8(lines.at(2)).split(QLatin1Char('\t'), Qt::SkipEmptyParts)});
        }
    }
    return tickets;
}

bool shares(const QStringList &a, const QStringList &b)
{
    return std::any_of(a.cbegin(), a.cend(), [&b](const QString &volume) {
        return b.contains(volume);
    });
}
}

void TransferManager::install()
{
    if (!s_instance) {
        s_instance = new TransferManager(KIO::getJobTracker(), qApp);
        KIO::setJobTracker(s_instance);
        qApp->installEventFilter(s_instance);
    }
}

TransferManager *TransferManager::instance()
{
    return s_instance;
}

TransferManager::TransferManager(KJobTrackerInterface *fallback, QObject *parent)
    : KJobTrackerInterface(parent)
    , m_fallback(fallback)
    , m_ticketDir(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + QLatin1String("/orca-transfers/"))
{
    QDir().mkpath(m_ticketDir);
    m_tick.setInterval(TickMs);
    connect(&m_tick, &QTimer::timeout, this, &TransferManager::tick);
    // Small copies are over before there is anything to show
    m_showDelay.setSingleShot(true);
    m_showDelay.setInterval(500);
    connect(&m_showDelay, &QTimer::timeout, this, &TransferManager::showWindow);
}

const QList<Transfer *> &TransferManager::transfers() const
{
    return m_transfers;
}

Transfer *TransferManager::transferFor(const KJob *job) const
{
    for (Transfer *transfer : m_transfers) {
        if (transfer->job == job) {
            return transfer;
        }
    }
    return nullptr;
}

void TransferManager::registerJob(KJob *job)
{
    OperationsLog::instance().watch(job);

    auto copy = qobject_cast<KIO::CopyJob *>(job);
    if (!copy || copy->destUrl().scheme() == QLatin1String("trash")) {
        m_passedOn.insert(job);
        m_fallback->registerJob(job);
        return;
    }

    auto transfer = new Transfer;
    transfer->job = job;
    transfer->mode = copy->operationMode();
    const QList<QUrl> sources = copy->srcUrls();
    const QUrl dest = copy->destUrl();
    transfer->sources = sources.size();
    transfer->name = sources.size() == 1 ? sources.first().fileName() : i18ncp("@info", "%1 item", "%1 items", sources.size());
    transfer->from = sources.value(0).adjusted(QUrl::RemoveFilename | QUrl::StripTrailingSlash).toDisplayString(QUrl::PreferLocalFile);
    transfer->to = dest.toDisplayString(QUrl::PreferLocalFile);

    const Volume target = volumeOf(dest);
    QList<Volume> volumes{target};
    bool withinOneMount = true;
    for (const QUrl &url : sources) {
        const Volume volume = volumeOf(url);
        volumes << volume;
        withinOneMount &= volume.mount == target.mount;
    }
    for (const Volume &volume : std::as_const(volumes)) {
        if (!transfer->volumes.contains(volume.key)) {
            transfer->volumes << volume.key;
            transfer->volumeNames << volume.name;
        }
    }
    // Moving within one file system only renames, and linking copies nothing: no need to wait
    if (copy->operationMode() == KIO::CopyJob::Link || (copy->operationMode() == KIO::CopyJob::Move && withinOneMount)) {
        transfer->volumes.clear();
    }

    // When it was asked for, which orders the queue across windows
    transfer->order = QDateTime::currentMSecsSinceEpoch() * 1000 + (m_serial % 1000);
    transfer->ticket = m_ticketDir + QStringLiteral("%1-%2.ticket").arg(QCoreApplication::applicationPid()).arg(++m_serial);

    // Held until schedule() lets it go. A job suspended before its first step has not begun at all.
    transfer->waiting = !transfer->volumes.isEmpty() && GeneralSettings::queueTransfers() && job->suspend();
    m_transfers << transfer;
    writeTicket(*transfer);

    KJobTrackerInterface::registerJob(job);
    if (!m_tick.isActive()) {
        m_sinceTick.start();
        m_tick.start();
    }
    if (!m_keepRunning) {
        m_keepRunning = std::make_unique<QEventLoopLocker>();
    }
    // After the caller has given the job its window, and after the job's own first step
    QTimer::singleShot(0, this, [this] {
        schedule();
        updateWindow();
    });
}

void TransferManager::unregisterJob(KJob *job)
{
    if (m_passedOn.remove(job)) {
        m_fallback->unregisterJob(job);
        return;
    }
    KJobTrackerInterface::unregisterJob(job);
    if (Transfer *transfer = transferFor(job)) {
        remove(transfer);
    }
}

void TransferManager::finished(KJob *job)
{
    if (Transfer *transfer = transferFor(job)) {
        remove(transfer);
    }
}

void TransferManager::remove(Transfer *transfer)
{
    QFile::remove(transfer->ticket);
    m_transfers.removeOne(transfer);
    delete transfer;
    if (m_transfers.isEmpty()) {
        m_tick.stop();
        m_showDelay.stop();
        if (m_window) {
            m_window->hide();
        }
        m_keepRunning.reset();
    }
    Q_EMIT changed();
    QTimer::singleShot(0, this, &TransferManager::schedule);
}

void TransferManager::writeTicket(const Transfer &transfer) const
{
    QSaveFile file(transfer.ticket);
    if (file.open(QIODevice::WriteOnly)) {
        file.write((transfer.waiting ? "W\n" : "R\n") + QByteArray::number(transfer.order) + '\n' + transfer.volumes.join(QLatin1Char('\t')).toUtf8() + '\n');
        file.commit();
    }
}

void TransferManager::start(Transfer *transfer)
{
    transfer->waiting = false;
    writeTicket(*transfer);
    if (transfer->job && !transfer->paused) {
        transfer->job->resume();
    }
}

void TransferManager::schedule()
{
    const bool queueing = GeneralSettings::queueTransfers();
    QList<Transfer *> waiting;
    for (Transfer *transfer : std::as_const(m_transfers)) {
        if (transfer->waiting) {
            waiting << transfer;
        }
    }
    if (waiting.isEmpty()) {
        return;
    }
    std::sort(waiting.begin(), waiting.end(), [](const Transfer *a, const Transfer *b) {
        return a->order < b->order;
    });

    QLockFile lock(m_ticketDir + QLatin1String("lock"));
    if (!lock.tryLock(200)) {
        return; // the next tick tries again
    }
    bool any = false;
    for (Transfer *transfer : std::as_const(waiting)) {
        bool blocked = false;
        if (queueing) {
            const QHash<QString, Ticket> tickets = readTickets(m_ticketDir);
            for (auto it = tickets.cbegin(); it != tickets.cend() && !blocked; ++it) {
                blocked = it.key() != transfer->ticket && (it->running || it->order < transfer->order) && shares(it->volumes, transfer->volumes);
            }
        }
        if (!blocked) {
            start(transfer);
            any = true;
        }
    }
    if (any) {
        Q_EMIT changed();
    }
}

void TransferManager::startNow(Transfer *transfer)
{
    if (transfer->waiting) {
        start(transfer);
        Q_EMIT changed();
    }
}

void TransferManager::setPaused(Transfer *transfer, bool paused)
{
    if (transfer->waiting || !transfer->job || transfer->paused == paused) {
        return;
    }
    transfer->paused = paused;
    if (paused) {
        transfer->job->suspend();
    } else {
        transfer->job->resume();
    }
    Q_EMIT changed();
}

void TransferManager::cancel(Transfer *transfer)
{
    if (transfer->job) {
        transfer->job->kill(KJob::EmitResult);
    }
}

void TransferManager::move(Transfer *transfer, int by)
{
    if (!transfer->waiting) {
        return;
    }
    QList<Transfer *> waiting;
    for (Transfer *t : std::as_const(m_transfers)) {
        if (t->waiting) {
            waiting << t;
        }
    }
    const int i = waiting.indexOf(transfer);
    if (i < 0 || i + by < 0 || i + by >= waiting.size()) {
        return;
    }
    Transfer *other = waiting.at(i + by);
    std::swap(transfer->order, other->order);
    m_transfers.swapItemsAt(m_transfers.indexOf(transfer), m_transfers.indexOf(other));
    writeTicket(*transfer);
    writeTicket(*other);
    Q_EMIT changed();
    schedule();
}

void TransferManager::suspended(KJob *job)
{
    Q_UNUSED(job)
}

void TransferManager::resumed(KJob *job)
{
    Q_UNUSED(job)
}

void TransferManager::description(KJob *job, const QString &title, const QPair<QString, QString> &field1, const QPair<QString, QString> &field2)
{
    Q_UNUSED(title)
    Q_UNUSED(field2)
    if (Transfer *transfer = transferFor(job)) {
        transfer->current = field1.second;
    }
}

void TransferManager::totalAmount(KJob *job, KJob::Unit unit, qulonglong amount)
{
    if (Transfer *transfer = transferFor(job)) {
        if (unit == KJob::Bytes) {
            transfer->totalBytes = amount;
        } else if (unit == KJob::Files) {
            transfer->totalFiles = amount;
        }
    }
}

void TransferManager::processedAmount(KJob *job, KJob::Unit unit, qulonglong amount)
{
    if (Transfer *transfer = transferFor(job)) {
        if (unit == KJob::Bytes) {
            transfer->doneBytes = amount;
        } else if (unit == KJob::Files) {
            transfer->doneFiles = amount;
        }
    }
}

void TransferManager::tick()
{
    const qint64 elapsed = std::max<qint64>(1, m_sinceTick.restart());
    for (Transfer *transfer : std::as_const(m_transfers)) {
        // A question on screen is time spent waiting for the answer, not for the drive
        if (transfer->waiting || transfer->paused || m_questions > 0) {
            transfer->speed = 0;
            continue;
        }
        transfer->activeMs += elapsed;
        const qulonglong done = transfer->doneBytes - std::min(transfer->doneBytes, transfer->lastBytes);
        transfer->lastBytes = transfer->doneBytes;
        transfer->quietTicks = done ? 0 : transfer->quietTicks + 1;
        const double now = done * 1000.0 / elapsed;
        transfer->speed = transfer->samples.isEmpty() ? now : (transfer->speed * 2 + now) / 3;
        transfer->peak = std::max(transfer->peak, transfer->speed);

        transfer->pendingSum += transfer->speed;
        if (++transfer->pending >= transfer->perSample) {
            transfer->samples << transfer->pendingSum / transfer->pending;
            transfer->pending = 0;
            transfer->pendingSum = 0;
        }
        if (transfer->samples.size() >= 240) { // a long transfer: the graph keeps all of it, more coarsely
            QList<double> halved;
            for (int i = 0; i + 1 < transfer->samples.size(); i += 2) {
                halved << (transfer->samples.at(i) + transfer->samples.at(i + 1)) / 2;
            }
            transfer->samples = halved;
            transfer->perSample *= 2;
        }
    }
    schedule(); // another window may have finished, or queueing been switched off
    Q_EMIT changed();
}

void TransferManager::updateWindow()
{
    if (m_transfers.isEmpty()) {
        return;
    }
    if (m_window && m_window->isVisible()) {
        for (Transfer *transfer : std::as_const(m_transfers)) {
            // So that "File Already Exists" opens as a dialog of this window, on top of it
            KJobWidgets::setWindow(transfer->job, m_window);
        }
    } else if (!m_showDelay.isActive()) {
        m_showDelay.start();
    }
    Q_EMIT changed();
}

void TransferManager::showWindow()
{
    // Not over a question: it shows once that has been answered
    if (m_transfers.isEmpty() || m_questions > 0) {
        return;
    }
    if (!m_window) {
        m_window = new TransferWindow(this);
    }
    m_window->show();
    m_window->raise();
    updateWindow();
}

bool TransferManager::eventFilter(QObject *watched, QEvent *event)
{
    if ((event->type() == QEvent::Show || event->type() == QEvent::Hide) && watched->isWidgetType()
        && (watched->inherits("KIO::RenameDialog") || watched->inherits("KIO::SkipDialog"))) {
        const char property[] = "orcaQuestion";
        const bool counted = watched->property(property).toBool();
        if (event->type() == QEvent::Show && !counted) {
            watched->setProperty(property, true);
            ++m_questions;
            auto dialog = static_cast<QWidget *>(watched);
            QTimer::singleShot(0, dialog, [dialog] {
                dialog->activateWindow();
            });
        } else if (event->type() == QEvent::Hide && !event->spontaneous() && counted) {
            watched->setProperty(property, false);
            if (--m_questions == 0 && !m_transfers.isEmpty()) {
                QTimer::singleShot(0, this, &TransferManager::updateWindow);
            }
        }
    }
    return false;
}

#include "moc_transfermanager.cpp"
