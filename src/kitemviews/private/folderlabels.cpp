/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "folderlabels.h"

#include <KConfig>
#include <KConfigGroup>
#include <KDirNotify>
#include <KFileItem>
#include <KIO/Global>

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

FolderLabels *FolderLabels::instance()
{
    static FolderLabels *s_instance = new FolderLabels;
    return s_instance;
}

QStringList FolderLabels::colors()
{
    static const QStringList list = QStringLiteral("red orange yellow green cyan blue violet magenta brown grey black").split(QLatin1Char(' '));
    return list;
}

QStringList FolderLabels::statuses()
{
    static const QStringList list = QStringLiteral("pinned important flagged checked").split(QLatin1Char(' '));
    return list;
}

QString FolderLabels::displayName(const QString &id)
{
    return id.isEmpty() ? id : id.at(0).toUpper() + id.mid(1);
}

QString FolderLabels::decorationIcon(const QString &id)
{
    if (id == QLatin1String("pinned")) {
        return QStringLiteral("window-pin");
    } else if (id == QLatin1String("important")) {
        return QStringLiteral("emblem-important");
    } else if (id == QLatin1String("flagged")) {
        return QStringLiteral("flag-red");
    } else if (id == QLatin1String("checked")) {
        return QStringLiteral("emblem-success");
    }
    return QLatin1String("orca-folder-") + id; // Orca's own shades, built in
}

QString FolderLabels::iconNameForUrl(const QUrl &url) const
{
    if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isDir()) {
        return iconName(KFileItem(url));
    }
    return KIO::iconNameForUrl(url);
}

FolderLabels::FolderLabels()
    : QObject(QCoreApplication::instance())
    , m_file(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QLatin1String("/orca-files/folder-labels.json"))
    , m_watcher(new QFileSystemWatcher(this))
{
    const QString dir = QFileInfo(m_file).absolutePath();
    QDir().mkpath(dir);
    load();
    // The file is replaced on every save, so watch its directory to see other windows' changes.
    m_watcher->addPath(dir);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &FolderLabels::load);

    // Labels follow folders that are renamed or moved with Dolphin and other KDE programs.
    auto notify = new org::kde::KDirNotify(QString(), QString(), QDBusConnection::sessionBus(), this);
    const auto follow = [this](const QString &from, const QString &to) {
        moved(QUrl(from), QUrl(to));
    };
    connect(notify, &org::kde::KDirNotify::FileRenamed, this, follow);
    connect(notify, &org::kde::KDirNotify::FileMoved, this, follow);
    connect(notify, &org::kde::KDirNotify::FilesRemoved, this, &FolderLabels::removed);
}

QString FolderLabels::key(const QUrl &url)
{
    const QUrl clean = url.adjusted(QUrl::StripTrailingSlash | QUrl::NormalizePathSegments);
    return clean.isLocalFile() ? clean.toLocalFile() : clean.toString();
}

QUrl FolderLabels::urlForKey(const QString &key)
{
    return key.startsWith(QLatin1Char('/')) ? QUrl::fromLocalFile(key) : QUrl(key);
}

void FolderLabels::load()
{
    QHash<QString, Label> labels;
    QFile file(m_file);
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it = root.begin(); it != root.end(); ++it) {
            const QJsonObject entry = it.value().toObject();
            labels.insert(it.key(), Label{entry.value(QLatin1String("color")).toString(), entry.value(QLatin1String("status")).toString()});
        }
    }
    if (labels == m_labels) {
        return;
    }

    QList<QUrl> different;
    for (auto it = labels.cbegin(); it != labels.cend(); ++it) {
        if (m_labels.value(it.key()) != it.value()) {
            different << urlForKey(it.key());
        }
    }
    for (auto it = m_labels.cbegin(); it != m_labels.cend(); ++it) {
        if (!labels.contains(it.key())) {
            different << urlForKey(it.key());
        }
    }
    m_labels = labels;
    m_pins = 0;
    for (const Label &label : std::as_const(m_labels)) {
        m_pins += label.status == QLatin1String("pinned");
    }
    Q_EMIT changed(different);
}

void FolderLabels::save()
{
    m_pins = 0;
    QJsonObject root;
    for (auto it = m_labels.cbegin(); it != m_labels.cend(); ++it) {
        QJsonObject entry;
        if (!it->color.isEmpty()) {
            entry.insert(QLatin1String("color"), it->color);
        }
        if (!it->status.isEmpty()) {
            entry.insert(QLatin1String("status"), it->status);
            m_pins += it->status == QLatin1String("pinned");
        }
        root.insert(it.key(), entry);
    }
    QSaveFile file(m_file);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson());
        file.commit();
    }
}

QString FolderLabels::color(const KFileItem &item) const
{
    if (!item.isDir()) {
        return QString();
    }
    const QString color = m_labels.value(key(item.url())).color;
    if (!color.isEmpty()) {
        return color;
    }
    // A color given before this file existed is only in .directory, where the icon name shows it.
    const QString icon = item.iconName();
    if (icon.startsWith(QLatin1String("folder-")) && colors().contains(icon.mid(7))) {
        return icon.mid(7);
    }
    return QString();
}

