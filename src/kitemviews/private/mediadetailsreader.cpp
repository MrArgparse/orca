/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "mediadetailsreader.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <cstring>

namespace
{
constexpr quint32 CacheFormat = 0x6f6d6431; // "omd1"
constexpr qsizetype MaximumEntries = 100000;

QString cacheFileName()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/orca-files/media-details");
}

QString helperPath()
{
    const QString name = QStringLiteral("orca-files-metadata");
    const QString beside = QCoreApplication::applicationDirPath() + QLatin1Char('/') + name;
    return QFileInfo(beside).isExecutable() ? beside : QStringLiteral(ORCA_METADATA_HELPER);
}

void writeProperties(QDataStream &stream, const KFileMetaData::PropertyMultiMap &properties)
{
    stream << quint32(properties.size());
    for (auto it = properties.constBegin(); it != properties.constEnd(); ++it) {
        stream << qint32(it.key()) << it.value();
    }
}

KFileMetaData::PropertyMultiMap readProperties(QDataStream &stream)
{
    KFileMetaData::PropertyMultiMap properties;
    quint32 count = 0;
    stream >> count;
    for (quint32 i = 0; i < count && stream.status() == QDataStream::Ok; ++i) {
        qint32 key = 0;
        QVariant value;
        stream >> key >> value;
        properties.insert(static_cast<KFileMetaData::Property::Property>(key), value);
    }
    return properties;
}
}

MediaDetailsReader &MediaDetailsReader::instance()
{
    static MediaDetailsReader *reader = new MediaDetailsReader;
    return *reader;
}

MediaDetailsReader::MediaDetailsReader()
    : QObject(qApp)
    , m_entries(readCache())
{
    m_patience.setSingleShot(true);
    m_patience.setInterval(60 * 1000);
    connect(&m_patience, &QTimer::timeout, this, [this] {
        stopHelper();
        finish(true, {});
    });
    m_idle.setSingleShot(true);
    m_idle.setInterval(30 * 1000);
    connect(&m_idle, &QTimer::timeout, this, &MediaDetailsReader::stopHelper);
    m_saveLater.setSingleShot(true);
    m_saveLater.setInterval(3000);
    connect(&m_saveLater, &QTimer::timeout, this, &MediaDetailsReader::save);
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        save();
        stopHelper();
    });
}

QHash<QString, MediaDetailsReader::Entry> MediaDetailsReader::readCache()
{
    QHash<QString, Entry> entries;
    QFile file(cacheFileName());
    if (!file.open(QIODevice::ReadOnly)) {
        return entries;
    }
    QDataStream stream(&file);
    stream.setVersion(QDataStream::Qt_6_0);
    quint32 format = 0;
    stream >> format;
    if (format != CacheFormat) {
        return entries;
    }
    while (!stream.atEnd()) {
        QString path;
        Entry entry;
        stream >> path >> entry.modified >> entry.size >> entry.used;
        entry.properties = readProperties(stream);
        if (stream.status() != QDataStream::Ok) {
            break;
        }
        entries.insert(path, entry);
    }
    return entries;
}

void MediaDetailsReader::save()
{
    m_saveLater.stop();
    if (m_unsaved.isEmpty()) {
        return;
    }
    // Other windows are programs of their own and write the same file
    QHash<QString, Entry> all = readCache();
    for (const QString &path : std::as_const(m_unsaved)) {
        all.insert(path, m_entries.value(path));
    }

    QStringList paths = all.keys();
    if (paths.size() > MaximumEntries) {
        std::sort(paths.begin(), paths.end(), [&all](const QString &a, const QString &b) {
            return all[a].used > all[b].used;
        });
        paths.resize(MaximumEntries);
    }

    QDir().mkpath(QFileInfo(cacheFileName()).absolutePath());
    QSaveFile file(cacheFileName());
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QDataStream stream(&file);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << CacheFormat;
    for (const QString &path : std::as_const(paths)) {
        const Entry &entry = all[path];
        stream << path << entry.modified << entry.size << entry.used;
        writeProperties(stream, entry.properties);
    }
    if (file.commit()) {
        m_unsaved.clear();
    }
}

bool MediaDetailsReader::lookup(const QString &path, qint64 modified, qint64 size, KFileMetaData::PropertyMultiMap &properties)
{
    const auto it = m_entries.find(path);
    if (it == m_entries.end() || it->modified != modified || it->size != size) {
        return false;
    }
    it->used = QDateTime::currentSecsSinceEpoch();
    properties = it->properties;
    return true;
}

