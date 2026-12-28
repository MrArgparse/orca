/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "operationslog.h"

#include <QFile>

#include <KConfig>

#include <KConfigGroup>
#include <KIO/CopyJob>
#include <KIO/FileUndoManager>
#include <KIO/RestoreJob>
#include <KJobWidgets>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QDir>
#include <QEventLoopLocker>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUuid>
#include <QWidget>

#include <algorithm>
#include <memory>

namespace
{
/** More than this and an entry says what happened but cannot be taken back. */
constexpr int MaximumItems = 10000;

QString logPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/orca-files/operations.json");
}

bool present(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

QString shortFolder(const QUrl &url)
{
    const QUrl folder = url.adjusted(QUrl::RemoveFilename | QUrl::StripTrailingSlash);
    if (folder.scheme() == QLatin1String("trash")) {
        return i18nc("@info", "Trash");
    }
    const QStringList parts = folder.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    return parts.isEmpty() ? QStringLiteral("/") : parts.mid(qMax<qsizetype>(0, parts.size() - 2)).join(QLatin1Char('/'));
}

QString nameOf(const QUrl &url)
{
    return url.adjusted(QUrl::StripTrailingSlash).fileName();
}

QJsonObject toJson(const Operation &operation)
{
    QJsonArray items;
    for (const Operation::Item &item : operation.items) {
        items.append(
            QJsonArray{item.from.toString(QUrl::FullyEncoded), item.to.toString(QUrl::FullyEncoded), item.folder, item.whole, item.size, item.modified});
    }
    QJsonArray sources;
    for (const QUrl &url : operation.sources.mid(0, 20)) {
        sources.append(url.toString(QUrl::FullyEncoded));
    }
    return {{QStringLiteral("id"), operation.id},
            {QStringLiteral("time"), operation.time.toString(Qt::ISODate)},
            {QStringLiteral("type"), int(operation.type)},
            {QStringLiteral("items"), items},
            {QStringLiteral("sources"), sources},
            {QStringLiteral("picked"), int(operation.sources.size())},
            {QStringLiteral("files"), operation.files},
            {QStringLiteral("complete"), operation.complete},
            {QStringLiteral("undone"), operation.undone}};
}

Operation fromJson(const QJsonObject &object)
{
    Operation operation;
    operation.id = object.value(QLatin1String("id")).toString();
    operation.time = QDateTime::fromString(object.value(QLatin1String("time")).toString(), Qt::ISODate);
    operation.type = Operation::Type(object.value(QLatin1String("type")).toInt());
    const QJsonArray items = object.value(QLatin1String("items")).toArray();
    for (const QJsonValue &value : items) {
        const QJsonArray a = value.toArray();
        operation.items.append(
            {QUrl(a.at(0).toString()), QUrl(a.at(1).toString()), a.at(2).toBool(), a.at(3).toBool(), a.at(4).toInteger(-1), a.at(5).toInteger(-1)});
    }
    const QJsonArray sources = object.value(QLatin1String("sources")).toArray();
    for (const QJsonValue &value : sources) {
        operation.sources.append(QUrl(value.toString()));
    }
    // The count matters more than the names past the first ones
    while (operation.sources.size() < object.value(QLatin1String("picked")).toInt()) {
        operation.sources.append(operation.sources.value(0));
    }
    operation.files = object.value(QLatin1String("files")).toInt();
    operation.complete = object.value(QLatin1String("complete")).toBool(true);
    operation.undone = object.value(QLatin1String("undone")).toBool();
    return operation;
}

QList<Operation> readLog()
{
    QList<Operation> operations;
    QFile file(logPath());
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonArray array = QJsonDocument::fromJson(file.readAll()).array();
        for (const QJsonValue &value : array) {
            operations.append(fromJson(value.toObject()));
        }
    }
    return operations;
}

/** Reads, changes and writes the log while the other windows keep off it. */
void changeLog(const std::function<void(QList<Operation> &)> &change)
{
    QDir().mkpath(QFileInfo(logPath()).path());
    QLockFile lock(logPath() + QStringLiteral(".lock"));
    lock.tryLock(3000);
    QList<Operation> operations = readLog();
    change(operations);
    QSaveFile file(logPath());
    if (file.open(QIODevice::WriteOnly)) {
        QJsonArray array;
        for (const Operation &operation : std::as_const(operations)) {
            array.append(toJson(operation));
        }
        file.write(QJsonDocument(array).toJson(QJsonDocument::Compact));
        file.commit();
    }
}
}

