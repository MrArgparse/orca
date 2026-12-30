/*
 * SPDX-FileCopyrightText: 2011 Peter Penz <peter.penz19@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "kfileitemmodelrolesupdater.h"

#include "dolphindebug.h"
#include "kfileitemmodel.h"
#include "private/foldercollage.h"
#include "private/folderlabels.h"
#include "private/folderpictures.h"
#include "private/kdirectorycontentscounter.h"
#include "private/kpixmapmodifier.h"

#include <KConfig>
#include <KConfigGroup>
#include <KIO/ListJob>
#include <KIO/PreviewJob>
#include <KIconLoader>
#include <KIconUtils>
#include <KJobWidgets>
#include <KOverlayIconPlugin>
#include <KPluginMetaData>
#include <KSambaShare>
#include <KSharedConfig>

#include "dolphin_contentdisplaysettings.h"

#if HAVE_BALOO
#include "private/kbaloorolesprovider.h"
#include "private/mediadetailsreader.h"
#include <Baloo/File>
#include <Baloo/FileMonitor>
#endif

#include <QApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QPluginLoader>
#include <QPointer>
#include <QScopedValueRollback>
#include <QTimer>
#include <chrono>

using namespace std::chrono_literals;

namespace
{
// A file that changes again within this time, such as one being downloaded, is resolved once it
// has not changed for that long. The directory lister reports a file that is being written
// about every 500 ms.
constexpr auto ChangedItemQuietTime = 2s;
}

// #define KFILEITEMMODELROLESUPDATER_DEBUG

namespace
{
// Maximum time in ms that the KFileItemModelRolesUpdater
// may perform a blocking operation
const int MaxBlockTimeout = 200;
// How long sort roles are determined for before the window gets a turn
const int SortRoleSlice = 30;

// If the number of items is smaller than ResolveAllItemsLimit,
// the roles of all items will be resolved.
const int ResolveAllItemsLimit = 500;

// Not only the visible area, but up to ReadAheadPages before and after
// this area will be resolved.
const int ReadAheadPages = 5;
}

KFileItemModelRolesUpdater::KFileItemModelRolesUpdater(KFileItemModel *model, QObject *parent)
    : QObject(parent)
    , m_state(Idle)
    , m_previewChangedDuringPausing(false)
    , m_iconSizeChangedDuringPausing(false)
    , m_rolesChangedDuringPausing(false)
    , m_previewShown(false)
    , m_enlargeSmallPreviews(true)
    , m_clearPreviews(false)
    , m_finishedItems()
    , m_model(model)
    , m_iconSize()
    , m_devicePixelRatio(1.0)
    , m_firstVisibleIndex(0)
    , m_lastVisibleIndex(-1)
    , m_maximumVisibleItems(50)
    , m_roles()
    , m_resolvableRoles()
    , m_enabledPlugins()
    , m_pendingSortRoleItems()
    , m_pendingIndexes()
    , m_pendingPreviewItems()
    , m_previewJob()
    , m_hoverSequenceItem()
    , m_hoverSequenceIndex(0)
    , m_hoverSequencePreviewJob(nullptr)
    , m_hoverSequenceNumSuccessiveFailures(0)
    , m_recentlyChangedItemsTimer(nullptr)
    , m_recentlyChangedItems()
    , m_changedItems()
    , m_directoryContentsCounter(nullptr)
#if HAVE_BALOO
    , m_balooFileMonitor(nullptr)
#endif
{
    m_folderPicturesCancelled = std::make_shared<std::atomic_bool>(false);
    connect(&FolderPictures::instance(), &FolderPictures::loaded, this, &KFileItemModelRolesUpdater::slotFolderPicture);
    connect(&FolderPictures::instance(), &FolderPictures::changed, this, [this] {
        forgetFolderPictures();
        resetFolderPreviews();
    });
    Q_ASSERT(model);

    const KConfigGroup globalConfig(KSharedConfig::openConfig(), QStringLiteral("PreviewSettings"));
    m_enabledPlugins = globalConfig.readEntry("Plugins", KIO::PreviewJob::defaultPlugins());

    connect(m_model, &KFileItemModel::itemsInserted, this, &KFileItemModelRolesUpdater::slotItemsInserted);
    connect(m_model, &KFileItemModel::itemsRemoved, this, &KFileItemModelRolesUpdater::slotItemsRemoved);
    connect(m_model, &KFileItemModel::itemsChanged, this, &KFileItemModelRolesUpdater::slotItemsChanged);
    connect(m_model, &KFileItemModel::itemsMoved, this, &KFileItemModelRolesUpdater::slotItemsMoved);
    connect(m_model, &KFileItemModel::sortRoleChanged, this, &KFileItemModelRolesUpdater::slotSortRoleChanged);

    m_recentlyChangedItemsTimer = new QTimer(this);
    m_recentlyChangedItemsTimer->setSingleShot(true);
    m_changeClock.start();
    connect(m_recentlyChangedItemsTimer, &QTimer::timeout, this, &KFileItemModelRolesUpdater::resolveRecentlyChangedItems);

    m_resolvableRoles.insert("size");
    m_resolvableRoles.insert("type");
    m_resolvableRoles.insert("isExpandable");
#if HAVE_BALOO
    m_resolvableRoles += KBalooRolesProvider::instance().roles();

    m_readMediaDetails = ContentDisplaySettings::readMediaDetails();
    connect(ContentDisplaySettings::self(), &KCoreConfigSkeleton::configChanged, this, &KFileItemModelRolesUpdater::slotMediaSettingChanged);
#endif

    m_directoryContentsCounter = new KDirectoryContentsCounter(m_model, this);
    connect(m_directoryContentsCounter, &KDirectoryContentsCounter::result, this, &KFileItemModelRolesUpdater::slotDirectoryContentsCountReceived);

    const auto plugins = KPluginMetaData::findPlugins(QStringLiteral("kf6/overlayicon"), {}, KPluginMetaData::AllowEmptyMetaData);
    for (const KPluginMetaData &data : plugins) {
        auto instance = QPluginLoader(data.fileName()).instance();
        auto plugin = qobject_cast<KOverlayIconPlugin *>(instance);
        if (plugin) {
            m_overlayIconsPlugin.append(plugin);
            connect(plugin, &KOverlayIconPlugin::overlaysChanged, this, &KFileItemModelRolesUpdater::slotOverlaysChanged);
        } else {
            // not our/valid plugin, so delete the created object
            delete instance;
        }
    }
}

KFileItemModelRolesUpdater::~KFileItemModelRolesUpdater()
{
#if HAVE_BALOO
    forgetAwaitedDetails();
#endif
    *m_folderPicturesCancelled = true;
    killPreviewJob();
}

void KFileItemModelRolesUpdater::setIconSize(const QSize &size)
{
    if (size != m_iconSize) {
        m_iconSize = size;
        if (m_state == Paused) {
            m_iconSizeChangedDuringPausing = true;
        } else if (m_previewShown) {
            // An icon size change requires the regenerating of
            // all previews
            m_finishedItems.clear();
            startUpdating();
        }
    }
}

QSize KFileItemModelRolesUpdater::iconSize() const
{
    return m_iconSize;
}

void KFileItemModelRolesUpdater::setDevicePixelRatio(qreal devicePixelRatio)
{
    if (m_devicePixelRatio != devicePixelRatio) {
        m_devicePixelRatio = devicePixelRatio;
        if (m_state == Paused) {
            m_iconSizeChangedDuringPausing = true;
        } else if (m_previewShown) {
            // A dpr change requires the regenerating of all previews.
            m_finishedItems.clear();
            startUpdating();
        }
    }
}

qreal KFileItemModelRolesUpdater::devicePixelRatio() const
{
    return m_devicePixelRatio;
}

void KFileItemModelRolesUpdater::setVisibleIndexRange(int index, int count)
{
    if (index < 0) {
        index = 0;
    }
    if (count < 0) {
        count = 0;
    }

    if (index == m_firstVisibleIndex && count == m_lastVisibleIndex - m_firstVisibleIndex + 1) {
        // The range has not been changed
        return;
    }

    m_firstVisibleIndex = index;
    m_lastVisibleIndex = qMin(index + count - 1, m_model->count() - 1);

    startUpdating();
}

void KFileItemModelRolesUpdater::setMaximumVisibleItems(int count)
{
    m_maximumVisibleItems = count;
}

void KFileItemModelRolesUpdater::setPreviewsShown(bool show)
{
    if (show == m_previewShown) {
        return;
    }

    m_previewShown = show;
    if (!show) {
        m_clearPreviews = true;
    }

    updateAllPreviews();
}

bool KFileItemModelRolesUpdater::previewsShown() const
{
    return m_previewShown;
}

void KFileItemModelRolesUpdater::setEnlargeSmallPreviews(bool enlarge)
{
    if (enlarge != m_enlargeSmallPreviews) {
        m_enlargeSmallPreviews = enlarge;
        if (m_previewShown) {
            updateAllPreviews();
        }
    }
}

bool KFileItemModelRolesUpdater::enlargeSmallPreviews() const
{
    return m_enlargeSmallPreviews;
}

void KFileItemModelRolesUpdater::setEnabledPlugins(const QStringList &list)
{
    if (m_enabledPlugins != list) {
        m_enabledPlugins = list;
        if (m_previewShown) {
            updateAllPreviews();
        }
    }
}

void KFileItemModelRolesUpdater::setPaused(bool paused)
{
    if (paused == (m_state == Paused)) {
        return;
    }

    if (paused) {
        m_state = Paused;
        killPreviewJob();
    } else {
        const bool updatePreviews = (m_iconSizeChangedDuringPausing && m_previewShown) || m_previewChangedDuringPausing;
        const bool resolveAll = updatePreviews || m_rolesChangedDuringPausing;
        if (resolveAll) {
            m_finishedItems.clear();
        }

        m_iconSizeChangedDuringPausing = false;
        m_previewChangedDuringPausing = false;
        m_rolesChangedDuringPausing = false;

        if (!m_pendingSortRoleItems.isEmpty()) {
            m_state = ResolvingSortRole;
            resolveNextSortRole();
        } else {
            m_state = Idle;
        }

        startUpdating();
    }
}

void KFileItemModelRolesUpdater::resetFolderPreviews()
{
    SmallHash resetData;
    resetData.insert("iconPixmap", QPixmap());
    resetData.insert("hoverSequencePixmaps", QVariant::fromValue(QVector<QPixmap>()));
    resetData.insert("hoverSequenceWraparoundPoint", 0.0f);

    for (int index = 0; index <= m_model->count(); ++index) {
        if (m_model->fileItem(index).isDir()) {
            const auto data = m_model->data(index);
            if (data.contains("iconPixmap") || data.contains("hoverSequencePixmaps")) {
                setModelData(index, resetData);
            }
        }
    }

    updateAllPreviews();
}

void KFileItemModelRolesUpdater::setRoles(const QSet<QByteArray> &roles)
{
    if (m_roles != roles) {
        const QSet<QByteArray> addedRoles = roles - m_roles;
        for (const QByteArray &role : addedRoles) {
            if (m_resolvableRoles.contains(role)) {
                m_finishedItems.clear();
                break;
            }
        }

        m_roles = roles;

#if HAVE_BALOO
        // Check whether there is at least one role that must be resolved
        // with the help of Baloo. If this is the case, a (quite expensive)
        // resolving will be done in KFileItemModelRolesUpdater::rolesData() and
        // the role gets watched for changes.
        const KBalooRolesProvider &rolesProvider = KBalooRolesProvider::instance();
        bool hasBalooRole = false;
        QSetIterator<QByteArray> it(roles);
        while (it.hasNext()) {
            const QByteArray &role = it.next();
            if (rolesProvider.roles().contains(role)) {
                hasBalooRole = true;
                break;
            }
        }

        if (hasBalooRole && m_balooConfig.fileIndexingEnabled() && !m_balooFileMonitor) {
            m_balooFileMonitor = new Baloo::FileMonitor(this);
            connect(m_balooFileMonitor, &Baloo::FileMonitor::fileMetaDataChanged, this, &KFileItemModelRolesUpdater::applyChangedBalooRoles);
        } else if (!hasBalooRole && m_balooFileMonitor) {
            delete m_balooFileMonitor;
            m_balooFileMonitor = nullptr;
        }
#endif

        if (m_state == Paused) {
            m_rolesChangedDuringPausing = true;
        } else {
            startUpdating();
        }
    }
}

QSet<QByteArray> KFileItemModelRolesUpdater::roles() const
{
    return m_roles;
}

bool KFileItemModelRolesUpdater::isPaused() const
{
    return m_state == Paused;
}

QStringList KFileItemModelRolesUpdater::enabledPlugins() const
{
    return m_enabledPlugins;
}

void KFileItemModelRolesUpdater::setHoverSequenceState(const QUrl &itemUrl, int seqIdx)
{
    const KFileItem item = m_model->fileItem(itemUrl);

    if (item != m_hoverSequenceItem) {
        killHoverSequencePreviewJob();
    }

    m_hoverSequenceItem = item;
    m_hoverSequenceIndex = seqIdx;

    if (!m_previewShown) {
        return;
    }

    m_hoverSequenceNumSuccessiveFailures = 0;

    loadNextHoverSequencePreview();
}

void KFileItemModelRolesUpdater::slotItemsInserted(const KItemRangeList &itemRanges)
{
    QElapsedTimer timer;
    timer.start();

    // Determine the sort role synchronously for as many items as possible.
    if (m_resolvableRoles.contains(m_model->sortRole())) {
        // A set, as the results of a search come from thousands of folders and each
        // item would otherwise be compared with every one found before it
        QSet<QUrl> dirsWithAddedItems;

        // Results that arrive change nothing in the folders they come from, so
        // there is nothing to count again. Each count would sort the list once more.
        const QString scheme = m_model->directory().scheme();
        const bool searchResults = scheme == QLatin1String("orcasearch") || scheme == QLatin1String("filenamesearch");

        const bool sortingBySize = m_model->sortRole() == "size";
        // Search results are sorted before they arrive, so there is no need to hold
        // the window back until as much as possible is in its place
        const qint64 blockLimit = searchResults ? SortRoleSlice : MaxBlockTimeout;

        int insertedCount = 0;
        for (const KItemRange &range : itemRanges) {
            const int lastIndex = insertedCount + range.index + range.count - 1;
            for (int i = insertedCount + range.index; i <= lastIndex; ++i) {
                const auto fileItem = m_model->fileItem(i);
                const auto fileItemParentFolderUrl = fileItem.url().adjusted(QUrl::RemoveFilename);
                if (!searchResults) {
                    dirsWithAddedItems.insert(fileItemParentFolderUrl);
                }
                // As applySortRole() has nothing to do for the size of a file, there is
                // no need to keep a list of the files to come back to
                if (sortingBySize && !fileItem.isDir()) {
                    continue;
                }
                if (timer.elapsed() < blockLimit) {
                    applySortRole(i);
                } else {
                    m_pendingSortRoleItems.insert(fileItem);
                }
            }
            insertedCount += range.count;
        }

        recountDirectoryItems(dirsWithAddedItems);

        applySortProgressToModel();

        // If there are still items whose sort role is unknown, check if the
        // asynchronous determination of the sort role is already in progress,
        // and start it if that is not the case.
        if (!m_pendingSortRoleItems.isEmpty() && m_state != ResolvingSortRole) {
            killPreviewJob();
            m_state = ResolvingSortRole;
            resolveNextSortRole();
        }
    }

    startUpdating();
}

void KFileItemModelRolesUpdater::slotItemsRemoved(const KItemRangeList &itemRanges)
{
    Q_UNUSED(itemRanges)

    const bool allItemsRemoved = (m_model->count() == 0);
    if (allItemsRemoved) {
        forgetFolderPictures();
    }

#if HAVE_BALOO
    if (allItemsRemoved) {
        // The folder was left: what is still waiting need not be read
        forgetAwaitedDetails();
    }
    if (m_balooFileMonitor) {
        // Don't let the FileWatcher watch for removed items
        if (allItemsRemoved) {
            m_balooFileMonitor->clear();
        } else {
            QStringList newFileList;
            const QStringList oldFileList = m_balooFileMonitor->files();
            for (const QString &file : oldFileList) {
                if (m_model->index(QUrl::fromLocalFile(file)) >= 0) {
                    newFileList.append(file);
                }
            }
            m_balooFileMonitor->setFiles(newFileList);
        }
    }
#endif

    if (allItemsRemoved) {
        m_state = Idle;

        m_finishedItems.clear();
        m_pendingSortRoleItems.clear();
        m_pendingIndexes.clear();
        m_pendingPreviewItems.clear();
        m_recentlyChangedItems.clear();
        m_lastChangeTimes.clear();
        m_recentlyChangedItemsTimer->stop();
        m_changedItems.clear();
        m_hoverSequenceLoadedItems.clear();

        killPreviewJob();
        if (!m_model->showDirectoriesOnly()) {
            m_directoryContentsCounter->stopWorker();
        }
    } else {
        QSet<QUrl> dirsWithDeletedItems;
        // Only remove the items from m_finishedItems. They will be removed
        // from the other sets later on.
        QSet<KFileItem>::iterator it = m_finishedItems.begin();
        while (it != m_finishedItems.end()) {
            if (m_model->index(*it) < 0) {
                // Get the folder path of the file.
                const auto folderUrl = it->url().adjusted(QUrl::RemoveFilename);
                dirsWithDeletedItems.insert(folderUrl);
                it = m_finishedItems.erase(it);
            } else {
                ++it;
            }
        }

        recountDirectoryItems(dirsWithDeletedItems);

        // Removed items won't have hover previews loaded anymore.
        for (const KItemRange &itemRange : itemRanges) {
            int index = itemRange.index;
            for (int count = itemRange.count; count > 0; --count) {
                const KFileItem item = m_model->fileItem(index);
                m_hoverSequenceLoadedItems.remove(item);
                ++index;
            }
        }

        // The visible items might have changed.
        startUpdating();
    }
}

void KFileItemModelRolesUpdater::slotItemsMoved(KItemRange itemRange, const QList<int> &movedToIndexes)
{
    Q_UNUSED(itemRange)
    Q_UNUSED(movedToIndexes)

    // The visible items might have changed.
    startUpdating();
}

void KFileItemModelRolesUpdater::slotItemsChanged(const KItemRangeList &itemRanges, const QSet<QByteArray> &roles)
{
    Q_UNUSED(roles)

    // Ignore changes this updater applied itself through setModelData(); they
    // are already resolved and must not trigger another round of resolving.
    if (m_applyingChangesToModel) {
        return;
    }

    const qint64 now = m_changeClock.elapsed();
    const qint64 quietTime = std::chrono::milliseconds(ChangedItemQuietTime).count();
    bool resolveNow = false;
    for (const KItemRange &itemRange : itemRanges) {
        int index = itemRange.index;
        for (int count = itemRange.count; count > 0; --count) {
            const KFileItem item = m_model->fileItem(index);
            const auto lastChange = m_lastChangeTimes.constFind(item.url());
            const bool changedRecently = lastChange != m_lastChangeTimes.constEnd() && now - *lastChange < quietTime;
            m_lastChangeTimes.insert(item.url(), now);
            if (changedRecently) {
                m_recentlyChangedItems.insert(item);
            } else {
                m_changedItems.insert(item);
                resolveNow = true;
            }
            ++index;
        }
    }

    if (!m_recentlyChangedItems.isEmpty() && !m_recentlyChangedItemsTimer->isActive()) {
        m_recentlyChangedItemsTimer->start(ChangedItemQuietTime);
    }
    if (resolveNow) {
        updateChangedItems();
    }
}

void KFileItemModelRolesUpdater::slotSortRoleChanged(const QByteArray &current, const QByteArray &previous)
{
    Q_UNUSED(current)
    Q_UNUSED(previous)

    if (m_resolvableRoles.contains(current)) {
        m_pendingSortRoleItems.clear();
        m_finishedItems.clear();

        const int count = m_model->count();
        QElapsedTimer timer;
        timer.start();

        // Determine the sort role synchronously for as many items as possible.
        for (int index = 0; index < count; ++index) {
            if (timer.elapsed() < MaxBlockTimeout) {
                applySortRole(index);
            } else {
                m_pendingSortRoleItems.insert(m_model->fileItem(index));
            }
        }

        applySortProgressToModel();

        if (!m_pendingSortRoleItems.isEmpty()) {
            // Trigger the asynchronous determination of the sort role.
            killPreviewJob();
            m_state = ResolvingSortRole;
            resolveNextSortRole();
        }
    } else {
        m_state = Idle;
        m_pendingSortRoleItems.clear();
        applySortProgressToModel();
    }
}

void KFileItemModelRolesUpdater::slotGotPreview(const KFileItem &item, const QImage &image)
{
    if (m_state != PreviewJobRunning) {
        return;
    }

    m_changedItems.remove(item);

    const int index = m_model->index(item);
    if (index < 0) {
        return;
    }

    if (!folderPicture(item).isNull()) {
        slotPreviewFailed(item); // which puts the folder's own picture there
        return;
    }

    // A colored folder keeps its icon: the preview would be drawn on the icon theme's folder.
    if (item.isDir() && !FolderLabels::instance()->color(item).isEmpty()) {
        slotPreviewFailed(item);
        return;
    }

    SmallHash data = rolesData(item, index);
    data.insert("iconPixmap", transformPreviewImage(image));
    data.insert("supportsSequencing", m_previewJob && m_previewJob->handlesSequences());

    setModelData(index, data);
    Q_EMIT previewJobFinished(); // For unit testing

    applyResolvedRoles(index, ResolveAll, item);
    m_finishedItems.insert(item);
}

void KFileItemModelRolesUpdater::slotPreviewFailed(const KFileItem &item)
{
    if (m_state != PreviewJobRunning) {
        return;
    }

    m_changedItems.remove(item);

    const int index = m_model->index(item);
    if (index >= 0) {
        SmallHash data;
        data.insert("iconPixmap", folderPicture(item));

        setModelData(index, data);

        applyResolvedRoles(index, ResolveAll, item);
        m_finishedItems.insert(item);
    }
}

void KFileItemModelRolesUpdater::slotPreviewJobFinished()
{
    m_previewJob = nullptr;

    if (m_state != PreviewJobRunning) {
        return;
    }

    m_state = Idle;

    if (!m_pendingPreviewItems.isEmpty()) {
        startPreviewJob();
    } else {
        if (!m_changedItems.isEmpty()) {
            updateChangedItems();
        }
    }
}

void KFileItemModelRolesUpdater::slotHoverSequenceGotPreview(const KFileItem &item, const QImage &image)
{
    const int index = m_model->index(item);
    if (index < 0) {
        return;
    }

    SmallHash data = m_model->data(index);
    QVector<QPixmap> pixmaps = data["hoverSequencePixmaps"].value<QVector<QPixmap>>();
    const int loadedIndex = pixmaps.size();

    float wap = m_hoverSequencePreviewJob->sequenceIndexWraparoundPoint();
    if (!m_hoverSequencePreviewJob->handlesSequences()) {
        wap = 1.0f;
    }
    if (wap >= 0.0f) {
        data["hoverSequenceWraparoundPoint"] = wap;
        setModelData(index, data);
    }

    // For hover sequence previews we never load index 0, because that's just the regular preview
    // in "iconPixmap". But that means we'll load index 1 even for thumbnailers that don't support
    // sequences, in which case we can just throw away the preview because it's the same as for
    // index 0. Unfortunately we can't find it out earlier :(
    if (wap < 0.0f || loadedIndex < static_cast<int>(wap)) {
        // Add the preview to the model data

        const QPixmap scaledPixmap = transformPreviewImage(image);

        pixmaps.append(scaledPixmap);
        data["hoverSequencePixmaps"] = QVariant::fromValue(pixmaps);

        setModelData(index, data);

        const auto loadedIt = std::find(m_hoverSequenceLoadedItems.begin(), m_hoverSequenceLoadedItems.end(), item);
        if (loadedIt == m_hoverSequenceLoadedItems.end()) {
            m_hoverSequenceLoadedItems.push_back(item);
            trimHoverSequenceLoadedItems();
        }
    }

    m_hoverSequenceNumSuccessiveFailures = 0;
}

void KFileItemModelRolesUpdater::slotHoverSequencePreviewFailed(const KFileItem &item)
{
    const int index = m_model->index(item);
    if (index < 0) {
        return;
    }

    static const int numRetries = 2;

    SmallHash data = m_model->data(index);
    QVector<QPixmap> pixmaps = data["hoverSequencePixmaps"].value<QVector<QPixmap>>();

    qCDebug(DolphinDebug).nospace() << "Failed to generate hover sequence preview #" << pixmaps.size() << " for file " << item.url().toString() << " (attempt "
                                    << (m_hoverSequenceNumSuccessiveFailures + 1) << "/" << (numRetries + 1) << ")";

    if (m_hoverSequenceNumSuccessiveFailures >= numRetries) {
        // Give up and simply duplicate the previous sequence image (if any)

        pixmaps.append(pixmaps.empty() ? QPixmap() : pixmaps.last());
        data["hoverSequencePixmaps"] = QVariant::fromValue(pixmaps);

        if (!data.contains("hoverSequenceWraparoundPoint")) {
            // hoverSequenceWraparoundPoint is only available when PreviewJob succeeds, so unless
            // it has previously succeeded, it's best to assume that it just doesn't handle
            // sequences instead of trying to load the next image indefinitely.
            data["hoverSequenceWraparoundPoint"] = 1.0f;
        }

        m_model->setData(index, data);

        m_hoverSequenceNumSuccessiveFailures = 0;
    } else {
        // Retry

        m_hoverSequenceNumSuccessiveFailures++;
    }

    // Next image in the sequence (or same one if the retry limit wasn't reached yet) will be
    // loaded automatically, because slotHoverSequencePreviewJobFinished() will be triggered
    // even when PreviewJob fails.
}

void KFileItemModelRolesUpdater::slotHoverSequencePreviewJobFinished()
{
    const int index = m_model->index(m_hoverSequenceItem);
    if (index < 0) {
        m_hoverSequencePreviewJob = nullptr;
        return;
    }

    // Since a PreviewJob can only have one associated sequence index, we can only generate
    // one sequence image per job, so we have to start another one for the next index.

    // Load the next image in the sequence
    m_hoverSequencePreviewJob = nullptr;
    loadNextHoverSequencePreview();
}

void KFileItemModelRolesUpdater::resolveNextSortRole()
{
    if (m_state != ResolvingSortRole) {
        return;
    }

    // As many as fit in a moment: one for each turn of the event loop takes minutes for a
    // large folder, most of it spent going around
    QElapsedTimer timer;
    timer.start();
    QSet<KFileItem>::iterator it = m_pendingSortRoleItems.begin();
    while (it != m_pendingSortRoleItems.end() && timer.elapsed() < SortRoleSlice) {
        const KFileItem item = *it;
        const int index = m_model->index(item);

        // Continue if the sort role has already been determined for the
        // item, and the item has not been changed recently.
        if (!m_changedItems.contains(item) && m_model->data(index).contains(m_model->sortRole())) {
            it = m_pendingSortRoleItems.erase(it);
            continue;
        }

        applySortRole(index);
        it = m_pendingSortRoleItems.erase(it);
    }

    if (!m_pendingSortRoleItems.isEmpty()) {
        applySortProgressToModel();
        QTimer::singleShot(0, this, &KFileItemModelRolesUpdater::resolveNextSortRole);
    } else {
        m_state = Idle;

        // Prevent that we try to update the items twice.
        disconnect(m_model, &KFileItemModel::itemsMoved, this, &KFileItemModelRolesUpdater::slotItemsMoved);
        applySortProgressToModel();
        connect(m_model, &KFileItemModel::itemsMoved, this, &KFileItemModelRolesUpdater::slotItemsMoved);
        startUpdating();
    }
}

void KFileItemModelRolesUpdater::resolveNextPendingRoles()
{
    if (m_state != ResolvingAllRoles) {
        return;
    }

    while (!m_pendingIndexes.isEmpty()) {
        const int index = m_pendingIndexes.takeFirst();
        const KFileItem item = m_model->fileItem(index);

        if (m_finishedItems.contains(item)) {
            continue;
        }

        applyResolvedRoles(index, ResolveAll);
        m_finishedItems.insert(item);
        m_changedItems.remove(item);
        break;
    }

    if (!m_pendingIndexes.isEmpty()) {
        QTimer::singleShot(0, this, &KFileItemModelRolesUpdater::resolveNextPendingRoles);
    } else {
        m_state = Idle;

        if (m_clearPreviews) {
            // Only go through the list if there are items which might still have previews.
            if (m_finishedItems.count() != m_model->count()) {
                SmallHash data;
                data.insert("iconPixmap", QPixmap());
                data.insert("hoverSequencePixmaps", QVariant::fromValue(QVector<QPixmap>()));

                for (int index = 0; index <= m_model->count(); ++index) {
                    if (m_model->data(index).contains("iconPixmap") || m_model->data(index).contains("hoverSequencePixmaps")) {
                        setModelData(index, data);
                    }
                }
            }
            m_clearPreviews = false;
        }

        if (!m_changedItems.isEmpty()) {
            updateChangedItems();
        }
    }
}

void KFileItemModelRolesUpdater::resolveRecentlyChangedItems()
{
    const qint64 now = m_changeClock.elapsed();
    const qint64 quietTime = std::chrono::milliseconds(ChangedItemQuietTime).count();
    qint64 nextCheck = quietTime;
    for (auto it = m_recentlyChangedItems.begin(); it != m_recentlyChangedItems.end();) {
        const qint64 quietFor = now - m_lastChangeTimes.value(it->url());
        if (quietFor >= quietTime) {
            m_changedItems.insert(*it);
            it = m_recentlyChangedItems.erase(it);
        } else {
            nextCheck = qMin(nextCheck, quietTime - quietFor);
            ++it;
        }
    }
    // A change after the quiet time counts as a first change again.
    m_lastChangeTimes.removeIf([now, quietTime](const auto &entry) {
        return now - entry.value() >= quietTime;
    });

    if (!m_recentlyChangedItems.isEmpty()) {
        m_recentlyChangedItemsTimer->start(std::chrono::milliseconds(nextCheck));
    }
    updateChangedItems();
}

void KFileItemModelRolesUpdater::applyChangedBalooRoles(const QString &file)
{
#if HAVE_BALOO
    const KFileItem item = m_model->fileItem(QUrl::fromLocalFile(file));

    if (item.isNull()) {
        // itemUrl is not in the model anymore, probably because
        // the corresponding file has been deleted in the meantime.
        return;
    }
    applyChangedBalooRolesForItem(item);
#else
    Q_UNUSED(file)
#endif
}

void KFileItemModelRolesUpdater::applyChangedBalooRolesForItem(const KFileItem &item)
{
#if HAVE_BALOO
    Baloo::File file(item.localPath());
    file.load();

    const KBalooRolesProvider &rolesProvider = KBalooRolesProvider::instance();
    SmallHash data;

    const auto roles = rolesProvider.roles();
    for (const QByteArray &role : roles) {
        // Overwrite all the role values with an empty QVariant, because the roles
        // provider doesn't overwrite it when the property value list is empty.
        // See bug 322348
        data.insert(role, QVariant());
    }

    SmallHash roleValues = rolesProvider.roleValues(file, m_roles);
    for (const auto &[key, value] : roleValues) {
        data.insert(key, value);
    }

    if (readsMediaDetails(item)) {
        const QString path = item.localPath();
        const qint64 modified = item.time(KFileItem::ModificationTime).toSecsSinceEpoch();
        const qint64 size = item.size();
        MediaDetailsReader &reader = MediaDetailsReader::instance();
        KFileMetaData::PropertyMultiMap properties;
        if (reader.lookup(path, modified, size, properties)) {
            roleValues = rolesProvider.roleValues(properties, path, m_roles);
            for (const auto &[key, value] : roleValues) {
                data.insert(key, value);
            }
        } else {
            connect(&reader, &MediaDetailsReader::ready, this, &KFileItemModelRolesUpdater::slotMediaDetailsReady, Qt::UniqueConnection);
            if (!m_awaitedDetails.contains(path)) {
                reader.request(path, modified, size);
            }
            m_awaitedDetails.insert(path, item.url());
        }
    }

    const int index = m_model->index(item);
    setModelData(index, data);
#else
#ifndef Q_CC_MSVC
    Q_UNUSED(item)
#endif
#endif
}

bool KFileItemModelRolesUpdater::readsMediaDetails(const KFileItem &item)
{
#if HAVE_BALOO
    if (!m_readMediaDetails || item.isDir() || item.localPath().isEmpty()) {
        return false;
    }
    const QSet<QByteArray> wanted = QSet<QByteArray>(m_roles).intersect(KBalooRolesProvider::instance().mediaRoles());
    if (wanted.isEmpty()) {
        return false;
    }
    // Counting lines and words means reading a text file from end to end
    if (!wanted.contains("lineCount") && !wanted.contains("wordCount") && item.mimetype().startsWith(QLatin1String("text/"))) {
        return false;
    }
    const QString folder = QFileInfo(item.localPath()).path();
    auto it = m_folderLacksIndex.constFind(folder);
    if (it == m_folderLacksIndex.constEnd()) {
        it = m_folderLacksIndex.insert(folder, !KFileItemModel::indexLacksReason(QUrl::fromLocalFile(folder)).isEmpty());
    }
    return it.value();
#else
    Q_UNUSED(item)
    return false;
#endif
}

void KFileItemModelRolesUpdater::slotMediaDetailsReady(const QString &path)
{
    const auto it = m_awaitedDetails.constFind(path);
    if (it == m_awaitedDetails.constEnd()) {
        return;
    }
    const KFileItem item = m_model->fileItem(it.value());
    m_awaitedDetails.erase(it);
    if (!item.isNull()) {
        applyChangedBalooRolesForItem(item);
    }
}

void KFileItemModelRolesUpdater::slotMediaSettingChanged()
{
    if (m_readMediaDetails == ContentDisplaySettings::readMediaDetails()) {
        return;
    }
    m_readMediaDetails = !m_readMediaDetails;
    forgetAwaitedDetails();
    m_finishedItems.clear();
    startUpdating();
}

void KFileItemModelRolesUpdater::forgetAwaitedDetails()
{
#if HAVE_BALOO
    for (auto it = m_awaitedDetails.constBegin(); it != m_awaitedDetails.constEnd(); ++it) {
        MediaDetailsReader::instance().cancel(it.key());
    }
    m_awaitedDetails.clear();
    m_folderLacksIndex.clear();
#endif
}

void KFileItemModelRolesUpdater::slotDirectoryContentsCountReceived(const QString &path, int count, long long size)
{
    const bool getIsExpandableRole = m_roles.contains("isExpandable");
    const bool getSizeRole = m_roles.contains("size");

    if (getSizeRole || getIsExpandableRole) {
        const int index = m_model->index(QUrl::fromLocalFile(path));
        if (index >= 0) {
            SmallHash data;

            if (getSizeRole) {
                data.insert("count", count);
                data.insert("size", QVariant::fromValue(size));
            }
            if (getIsExpandableRole) {
                data.insert("isExpandable", count > 0);
            }

            setModelData(index, data);
        }
    }
}

void KFileItemModelRolesUpdater::startUpdating()
{
    if (m_state == Paused) {
        return;
    }

    if (m_finishedItems.count() == m_model->count()) {
        // All roles have been resolved already.
        m_state = Idle;
        return;
    }

    // Terminate all updates that are currently active.
    killPreviewJob();
    m_pendingIndexes.clear();

#if HAVE_BALOO
    // What is on screen now is read before what was asked for earlier
    if (m_readMediaDetails && !m_awaitedDetails.isEmpty()) {
        QStringList visible;
        for (int i = m_firstVisibleIndex; i <= m_lastVisibleIndex && i < m_model->count(); ++i) {
            visible.append(m_model->fileItem(i).localPath());
        }
        MediaDetailsReader::instance().prioritize(visible);
    }
#endif

    QElapsedTimer timer;
    timer.start();

    // Determine the icons for the visible items synchronously.
    updateVisibleIcons();

    // A detailed update of the items in and near the visible area
    // only makes sense if sorting is finished.
    if (m_state == ResolvingSortRole) {
        return;
    }

    // Start the preview job or the asynchronous resolving of all roles.
    QList<int> indexes = indexesToResolve();

    if (m_previewShown) {
        m_pendingPreviewItems.clear();
        m_pendingPreviewItems.reserve(indexes.count());

        for (int index : std::as_const(indexes)) {
            const KFileItem item = m_model->fileItem(index);
            if (!m_finishedItems.contains(item)) {
                m_pendingPreviewItems.append(item);
            }
        }

        startPreviewJob();
    } else {
        m_pendingIndexes = indexes;
        // Trigger the asynchronous resolving of all roles.
        m_state = ResolvingAllRoles;
        QTimer::singleShot(0, this, &KFileItemModelRolesUpdater::resolveNextPendingRoles);
    }
}

void KFileItemModelRolesUpdater::updateVisibleIcons()
{
    int lastVisibleIndex = m_lastVisibleIndex;
    if (lastVisibleIndex <= 0) {
        // Guess a reasonable value for the last visible index if the view
        // has not told us about the real value yet.
        lastVisibleIndex = qMin(m_firstVisibleIndex + m_maximumVisibleItems, m_model->count() - 1);
        if (lastVisibleIndex <= 0) {
            lastVisibleIndex = qMin(200, m_model->count() - 1);
        }
    }

    QElapsedTimer timer;
    timer.start();

    // Try to determine the final icons for all visible items.
    int index;
    for (index = m_firstVisibleIndex; index <= lastVisibleIndex && timer.elapsed() < MaxBlockTimeout; ++index) {
        applyResolvedRoles(index, ResolveFast);
    }

    // KFileItemListView::initializeItemListWidget(KItemListWidget*) will load
    // preliminary icons (i.e., without mime type determination) for the
    // remaining items.
}

void KFileItemModelRolesUpdater::requestFolderPictures(const KFileItemList &items)
{
    FolderPictures &pictures = FolderPictures::instance();
    const FolderPictures::Settings &settings = pictures.settings();
    if (!settings.enabled) {
        return;
    }
    for (const KFileItem &item : items) {
        const QString path = item.localPath();
        if (path.isEmpty() || !item.isDir() || (!settings.onShares && item.isSlow())) {
            continue;
        }
        m_folderPictureUrls.insert(path, item.url());
        pictures.request(path, m_folderPicturesCancelled);
    }
}

void KFileItemModelRolesUpdater::slotFolderPicture(const QString &folder, const QImage &picture, const std::shared_ptr<std::atomic_bool> &cancelled)
{
    if (cancelled != m_folderPicturesCancelled || !m_previewShown) {
        return;
    }
    const int index = m_model->index(m_folderPictureUrls.value(folder));
    if (index < 0) {
        return;
    }
    const KFileItem item = m_model->fileItem(index);
    if (picture.isNull()) {
        // It has gone: the folder gets its usual look back
        if (m_folderPictures.remove(folder)) {
            SmallHash data;
            data.insert("iconPixmap", QPixmap());
            setModelData(index, data);
        }
        return;
    }
    const FolderPictures::Settings &settings =
        FolderPictures::instance().settings();
    const qreal angle =
        settings.previewTilt ? FolderPictures::tiltOf(folder) : 0;
    QImage image = picture;
    if (!settings.pictureOnly) {
      QString name = FolderLabels::instance()->iconName(item);
      if (name.isEmpty()) {
        name = item.iconName();
      }
      image = FolderPictures::onFolder(
          picture,
          QIcon::fromTheme(name, QIcon::fromTheme(QStringLiteral("folder"))),
          angle, settings.previewBorder);
    }
    // An image with room for transparency gets no frame
    if (settings.pictureOnly && !settings.previewBorder) {
      image.convertTo(QImage::Format_ARGB32_Premultiplied);
    }
    QPixmap pixmap = transformPreviewImage(image);
    if (settings.pictureOnly && angle != 0) {
      // Turned after the frame is on, so that the frame leans with the picture
      pixmap =
          QPixmap::fromImage(FolderPictures::tilted(pixmap.toImage(), angle));
    }
    m_folderPictures.insert(folder, pixmap);
    SmallHash data;
    data.insert("iconPixmap", pixmap);
    data.insert("hoverSequencePixmaps", QVariant::fromValue(QVector<QPixmap>()));
    setModelData(index, data);
}

QPixmap KFileItemModelRolesUpdater::folderPicture(const KFileItem &item) const
{
    return item.isDir() ? m_folderPictures.value(item.localPath()) : QPixmap();
}

void KFileItemModelRolesUpdater::forgetFolderPictures()
{
    *m_folderPicturesCancelled = true;
    m_folderPicturesCancelled = std::make_shared<std::atomic_bool>(false);
    m_folderPictures.clear();
    m_folderPictureUrls.clear();
}

bool KFileItemModelRolesUpdater::drawsFolderPreview(
    const KFileItem &item) const {
  const FolderPictures::Settings &settings =
      FolderPictures::instance().settings();
  if ((settings.previewBorder && settings.previewTilt) || !item.isDir() ||
      item.localPath().isEmpty() ||
      !m_enabledPlugins.contains(QLatin1String("directorythumbnail")) ||
      !FolderLabels::instance()->color(item).isEmpty()) {
    return false;
  }
  // As KDE: none on a share unless previews of files there are allowed
  return !item.isSlow() ||
         KSharedConfig::openConfig()
                 ->group(QStringLiteral("PreviewSettings"))
                 .readEntry<qulonglong>("MaximumRemoteSize", 0) > 0;
}

FolderCollage *
KFileItemModelRolesUpdater::createFolderCollage(const KFileItem &item,
                                                int page) {
  const FolderPictures::Settings &settings =
      FolderPictures::instance().settings();
  FolderCollage::Options options;
  options.devicePixelRatio = m_devicePixelRatio;
  options.folder = QIcon::fromTheme(item.iconName(),
                                    QIcon::fromTheme(QStringLiteral("folder")))
                       .pixmap(cacheSize(), m_devicePixelRatio)
                       .toImage();
  const QSize wanted = cacheSize() * m_devicePixelRatio;
  if (options.folder.width() < wanted.width()) {
    options.folder = options.folder.scaled(wanted, Qt::KeepAspectRatio,
                                           Qt::SmoothTransformation);
  }
  options.plugins = m_enabledPlugins;
  options.page = page;
  options.border = settings.previewBorder;
  options.tilt = settings.previewTilt;
  options.breeze = FolderPictures::isBreezeFolder(item.iconName());
  return new FolderCollage(item, options, this);
}

void KFileItemModelRolesUpdater::startFolderCollages() {
  while (m_collages.size() < 2 && !m_pendingCollages.isEmpty()) {
    const KFileItem item = m_pendingCollages.takeFirst();
    if (m_model->index(item) < 0) {
      continue;
    }
    FolderCollage *job = createFolderCollage(item, 0);
    connect(job, &FolderCollage::finished, this,
            &KFileItemModelRolesUpdater::slotFolderCollage);
    m_collages.append(job);
  }
}

void KFileItemModelRolesUpdater::slotFolderCollage(FolderCollage *job,
                                                   const QImage &image,
                                                   int pages) {
  m_collages.removeOne(job);
  const KFileItem item = job->folder();
  const int index = m_model->index(item);
  if (index >= 0 && m_previewShown) {
    m_changedItems.remove(item);
    SmallHash data = rolesData(item, index);
    const QPixmap own = folderPicture(item);
    data.insert("iconPixmap",
                own.isNull() ? transformPreviewImage(image) : own);
    data.insert("supportsSequencing", own.isNull() && pages > 1);
    data.insert("hoverSequencePixmaps",
                QVariant::fromValue(QVector<QPixmap>()));
    data.insert("hoverSequenceWraparoundPoint", float(qMax(pages, 1)));
    setModelData(index, data);
    applyResolvedRoles(index, ResolveAll, item);
    m_finishedItems.insert(item);
  }
  startFolderCollages();
}

void KFileItemModelRolesUpdater::slotHoverFolderCollage(FolderCollage *job,
                                                        const QImage &image,
                                                        int pages) {
  Q_UNUSED(pages)
  m_hoverCollage = nullptr;
  const int index = m_model->index(job->folder());
  if (index < 0) {
    return;
  }
  SmallHash data = m_model->data(index);
  QVector<QPixmap> pixmaps =
      data["hoverSequencePixmaps"].value<QVector<QPixmap>>();
  if (pixmaps.size() == job->page()) {
    pixmaps.append(transformPreviewImage(image));
    data["hoverSequencePixmaps"] = QVariant::fromValue(pixmaps);
    setModelData(index, data);
  }
  loadNextHoverSequencePreview();
}

void KFileItemModelRolesUpdater::killFolderCollages() {
  qDeleteAll(m_collages);
  m_collages.clear();
  m_pendingCollages.clear();
}

void KFileItemModelRolesUpdater::startPreviewJob()
{
    m_state = PreviewJobRunning;

    if (m_pendingPreviewItems.isEmpty()) {
        // A job may have been started by the time the timer fires, which must not
        // be taken for done: losing track of it crashes when its next preview comes
        QTimer::singleShot(0, this, [this] {
            if (!m_previewJob) {
                slotPreviewJobFinished();
            }
        });
        return;
    }

    KFileItemList items = m_pendingPreviewItems;
    m_pendingPreviewItems.clear();
    requestFolderPictures(items);

    items.removeIf([this](const KFileItem &item) {
      if (!drawsFolderPreview(item)) {
        return false;
      }
      if (!m_pendingCollages.contains(item)) {
        m_pendingCollages.append(item);
      }
      // Else it would count as waiting, and be asked for over and over until
      // drawn
      m_changedItems.remove(item);
      return true;
    });
    startFolderCollages();
    if (items.isEmpty()) {
      m_state = Idle;
      return;
    }

    KIO::PreviewJob *job = new KIO::PreviewJob(items, cacheSize(), &m_enabledPlugins);
    job->setDevicePixelRatio(m_devicePixelRatio);
    if (job->uiDelegate()) {
        KJobWidgets::setWindow(job, qApp->activeWindow());
    }

    connect(job, &KIO::PreviewJob::generated, this, &KFileItemModelRolesUpdater::slotGotPreview);
    connect(job, &KIO::PreviewJob::failed, this, &KFileItemModelRolesUpdater::slotPreviewFailed);
    connect(job, &KIO::PreviewJob::finished, this, &KFileItemModelRolesUpdater::slotPreviewJobFinished);

    m_previewJob = job;
}

QPixmap KFileItemModelRolesUpdater::transformPreviewImage(const QImage &image)
{
    if (image.isNull()) {
        return QPixmap();
    }

    QImage scaledImage = image;

    if (!image.hasAlphaChannel() && m_iconSize.width() > KIconLoader::SizeSmallMedium && m_iconSize.height() > KIconLoader::SizeSmallMedium) {
        if (m_enlargeSmallPreviews) {
            KPixmapModifier::applyFrame(scaledImage, m_iconSize);
        } else {
            // Assure that small previews don't get enlarged. Instead they
            // should be shown centered within the frame.
            const QSize contentSize = KPixmapModifier::sizeInsideFrame(m_iconSize);
            const bool enlargingRequired = scaledImage.width() < contentSize.width() && scaledImage.height() < contentSize.height();
            if (enlargingRequired) {
                QSize frameSize = scaledImage.size() / scaledImage.devicePixelRatio();
                frameSize.scale(m_iconSize, Qt::KeepAspectRatio);

                QImage largeFrame(frameSize, QImage::Format_ARGB32_Premultiplied);
                largeFrame.fill(Qt::transparent);

                KPixmapModifier::applyFrame(largeFrame, frameSize);

                QPainter painter(&largeFrame);
                painter.drawImage((largeFrame.width() - scaledImage.width() / scaledImage.devicePixelRatio()) / 2,
                                  (largeFrame.height() - scaledImage.height() / scaledImage.devicePixelRatio()) / 2,
                                  scaledImage);
                painter.end();
                scaledImage = largeFrame;
            } else {
                // The image must be shrunk as it is too large to fit into
                // the available icon size
                KPixmapModifier::applyFrame(scaledImage, m_iconSize);
            }
        }
    } else {
        KPixmapModifier::scale(scaledImage, m_iconSize * m_devicePixelRatio);
        scaledImage.setDevicePixelRatio(m_devicePixelRatio);
    }

    QPixmap result = QPixmap::fromImage(scaledImage);
    result.setDevicePixelRatio(scaledImage.devicePixelRatio());
    return result;
}

QSize KFileItemModelRolesUpdater::cacheSize()
{
    // PreviewJob internally caches items always with the size of
    // 128 x 128 pixels or 256 x 256 pixels. A (slow) downscaling is done
    // by PreviewJob if a smaller size is requested. For images KFileItemModelRolesUpdater must
    // do a downscaling anyhow because of the frame, so in this case only the provided
    // cache sizes are requested.
    return (m_iconSize.width() > 128) || (m_iconSize.height() > 128) ? QSize(256, 256) : QSize(128, 128);
}

void KFileItemModelRolesUpdater::loadNextHoverSequencePreview()
{
    if (m_hoverSequenceItem.isNull() || m_hoverSequencePreviewJob || !folderPicture(m_hoverSequenceItem).isNull()) {
        return;
    }

    const int index = m_model->index(m_hoverSequenceItem);
    if (index < 0) {
        return;
    }

    // We generate the next few sequence indices in advance (buffering)
    const int maxSeqIdx = m_hoverSequenceIndex + 5;

    SmallHash data = m_model->data(index);

    if (!data.contains("hoverSequencePixmaps")) {
        // The pixmap at index 0 isn't used ("iconPixmap" will be used instead)
        data.insert("hoverSequencePixmaps", QVariant::fromValue(QVector<QPixmap>() << QPixmap()));
        setModelData(index, data);
    }

    const QVector<QPixmap> pixmaps = data["hoverSequencePixmaps"].value<QVector<QPixmap>>();

    const int loadSeqIdx = pixmaps.size();

    float wap = -1.0f;
    if (data.contains("hoverSequenceWraparoundPoint")) {
        wap = data["hoverSequenceWraparoundPoint"].toFloat();
    }
    if (wap >= 1.0f && loadSeqIdx >= static_cast<int>(wap)) {
        // Reached the wraparound point -> no more previews to load.
        return;
    }

    if (loadSeqIdx > maxSeqIdx) {
        // Wait until setHoverSequenceState() is called with a higher sequence index.
        return;
    }

    if (drawsFolderPreview(m_hoverSequenceItem)) {
      // The number of pages is known once the first one has been drawn
      if (wap >= 1.0f && !m_hoverCollage) {
        m_hoverCollage = createFolderCollage(m_hoverSequenceItem, loadSeqIdx);
        connect(m_hoverCollage, &FolderCollage::finished, this,
                &KFileItemModelRolesUpdater::slotHoverFolderCollage);
      }
      return;
    }

    KIO::PreviewJob *job = new KIO::PreviewJob({m_hoverSequenceItem}, cacheSize(), &m_enabledPlugins);
    job->setDevicePixelRatio(m_devicePixelRatio);

    job->setSequenceIndex(loadSeqIdx);
    if (job->uiDelegate()) {
        KJobWidgets::setWindow(job, qApp->activeWindow());
    }

    connect(job, &KIO::PreviewJob::generated, this, &KFileItemModelRolesUpdater::slotHoverSequenceGotPreview);
    connect(job, &KIO::PreviewJob::failed, this, &KFileItemModelRolesUpdater::slotHoverSequencePreviewFailed);
    connect(job, &KIO::PreviewJob::finished, this, &KFileItemModelRolesUpdater::slotHoverSequencePreviewJobFinished);

    m_hoverSequencePreviewJob = job;
}

void KFileItemModelRolesUpdater::killHoverSequencePreviewJob()
{
  delete m_hoverCollage;
  m_hoverCollage = nullptr;

  if (m_hoverSequencePreviewJob) {
    disconnect(m_hoverSequencePreviewJob, &KIO::PreviewJob::generated, this,
               &KFileItemModelRolesUpdater::slotHoverSequenceGotPreview);
    disconnect(m_hoverSequencePreviewJob, &KIO::PreviewJob::failed, this,
               &KFileItemModelRolesUpdater::slotHoverSequencePreviewFailed);
    disconnect(
        m_hoverSequencePreviewJob, &KIO::PreviewJob::finished, this,
        &KFileItemModelRolesUpdater::slotHoverSequencePreviewJobFinished);
    m_hoverSequencePreviewJob->kill();
    m_hoverSequencePreviewJob = nullptr;
  }
}

void KFileItemModelRolesUpdater::updateChangedItems()
{
    if (m_state == Paused) {
        return;
    }

    if (m_changedItems.isEmpty()) {
        return;
    }

    m_finishedItems -= m_changedItems;

    if (m_resolvableRoles.contains(m_model->sortRole())) {
        m_pendingSortRoleItems += m_changedItems;

        if (m_state != ResolvingSortRole) {
            // Stop the preview job if necessary, and trigger the
            // asynchronous determination of the sort role.
            killPreviewJob();
            m_state = ResolvingSortRole;
            QTimer::singleShot(0, this, &KFileItemModelRolesUpdater::resolveNextSortRole);
        }

        return;
    }

    QList<int> visibleChangedIndexes;
    QList<int> invisibleChangedIndexes;
    visibleChangedIndexes.reserve(m_changedItems.size());
    invisibleChangedIndexes.reserve(m_changedItems.size());

    auto changedItemsIt = m_changedItems.begin();
    while (changedItemsIt != m_changedItems.end()) {
        const auto &item = *changedItemsIt;
        const int index = m_model->index(item);

        if (index < 0) {
            changedItemsIt = m_changedItems.erase(changedItemsIt);
            continue;
        }
        ++changedItemsIt;

        if (index >= m_firstVisibleIndex && index <= m_lastVisibleIndex) {
            visibleChangedIndexes.append(index);
        } else {
            invisibleChangedIndexes.append(index);
        }
    }

    std::sort(visibleChangedIndexes.begin(), visibleChangedIndexes.end());

    if (m_previewShown) {
        for (int index : std::as_const(visibleChangedIndexes)) {
            m_pendingPreviewItems.append(m_model->fileItem(index));
        }

        for (int index : std::as_const(invisibleChangedIndexes)) {
            m_pendingPreviewItems.append(m_model->fileItem(index));
        }

        if (!m_previewJob) {
            startPreviewJob();
        }
    } else {
        const bool resolvingInProgress = !m_pendingIndexes.isEmpty();
        m_pendingIndexes = visibleChangedIndexes + m_pendingIndexes + invisibleChangedIndexes;
        if (!resolvingInProgress) {
            // Trigger the asynchronous resolving of the changed roles.
            m_state = ResolvingAllRoles;
            QTimer::singleShot(0, this, &KFileItemModelRolesUpdater::resolveNextPendingRoles);
        }
    }
}

void KFileItemModelRolesUpdater::setModelData(int index, const SmallHash &data)
{
    const QScopedValueRollback<bool> guard(m_applyingChangesToModel, true);
    m_model->setData(index, data);
}

void KFileItemModelRolesUpdater::applySortRole(int index)
{
    SmallHash data;
    const KFileItem item = m_model->fileItem(index);

    if (m_model->sortRole() == "size" && !item.isDir()) {
        // The listing gave the size of a file already. Nothing has to be read to sort by it.
        return;
    }

    if (m_model->sortRole() == "type") {
        if (!item.isMimeTypeKnown()) {
            item.determineMimeType();
        }

        data.insert("type", item.mimeComment());
    } else if (m_model->sortRole() == "size" && item.isLocalFile() && item.isDir()) {
        startDirectorySizeCounting(item, index);
        return;
    } else {
        // Probably the sort role is a baloo role - just determine all roles.
        data = rolesData(item, index);
    }

    setModelData(index, data);
}

void KFileItemModelRolesUpdater::applySortProgressToModel()
{
    // Inform the model about the progress of the resolved items,
    // so that it can give an indication when the sorting has been finished.
    const int resolvedCount = m_model->count() - m_pendingSortRoleItems.count();
    m_model->emitSortProgress(resolvedCount);
}

bool KFileItemModelRolesUpdater::applyResolvedRoles(int index, ResolveHint hint, const KFileItem &referenceItem)
{
    const KFileItem item = !referenceItem.isNull() && referenceItem.isMimeTypeKnown() ? referenceItem : m_model->fileItem(index);
    const bool resolveAll = (hint == ResolveAll);

    bool iconChanged = false;
    if (resolveAll && (!item.isMimeTypeKnown() || !item.isFinalIconKnown())) {
        item.determineMimeType();
        iconChanged = true;
    } else if (!m_model->data(index).contains("iconName")) {
        iconChanged = true;
    }

    if (iconChanged || resolveAll || m_clearPreviews) {
        if (index < 0) {
            return false;
        }

        SmallHash data;
        if (resolveAll) {
            data = rolesData(item, index);
        }

        const QString iconName = FolderLabels::instance()->iconName(item);
        if (!iconName.isEmpty()) {
            data.insert("iconName", iconName);
        }

        if (m_clearPreviews) {
            data.insert("iconPixmap", QPixmap());
            data.insert("hoverSequencePixmaps", QVariant::fromValue(QVector<QPixmap>()));
        }

        setModelData(index, data);
        return true;
    }

    return false;
}

void KFileItemModelRolesUpdater::startDirectorySizeCounting(const KFileItem &item, int index)
{
    if (ContentDisplaySettings::directorySizeMode() == ContentDisplaySettings::EnumDirectorySizeMode::None) {
        return;
    }

    // Set any remote files to unknown size (-1).
    if (!item.isLocalFile()) {
        resetSizeData(index, -1);
        return;
    } else {
        resetSizeData(index);
    }

    if (ContentDisplaySettings::directorySizeMode() ==
        ContentDisplaySettings::EnumDirectorySizeMode::ContentCount) {
      // fastpath no recursion necessary
      auto data = m_model->data(index);
      if (data.value("size") == -2) {
        // means job already started
        return;
      }

      auto url = item.url();
      if (!item.localPath().isEmpty()) {
        // optimization for desktop:/, trash:/
        url = QUrl::fromLocalFile(item.localPath());
      }

      data.insert("size", -2); // invalid size, -1 means size unknown

      setModelData(index, data);

      // Use KIO flags to exclude dot entries at the source to simplify
      // counting. ExcludeHidden is 0, so hidden entries are listed only when
      // IncludeHidden is set.
      KIO::ListJob::ListFlags flags =
          KIO::ListJob::ListFlag::ExcludeDotAndDotDot;
      if (m_model->showHiddenFiles()) {
        flags |= KIO::ListJob::ListFlag::IncludeHidden;
      }

      auto listJob = KIO::listDir(url, KIO::HideProgressInfo, flags);
      // A job still counting when this updater goes away is deleted with it,
      // which cancels it in the scheduler and frees its UI delegate. A job that
      // gets to finish deletes itself and leaves the parent on its way out.
      listJob->setParent(this);

      // Define a local counter to accumulate results for THIS specific job
      // instance. Using a shared pointer allows the lambda batches to share and
      // update the same state.
      auto totalCount = std::make_shared<int>(0);

      QObject::connect(
          listJob, &KIO::ListJob::entries, this,
          [this, item, totalCount, model = QPointer<KFileItemModel>(m_model)](
              const KJob *job, const KIO::UDSEntryList &list) {
            Q_UNUSED(job)
            if (!model) {
              return;
            }
            int index = m_model->index(item);
            if (index < 0) {
              return;
            }

            // Accumulate entries for this batch into our job-specific counter
            if (!m_model->showDirectoriesOnly()) {
              *totalCount += list.size();
            } else {
              for (const KIO::UDSEntry &entry : list) {
                if (entry.isDir()) {
                  (*totalCount)++;
                }
              }
            }

            const int entryCount = *totalCount;
            auto data = m_model->data(index);
            int origCount = data.value("count").toInt();

            SmallHash newData;
            QVariant expandable = data.value("isExpandable");
            if (expandable.isNull() ||
                expandable.toBool() != (entryCount > 0)) {
              // if expandable has changed
              newData.insert("isExpandable", entryCount > 0);
            }

            if (origCount != entryCount) {
              newData.insert("count", entryCount);
            }

            if (!newData.isEmpty()) {
              setModelData(index, newData);
            }
          });
      return;
    }

    // Tell m_directoryContentsCounter that we want to count the items
    // inside the directory. The result will be received in slotDirectoryContentsCountReceived.
    const QString path = item.localPath();
    const auto priority = index >= m_firstVisibleIndex && index <= m_lastVisibleIndex ? KDirectoryContentsCounter::PathCountPriority::High
                                                                                      : KDirectoryContentsCounter::PathCountPriority::Normal;

    m_directoryContentsCounter->scanDirectory(path, priority);
}

SmallHash KFileItemModelRolesUpdater::rolesData(const KFileItem &item, int index)
{
    SmallHash data;

    const bool getSizeRole = m_roles.contains("size");
    const bool getIsExpandableRole = m_roles.contains("isExpandable");

    if ((getSizeRole || getIsExpandableRole) && item.isDir()) {
        startDirectorySizeCounting(item, index);
    }

    if (m_roles.contains("extension")) {
        // TODO KF6 use KFileItem::suffix 464722
        data.insert("extension", QFileInfo(item.name()).suffix());
    }

    if (m_roles.contains("type")) {
        data.insert("type", item.mimeComment());
    }

#ifndef Q_OS_WIN
    if (!m_sharesWatched && item.isDir() && !item.localPath().isEmpty()) {
        m_sharesWatched = true;
        connect(KSambaShare::instance(), &KSambaShare::changed, this, &KFileItemModelRolesUpdater::slotSharesChanged);
    }
#endif
    const QStringList overlays = itemOverlays(item);
    if (!overlays.isEmpty()) {
        data.insert("iconOverlays", overlays);
    }

#if HAVE_BALOO
    if (m_balooFileMonitor) {
        m_balooFileMonitor->addFile(item.localPath());
        applyChangedBalooRolesForItem(item);
    } else if (readsMediaDetails(item)) {
        applyChangedBalooRolesForItem(item);
    }
#endif
    return data;
}

void KFileItemModelRolesUpdater::slotOverlaysChanged(const QUrl &url, const QStringList &)
{
    const KFileItem item = m_model->fileItem(url);
    if (item.isNull()) {
        return;
    }
    const int index = m_model->index(item);
    SmallHash data = m_model->data(index);
    data.insert("iconOverlays", itemOverlays(item));
    m_model->setData(index, data);
}

void KFileItemModelRolesUpdater::slotSharesChanged()
{
    for (int index = 0; index < m_model->count(); ++index) {
        const KFileItem item = m_model->fileItem(index);
        if (!item.isDir() || item.localPath().isEmpty()) {
            continue;
        }
        SmallHash data = m_model->data(index);
        const QStringList overlays = itemOverlays(item);
        if (data.value("iconOverlays").toStringList() == overlays) {
            continue;
        }
        data.insert("iconOverlays", overlays);
        setModelData(index, data);
    }
}

QStringList KFileItemModelRolesUpdater::itemOverlays(const KFileItem &item) const
{
    QStringList overlays = item.overlays();
    for (KOverlayIconPlugin *it : std::as_const(m_overlayIconsPlugin)) {
        overlays.append(it->getOverlays(item.url()));
    }
    return overlays;
}

void KFileItemModelRolesUpdater::updateAllPreviews()
{
    if (m_state == Paused) {
        m_previewChangedDuringPausing = true;
    } else {
        m_finishedItems.clear();
        startUpdating();
    }
}

void KFileItemModelRolesUpdater::killPreviewJob()
{
  // Those not drawn yet are asked for again like the others
  killFolderCollages();

  if (m_previewJob) {
    disconnect(m_previewJob, &KIO::PreviewJob::generated, this,
               &KFileItemModelRolesUpdater::slotGotPreview);
    disconnect(m_previewJob, &KIO::PreviewJob::failed, this,
               &KFileItemModelRolesUpdater::slotPreviewFailed);
    disconnect(m_previewJob, &KIO::PreviewJob::finished, this,
               &KFileItemModelRolesUpdater::slotPreviewJobFinished);
    m_previewJob->kill();
    m_previewJob = nullptr;
    m_pendingPreviewItems.clear();
  }
}

QList<int> KFileItemModelRolesUpdater::indexesToResolve() const
{
    const int count = m_model->count();

    QList<int> result;
    result.reserve(qMin(count, (m_lastVisibleIndex - m_firstVisibleIndex + 1) + ResolveAllItemsLimit + (2 * m_maximumVisibleItems)));

    // Add visible items.
    // Resolve files first, their previews are quicker.
    QList<int> visibleDirs;
    for (int i = m_firstVisibleIndex; i <= m_lastVisibleIndex; ++i) {
        const KFileItem item = m_model->fileItem(i);
        if (item.isDir()) {
            visibleDirs.append(i);
        } else {
            result.append(i);
        }
    }

    result.append(visibleDirs);

    // We need a reasonable upper limit for number of items to resolve after
    // and before the visible range. m_maximumVisibleItems can be quite large
    // when using Compact View.
    const int readAheadItems = qMin(ReadAheadPages * m_maximumVisibleItems, ResolveAllItemsLimit / 2);

    // Add items after the visible range.
    const int endExtendedVisibleRange = qMin(m_lastVisibleIndex + readAheadItems, count - 1);
    for (int i = m_lastVisibleIndex + 1; i <= endExtendedVisibleRange; ++i) {
        result.append(i);
    }

    // Add items before the visible range in reverse order.
    const int beginExtendedVisibleRange = qMax(0, m_firstVisibleIndex - readAheadItems);
    for (int i = m_firstVisibleIndex - 1; i >= beginExtendedVisibleRange; --i) {
        result.append(i);
    }

    // Add items on the last page.
    const int beginLastPage = qMax(endExtendedVisibleRange + 1, count - m_maximumVisibleItems);
    for (int i = beginLastPage; i < count; ++i) {
        result.append(i);
    }

    // Add items on the first page.
    const int endFirstPage = qMin(beginExtendedVisibleRange, m_maximumVisibleItems);
    for (int i = 0; i < endFirstPage; ++i) {
        result.append(i);
    }

    // Continue adding items until ResolveAllItemsLimit is reached.
    int remainingItems = ResolveAllItemsLimit - result.count();

    for (int i = endExtendedVisibleRange + 1; i < beginLastPage && remainingItems > 0; ++i) {
        result.append(i);
        --remainingItems;
    }

    for (int i = beginExtendedVisibleRange - 1; i >= endFirstPage && remainingItems > 0; --i) {
        result.append(i);
        --remainingItems;
    }

    return result;
}

void KFileItemModelRolesUpdater::trimHoverSequenceLoadedItems()
{
    static const size_t maxLoadedItems = 20;

    size_t loadedItems = m_hoverSequenceLoadedItems.size();
    while (loadedItems > maxLoadedItems) {
        const KFileItem item = m_hoverSequenceLoadedItems.front();

        m_hoverSequenceLoadedItems.pop_front();
        loadedItems--;

        const int index = m_model->index(item);
        if (index >= 0) {
            SmallHash data = m_model->data(index);
            data["hoverSequencePixmaps"] = QVariant::fromValue(QVector<QPixmap>() << QPixmap());
            m_model->setData(index, data);
        }
    }
}

void KFileItemModelRolesUpdater::resetSizeData(const int index, const int size)
{
    auto data = m_model->data(index);
    data.insert("size", size);
    setModelData(index, data);
}

void KFileItemModelRolesUpdater::recountDirectoryItems(const QSet<QUrl> &directories)
{
    for (const auto &dir : directories) {
        auto index = m_model->index(dir);
        if (index < 0) {
            continue;
        }
        auto item = m_model->fileItem(index);
        if (item.isDir()) {
            startDirectorySizeCounting(item, index);
        }
    }
}

#include "moc_kfileitemmodelrolesupdater.cpp"