void MediaDetailsReader::request(const QString &path, qint64 modified, qint64 size)
{
    const bool waiting = m_wanted.contains(path);
    Entry &wanted = m_wanted[path];
    wanted.modified = modified;
    wanted.size = size;
    ++m_waiting[path];
    if (!waiting) {
        m_queue.push_back(path);
    }
    readNext();
}

void MediaDetailsReader::cancel(const QString &path)
{
    const auto it = m_waiting.find(path);
    if (it == m_waiting.end() || --it.value() > 0) {
        return;
    }
    m_waiting.erase(it);
    // The one being read is finished; it is nearly there
    if (path != m_current) {
        m_wanted.remove(path);
        std::erase(m_queue, path);
    }
}

void MediaDetailsReader::prioritize(const QStringList &paths)
{
    QStringList first;
    QSet<QString> chosen;
    for (const QString &path : paths) {
        if (path != m_current && m_wanted.contains(path) && !chosen.contains(path)) {
            first.append(path);
            chosen.insert(path);
        }
    }
    if (first.isEmpty()) {
        return;
    }
    std::erase_if(m_queue, [&chosen](const QString &path) {
        return chosen.contains(path);
    });
    m_queue.insert(m_queue.begin(), first.cbegin(), first.cend());
}

void MediaDetailsReader::readNext()
{
    if (!m_current.isEmpty() || m_queue.empty()) {
        return;
    }
    m_idle.stop();
    if (!m_helper) {
        m_helper = new QProcess(this);
        m_helper->setProcessChannelMode(QProcess::ForwardedErrorChannel);
        connect(m_helper, &QProcess::readyReadStandardOutput, this, &MediaDetailsReader::readAnswers);
        // Gone without an answer: the file upset it
        connect(m_helper, &QProcess::finished, this, [this] {
            stopHelper();
            finish(true, {});
        });
        m_helper->start(helperPath(), QStringList());
        if (!m_helper->waitForStarted(5000)) {
            stopHelper();
            m_queue.clear();
            m_wanted.clear();
            m_waiting.clear();
            return;
        }
    }
    m_current = m_queue.front();
    m_queue.pop_front();
    m_helper->write(QFile::encodeName(m_current).toPercentEncoding("/") + '\n');
    m_patience.start();
}

void MediaDetailsReader::readAnswers()
{
    m_buffer += m_helper->readAllStandardOutput();
    quint32 length = 0;
    if (m_buffer.size() < qsizetype(sizeof(length))) {
        return;
    }
    memcpy(&length, m_buffer.constData(), sizeof(length));
    if (m_buffer.size() < qsizetype(sizeof(length) + length)) {
        return;
    }
    const QByteArray answer = m_buffer.mid(sizeof(length), length);
    m_buffer.remove(0, sizeof(length) + length);

    QDataStream stream(answer);
    stream.setVersion(QDataStream::Qt_6_0);
    QByteArray path;
    stream >> path;
    finish(false, readProperties(stream));
}

void MediaDetailsReader::finish(bool failed, const KFileMetaData::PropertyMultiMap &properties)
{
    if (m_current.isEmpty()) {
        return;
    }
    m_patience.stop();
    const QString path = std::exchange(m_current, QString());
    Entry entry = m_wanted.take(path);
    m_waiting.remove(path);
    entry.properties = properties;
    entry.used = QDateTime::currentSecsSinceEpoch();
    entry.failed = failed;
    m_entries.insert(path, entry);
    if (!failed) {
        m_unsaved.insert(path);
        if (!m_saveLater.isActive()) {
            m_saveLater.start();
        }
    }
    Q_EMIT ready(path);

    if (m_queue.empty() && m_current.isEmpty()) {
        m_idle.start();
    } else {
        readNext();
    }
}

void MediaDetailsReader::stopHelper()
{
    m_idle.stop();
    m_buffer.clear();
    if (QProcess *helper = std::exchange(m_helper, nullptr)) {
        helper->disconnect(this);
        helper->closeWriteChannel();
        // One stuck on a share that stopped answering ends only once the share does. Deleting it
        // before then would make the window wait for that.
        helper->setParent(nullptr);
        connect(helper, &QProcess::finished, helper, &QObject::deleteLater);
        helper->kill();
        if (helper->state() == QProcess::NotRunning) {
            helper->deleteLater();
        }
    }
}

#include "moc_mediadetailsreader.cpp"