QString Operation::title() const
{
    const bool single = sources.size() == 1;
    const QString name = single ? nameOf(sources.first()) : QString();
    // "“photos” (340 files)" for a folder, "12 files" or one name otherwise
    const bool folder = single && std::any_of(items.begin(), items.end(), [this](const Item &item) {
                            return item.folder && item.from.matches(sources.first(), QUrl::StripTrailingSlash);
                        });
    QString what;
    if (folder && files > 0) {
        what = i18ncp("@info", "“%2” (%1 file)", "“%2” (%1 files)", files, name);
    } else if (single) {
        what = i18nc("@info", "“%1”", name);
    } else {
        const bool anyFolder = std::any_of(items.begin(), items.end(), [](const Item &item) {
            return item.folder;
        });
        what = anyFolder || type == Trash ? i18ncp("@info", "%1 item", "%1 items", sources.size()) : i18ncp("@info", "%1 file", "%1 files", sources.size());
    }
    switch (type) {
    case Copy:
        return i18nc("@info", "Copied %1", what);
    case Move:
        return i18nc("@info", "Moved %1", what);
    case Rename:
        if (items.size() == 1) {
            return i18nc("@info", "Renamed “%1” to “%2”", nameOf(items.first().from), nameOf(items.first().to));
        }
        return i18ncp("@info", "Renamed %1 item", "Renamed %1 items", items.size());
    case Trash:
        return i18nc("@info", "Moved %1 to Trash", what);
    case Link:
        return i18nc("@info", "Linked %1", what);
    case CreateFolders:
        return single ? i18nc("@info", "Created folder %1", what) : i18ncp("@info", "Created %1 folder", "Created %1 folders", sources.size());
    case CreateFile:
        return i18nc("@info", "Created %1", what);
    case Delete:
        return i18nc("@info", "Permanently deleted %1", what);
    }
    return QString();
}

QString Operation::where() const
{
    const QUrl source = sources.value(0);
    if ((type == Copy || type == Move || type == Link) && !items.isEmpty()) {
        // The folder the first picked thing went into
        QUrl target = items.first().to;
        for (const Item &item : items) {
            if (item.from.matches(source, QUrl::StripTrailingSlash)) {
                target = item.to;
                break;
            }
        }
        return i18nc("@info from → to", "%1 → %2", shortFolder(source), shortFolder(target));
    }
    return shortFolder(source);
}

bool Operation::undoable() const
{
    if (type == Delete || !complete || items.isEmpty()) {
        return false;
    }
    // Only what can be looked at first, which is local files and mounted shares
    return std::all_of(items.begin(), items.end(), [this](const Item &item) {
        if (type == Trash) {
            return item.from.isLocalFile() && item.to.scheme() == QLatin1String("trash");
        }
        return item.to.isLocalFile() && (type == CreateFolders || type == CreateFile || type == Link || item.from.isLocalFile());
    });
}

namespace
{
/**
 * Whether the files are as they were before @p operation (@p back), or as it left them. An
 * operation of which only a part is either counts as neither.
 */
bool standsAt(const Operation &operation, bool back)
{
    if (!operation.undoable()) {
        return false;
    }
    const bool anyFile = std::any_of(operation.items.cbegin(), operation.items.cend(), [](const Operation::Item &item) {
        return !item.folder;
    });
    return std::all_of(operation.items.cbegin(), operation.items.cend(), [&](const Operation::Item &item) {
        // The folders of a merged tree say nothing, the files in them do
        const bool telling = item.whole || !item.folder || !anyFile;
        if (!telling) {
            return true;
        }
        if (operation.type == Operation::Trash) {
            return present(item.from.toLocalFile()) == back;
        }
        const bool there = present(item.to.toLocalFile());
        if (operation.type == Operation::Move || operation.type == Operation::Rename) {
            const bool home = present(item.from.toLocalFile());
            // a change of only upper and lower case on a share is at both names
            const bool both = there && home && QFileInfo(item.from.toLocalFile()).canonicalFilePath() == QFileInfo(item.to.toLocalFile()).canonicalFilePath();
            return !both && home == back && there != back;
        }
        return there != back;
    });
}

/** Size and time of what is at each target now, to tell later whether it has changed. */
void stamp(Operation &operation)
{
    for (Operation::Item &item : operation.items) {
        if (item.to.isLocalFile()) {
            const QFileInfo info(item.to.toLocalFile());
            if (info.exists()) {
                item.size = info.size();
                item.modified = info.lastModified().toMSecsSinceEpoch();
            }
        }
    }
}
}