QString FolderLabels::status(const QUrl &url) const
{
    return m_labels.isEmpty() ? QString() : m_labels.value(key(url)).status;
}

bool FolderLabels::hasPins() const
{
    return m_pins > 0;
}

bool FolderLabels::isPinned(const QUrl &url) const
{
    return status(url) == QLatin1String("pinned");
}

QString FolderLabels::iconName(const KFileItem &item) const
{
    const QString own = color(item);
    return own.isEmpty() ? item.iconName() : decorationIcon(own);
}

/** Sets or deletes the Icon entry of \a folder's .directory file. */
static void writeDirectoryIcon(const QString &folder, const QString &icon)
{
    const QString file = folder + QLatin1String("/.directory");
    if (icon.isEmpty() && !QFileInfo::exists(file)) {
        return;
    }
    KConfig config(file, KConfig::SimpleConfig);
    KConfigGroup group = config.group(QStringLiteral("Desktop Entry"));
    if (icon.isEmpty()) {
        group.deleteEntry("Icon");
    } else {
        group.writeEntry("Icon", icon);
    }
    config.sync();
}

/** Statuses used to be shown by changing the folder's icon to one of these. */
static void removeOldStatusIcon(const QString &folder)
{
    static const QStringList old = QStringLiteral("bookmark cloud development games mail music print tar temp important").split(QLatin1Char(' '));
    if (!QFileInfo::exists(folder + QLatin1String("/.directory"))) {
        return;
    }
    for (const auto location : {QStandardPaths::MusicLocation, QStandardPaths::HomeLocation}) {
        if (QStandardPaths::writableLocation(location) == folder) {
            return; // its icon isn't a status
        }
    }
    const KConfig config(folder + QLatin1String("/.directory"), KConfig::SimpleConfig);
    const QString icon = config.group(QStringLiteral("Desktop Entry")).readEntry("Icon", QString());
    if (icon.startsWith(QLatin1String("folder-")) && old.contains(icon.mid(7))) {
        writeDirectoryIcon(folder, QString());
    }
}

void FolderLabels::setColor(const QList<QUrl> &folders, const QString &color)
{
    load();
    QStringList touched;
    for (const QUrl &url : folders) {
        const QString k = key(url);
        Label label = m_labels.value(k);
        label.color = color;
        if (label == Label{}) {
            m_labels.remove(k);
        } else {
            m_labels.insert(k, label);
        }
        if (url.isLocalFile()) {
            writeDirectoryIcon(url.toLocalFile(), color.isEmpty() ? QString() : QLatin1String("folder-") + color);
        }
        touched << url.toString();
    }
    save();
    Q_EMIT changed(folders);
    org::kde::KDirNotify::emitFilesChanged(QUrl::fromStringList(touched));
}

void FolderLabels::setStatus(const QList<QUrl> &folders, const QString &status)
{
    load();
    for (const QUrl &url : folders) {
        const QString k = key(url);
        Label label = m_labels.value(k);
        label.status = status;
        if (label == Label{}) {
            m_labels.remove(k);
        } else {
            m_labels.insert(k, label);
        }
        if (url.isLocalFile()) {
            removeOldStatusIcon(url.toLocalFile());
        }
    }
    save();
    Q_EMIT changed(folders);
    org::kde::KDirNotify::emitFilesChanged(folders);
}

void FolderLabels::moved(const QUrl &from, const QUrl &to)
{
    load();
    const QString source = key(from);
    const QString target = key(to);
    const QString inside = source + QLatin1Char('/');
    QList<std::pair<QString, QString>> renames; // the folder itself and everything labeled below it
    for (auto it = m_labels.cbegin(); it != m_labels.cend(); ++it) {
        if (it.key() == source) {
            renames.append({it.key(), target});
        } else if (it.key().startsWith(inside)) {
            renames.append({it.key(), target + it.key().mid(source.size())});
        }
    }
    if (renames.isEmpty()) {
        return;
    }
    QList<QUrl> different;
    for (const auto &[oldKey, newKey] : std::as_const(renames)) {
        m_labels.insert(newKey, m_labels.take(oldKey));
        different << urlForKey(newKey);
    }
    save();
    Q_EMIT changed(different);
}

void FolderLabels::removed(const QStringList &urls)
{
    load();
    bool any = false;
    for (const QString &removedUrl : urls) {
        const QUrl url(removedUrl);
        if (url.isLocalFile() && QFileInfo::exists(url.toLocalFile())) {
            continue; // only its content went away
        }
        const QString source = key(url);
        const QString inside = source + QLatin1Char('/');
        any |= m_labels.removeIf([&](const auto &it) {
                   return it.key() == source || it.key().startsWith(inside);
               })
            > 0;
    }
    if (any) {
        save();
    }
}

#include "moc_folderlabels.cpp"