OperationsLog &OperationsLog::instance()
{
    static OperationsLog *log = new OperationsLog;
    return *log;
}

OperationsLog::OperationsLog()
    : QObject(nullptr)
{
}

QList<Operation> OperationsLog::entries() const
{
    return readLog().mid(0, limit());
}

int OperationsLog::limit() const
{
    KSharedConfig::openConfig()->reparseConfiguration();
    return qBound(1, KSharedConfig::openConfig()->group(QStringLiteral("OperationsLog")).readEntry("Keep", 50), MaximumEntries);
}

void OperationsLog::setLimit(int limit)
{
    KConfigGroup group = KSharedConfig::openConfig()->group(QStringLiteral("OperationsLog"));
    group.writeEntry("Keep", qBound(1, limit, MaximumEntries));
    group.sync();
    const int keep = this->limit();
    changeLog([keep](QList<Operation> &operations) {
        if (operations.size() > keep) {
            operations.resize(keep);
        }
    });
    Q_EMIT changed();
}

void OperationsLog::clear()
{
    changeLog([](QList<Operation> &operations) {
        operations.clear();
    });
    Q_EMIT changed();
}

void OperationsLog::write(const Operation &operation)
{
    const int keep = limit();
    changeLog([&](QList<Operation> &operations) {
        operations.prepend(operation);
        if (operations.size() > keep) {
            operations.resize(keep);
        }
    });
    Q_EMIT changed();
}

void OperationsLog::add(Operation operation, const QList<QUrl> &now)
{
    operation.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    operation.time = QDateTime::currentDateTime();
    if (operation.files == 0) {
        operation.files = std::count_if(operation.items.begin(), operation.items.end(), [](const Operation::Item &item) {
            return !item.folder;
        });
    }
    if (operation.items.size() > MaximumItems) {
        operation.complete = false;
        operation.items.resize(MaximumItems);
    }
    // A quit in the middle of this must not lose the entry
    auto lock = std::make_shared<QEventLoopLocker>();
    QThreadPool *pool = QThreadPool::globalInstance();
    if (!now.isEmpty()) {
        // The entries of one batch of renames have to be written in the order they were added
        static QThreadPool *inOrder = [this] {
            auto one = new QThreadPool(this);
            one->setMaxThreadCount(1);
            return one;
        }();
        pool = inOrder;
    }
    pool->start([this, operation, now, lock]() mutable {
        for (int i = 0; i < operation.items.size(); ++i) {
            Operation::Item &item = operation.items[i];
            const QUrl at = now.value(i, item.to);
            if (!at.isLocalFile()) {
                continue;
            }
            const QFileInfo info(at.toLocalFile());
            const bool wasFolder = item.folder;
            item.folder = info.isDir() && !info.isSymLink();
            if (item.folder && !wasFolder) {
                --operation.files; // moved in one piece, so it was counted as a file
            }
            if (info.exists()) {
                item.size = info.size();
                item.modified = info.lastModified().toMSecsSinceEpoch();
            }
        }
        // A deletion which was called off, or stopped, must not be listed as done
        if (operation.type == Operation::Delete && std::all_of(operation.items.cbegin(), operation.items.cend(), [](const Operation::Item &item) {
                return item.from.isLocalFile() && present(item.from.toLocalFile());
            })) {
            return;
        }
        QMetaObject::invokeMethod(
            this,
            [this, operation, lock] {
                write(operation);
            },
            Qt::QueuedConnection);
    });
}

void OperationsLog::watch(KJob *job)
{
    auto copy = qobject_cast<KIO::CopyJob *>(job);
    if (!copy) {
        return;
    }
    auto operation = std::make_shared<Operation>();
    operation->sources = copy->srcUrls();
    connect(copy, &KIO::CopyJob::copyingDone, this, [operation](KIO::Job *, const QUrl &from, const QUrl &to, const QDateTime &, bool folder, bool renamed) {
        // One past the limit, so that add() sees there was more
        if (operation->items.size() <= MaximumItems) {
            operation->items.append({from, to, folder, renamed, -1, -1});
        }
        operation->files += !folder;
    });
    connect(copy, &KIO::CopyJob::copyingLinkDone, this, [operation](KIO::Job *, const QUrl &from, const QString &, const QUrl &to) {
        if (operation->items.size() <= MaximumItems) {
            operation->items.append({from, to, false, false, -1, -1});
        }
        operation->files += 1;
    });
    connect(copy, &KJob::result, this, [this, operation, copy] {
        // An undo is not itself an operation to be listed
        if (copy->property("orcaUndo").toBool() || operation->items.isEmpty()) {
            return;
        }
        const QUrl destination = copy->destUrl();
        if (destination.scheme() == QLatin1String("trash")) {
            operation->type = Operation::Trash;
            for (Operation::Item &item : operation->items) {
                const QUrl trashed(copy->queryMetaData(QStringLiteral("trashURL-") + item.from.path()));
                if (trashed.isValid()) {
                    item.to = trashed;
                }
            }
        } else if (copy->operationMode() == KIO::CopyJob::Link) {
            operation->type = Operation::Link;
        } else if (copy->operationMode() == KIO::CopyJob::Move) {
            const QList<QUrl> sources = operation->sources;
            const bool renaming = sources.size() == 1 && operation->items.size() == 1
                && sources.first().adjusted(QUrl::RemoveFilename).matches(operation->items.first().to.adjusted(QUrl::RemoveFilename), QUrl::StripTrailingSlash);
            operation->type = renaming ? Operation::Rename : Operation::Move;
        } else {
            operation->type = Operation::Copy;
        }
        add(*operation);
    });
}

bool OperationsLog::removeLookFile(const QString &folder,
                                   const QSet<QString> &emptied) {
  QStringList entries = QDir(folder).entryList(
      QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
  entries.removeIf([&](const QString &name) {
    return emptied.contains(folder + QLatin1Char('/') + name);
  });
  if (entries != QStringList{QStringLiteral(".directory")}) {
    return false;
  }
  const QString file = folder + QLatin1String("/.directory");
  {
    const KConfig config(file, KConfig::SimpleConfig);
    if (config.groupList() != QStringList{QStringLiteral("Desktop Entry")} ||
        config.group(QStringLiteral("Desktop Entry")).keyList() !=
            QStringList{QStringLiteral("Icon")}) {
      return false;
    }
  }
  return QFile::remove(file);
}

void OperationsLog::addCreated(Operation::Type type, const QList<QUrl> &urls)
{
    Operation operation;
    operation.type = type;
    operation.sources = urls;
    for (const QUrl &url : urls) {
        operation.items.append({url, url, type == Operation::CreateFolders, false, -1, -1});
    }
    if (!urls.isEmpty()) {
        add(operation);
    }
}

void OperationsLog::addRenamed(const QList<QUrl> &from, const QList<QUrl> &to, const QList<QUrl> &now)
{
    Operation operation;
    operation.type = Operation::Rename;
    QList<QUrl> at;
    for (int i = 0; i < from.size() && i < to.size(); ++i) {
        if (from.at(i) != to.at(i)) {
            operation.sources.append(from.at(i));
            operation.items.append({from.at(i), to.at(i), false, true, -1, -1});
            at.append(now.value(i, to.at(i)));
        }
    }
    if (!operation.items.isEmpty()) {
        add(operation, at);
    }
}

void OperationsLog::addDeleted(const QList<QUrl> &urls)
{
    Operation operation;
    operation.type = Operation::Delete;
    operation.sources = urls;
    for (const QUrl &url : urls) {
        operation.items.append({url, QUrl(), false, false, -1, -1});
    }
    if (!urls.isEmpty()) {
        add(operation);
    }
}

QString OperationsLog::whyNot(const Operation &operation)
{
    if (operation.undone) {
        return i18nc("@info", "Undone");
    }
    if (!operation.undoable()) {
        return i18nc("@info", "Can’t undo");
    }
    const QString changed = i18nc("@info", "Changed since");
    const bool movesBack = operation.type == Operation::Move || operation.type == Operation::Rename;
    for (const Operation::Item &item : operation.items) {
        if (operation.type == Operation::Trash) {
            // It has to be free where it goes back to
            if (present(item.from.toLocalFile())) {
                return changed;
            }
            continue;
        }
        const QFileInfo info(item.to.toLocalFile());
        if (!present(info.filePath())) {
            return changed;
        }
        // A folder's time changes with anything done inside it, which loses nothing
        if (!item.folder && operation.type != Operation::Link && (info.size() != item.size || info.lastModified().toMSecsSinceEpoch() != item.modified)) {
            return changed;
        }
        if (movesBack && (!item.folder || item.whole)
            && present(item.from.toLocalFile())
            // a change of only upper and lower case on a share which does not tell them apart
            && QFileInfo(item.from.toLocalFile()).canonicalFilePath() != info.canonicalFilePath()) {
            return changed;
        }
        // Removing a copy must never remove the only one
        if (operation.type == Operation::Copy && !present(item.from.toLocalFile())) {
            return changed;
        }
        if (operation.type == Operation::Link && !info.isSymLink()) {
            return changed;
        }
    }
    return QString();
}

void OperationsLog::undo(const Operation &operation, QWidget *window, const std::function<void(const QString &)> &done)
{
    // Looking at the files and removing them can take long on a share, so not in the window's thread
    auto lock = std::make_shared<QEventLoopLocker>();
    QThreadPool::globalInstance()->start([this, operation, window = QPointer<QWidget>(window), done, lock] {
        QString error = whyNot(operation);
        const bool allowed = error.isEmpty();
        const bool movesBack = operation.type == Operation::Move || operation.type == Operation::Rename;

        // Folders, the deepest first, for taking away what is left empty
        QStringList folders;
        for (const Operation::Item &item : operation.items) {
            if (item.folder && !item.whole) {
                folders.append(item.to.toLocalFile());
            }
        }
        std::sort(folders.begin(), folders.end(), [](const QString &a, const QString &b) {
            return a.size() > b.size();
        });

        if (allowed && movesBack) {
            // The folders it all came from have to be there first
            for (const Operation::Item &item : operation.items) {
                if (item.folder && !item.whole) {
                    QDir().mkpath(item.from.toLocalFile());
                }
            }
        } else if (allowed && operation.type != Operation::Trash) {
            // What was made is taken away: files which are as they were left, folders which are empty
            for (const Operation::Item &item : operation.items) {
                if (!item.folder && !QFile::remove(item.to.toLocalFile())) {
                    error = i18nc("@info", "Could not remove %1", item.to.toLocalFile());
                }
            }
            for (const QString &folder : std::as_const(folders)) {
              // An icon or color alone does not make a folder one with
              // something in it
              if (!QDir().rmdir(folder) &&
                  !(removeLookFile(folder) && QDir().rmdir(folder)) &&
                  error.isEmpty()) {
                error = i18nc("@info", "%1 was left because it is not empty",
                              folder);
              }
            }
        }

        QMetaObject::invokeMethod(
            this,
            [this, operation, window, done, lock, error, allowed, movesBack, folders] {
                const auto finish = [this, id = operation.id, done](const QString &error) {
                    if (error.isEmpty()) {
                        changeLog([&id](QList<Operation> &operations) {
                            for (Operation &other : operations) {
                                if (other.id == id) {
                                    other.undone = true;
                                }
                            }
                        });
                        Q_EMIT changed();
                    }
                    done(error);
                };
                if (allowed && operation.type == Operation::Trash) {
                    restore(operation, window, finish);
                } else if (allowed && movesBack) {
                    moveBack(operation, window, folders, finish);
                } else {
                    finish(error);
                }
            },
            Qt::QueuedConnection);
    });
}

void OperationsLog::followKeyUndo(bool redo, const std::function<void()> &run)
{
    auto manager = KIO::FileUndoManager::self();
    if (redo ? !manager->isRedoAvailable() : !manager->isUndoAvailable()) {
        run();
        return;
    }

    // First what an undo could take back, or a redo bring back
    auto started = std::make_shared<bool>(false);
    const auto start = [this, redo, run, manager, started](const QStringList &candidates) {
        if (std::exchange(*started, true)) {
            return;
        }
        if (!candidates.isEmpty()) {
            connect(
                manager,
                &KIO::FileUndoManager::undoJobFinished,
                this,
                [this, redo, candidates] {
                    noteKeyUndo(redo, candidates);
                },
                Qt::SingleShotConnection);
        }
        run();
    };
    auto lock = std::make_shared<QEventLoopLocker>();
    QThreadPool::globalInstance()->start([this, redo, start, lock, operations = entries()] {
        QStringList candidates;
        for (const Operation &operation : operations) {
            if (operation.undone == redo && !standsAt(operation, !redo)) {
                candidates.append(operation.id);
            }
        }
        QMetaObject::invokeMethod(
            this,
            [start, candidates, lock] {
                start(candidates);
            },
            Qt::QueuedConnection);
    });
    // A share which does not answer must not hold Ctrl+Z back; the list is then left as it is
    QTimer::singleShot(1000, this, [start] {
        start({});
    });
}

void OperationsLog::noteKeyUndo(bool redo, const QStringList &candidates)
{
    auto lock = std::make_shared<QEventLoopLocker>();
    QThreadPool::globalInstance()->start([this, redo, candidates, lock, operations = entries()] {
        QList<Operation> turned;
        for (Operation operation : operations) {
            // What was not there before, and is now
            if (candidates.contains(operation.id) && standsAt(operation, !redo)) {
                operation.undone = !redo;
                turned.append(operation);
            }
        }
        // One key press is one operation. Where a name was used twice, an older entry can look
        // the same: undo goes from the newest, redo from the oldest.
        if (turned.size() > 1) {
            turned = {redo ? turned.last() : turned.first()};
        }
        if (redo && !turned.isEmpty()) {
            stamp(turned.first());
        }
        QMetaObject::invokeMethod(
            this,
            [this, turned, lock] {
                if (turned.isEmpty()) {
                    return;
                }
                changeLog([&turned](QList<Operation> &operations) {
                    for (Operation &operation : operations) {
                        for (const Operation &other : turned) {
                            if (other.id == operation.id) {
                                operation.undone = other.undone;
                                operation.items = other.items;
                            }
                        }
                    }
                });
                Q_EMIT changed();
            },
            Qt::QueuedConnection);
    });
}

void OperationsLog::restore(const Operation &operation, QWidget *window, const std::function<void(const QString &)> &finish)
{
    QList<QUrl> trashed;
    for (const Operation::Item &item : operation.items) {
        trashed.append(item.to);
    }
    KIO::RestoreJob *job = KIO::restoreFromTrash(trashed);
    KJobWidgets::setWindow(job, window);
    connect(job, &KJob::result, this, [finish](KJob *job) {
        finish(job->error() ? job->errorString() : QString());
    });
}

void OperationsLog::moveBack(const Operation &operation, QWidget *window, const QStringList &folders, const std::function<void(const QString &)> &finish)
{
    // Those keeping their names go together, one job to a folder
    QMap<QUrl, QList<QUrl>> together;
    QList<std::pair<QUrl, QUrl>> alone;
    for (const Operation::Item &item : operation.items) {
        if (item.folder && !item.whole) {
            continue;
        }
        if (nameOf(item.from) == nameOf(item.to)) {
            together[item.from.adjusted(QUrl::RemoveFilename | QUrl::StripTrailingSlash)].append(item.to);
        } else {
            alone.append({item.to, item.from});
        }
    }

    auto left = std::make_shared<int>(together.size() + alone.size());
    auto error = std::make_shared<QString>();
    const auto ended = [left, error, folders, finish] {
        if (--*left > 0) {
            return;
        }
        for (const QString &folder : folders) {
            QDir().rmdir(folder); // only goes if nothing else is in it
        }
        finish(*error);
    };
    const auto follow = [this, window, ended, error](KIO::CopyJob *job) {
        job->setProperty("orcaUndo", true);
        KJobWidgets::setWindow(job, window);
        connect(job, &KJob::result, this, [ended, error](KJob *job) {
            if (job->error()) {
                *error = job->errorString();
            }
            ended();
        });
    };
    if (*left == 0) {
        *left = 1;
        ended();
        return;
    }
    for (auto it = together.constBegin(); it != together.constEnd(); ++it) {
        follow(KIO::move(it.value(), it.key()));
    }
    for (const auto &[from, to] : std::as_const(alone)) {
        follow(KIO::moveAs(from, to));
    }
}

#include "moc_operationslog.cpp"
