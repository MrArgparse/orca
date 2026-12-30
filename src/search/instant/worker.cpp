/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "fileindex.h"
#include "protocol.h"
#include "typecache.h"

#include <KFileMetaData/TypeInfo>
#include <KIO/ListJob>
#include <KIO/WorkerBase>
#include <KLocalizedString>

#include <QCoreApplication>
#include <QDate>
#include <QFile>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>

#include <sys/stat.h>

#include <functional>
#include <optional>

/**
 * Turns orcasearch:?search=…&url=… into a list of files, keeping those of the
 * chosen type and date. The names come from one of three places:
 *  - Orca, which keeps file lists of the indexed folders;
 *  - this worker reading the folders itself ("walk");
 *  - KDE's filenamesearch, for searches in file contents ("checkContent").
 */
class SearchWorker : public KIO::WorkerBase
{
public:
    using KIO::WorkerBase::WorkerBase;

    KIO::WorkerResult listDir(const QUrl &url) override;
    KIO::WorkerResult stat(const QUrl &url) override;

private:
    struct Request;
    KIO::WorkerResult listFromOrca(const Request &request, const QString &folder, const QString &term);
    void listFromDisk(const Request &request, const QString &folder, const QString &term);
    KIO::WorkerResult listFromContents(const Request &request, const QUrlQuery &query);
    void listDot();
};

namespace
{
bool isOfType(const QString &mime, KFileMetaData::Type::Type type)
{
    auto contains = [&mime](std::initializer_list<QLatin1String> parts) {
        return std::any_of(parts.begin(), parts.end(), [&mime](QLatin1String part) {
            return mime.contains(part);
        });
    };
    using namespace Qt::StringLiterals;
    switch (type) {
    case KFileMetaData::Type::Audio:
        return mime.startsWith("audio/"_L1);
    case KFileMetaData::Type::Video:
        return mime.startsWith("video/"_L1);
    case KFileMetaData::Type::Image:
        return mime.startsWith("image/"_L1);
    case KFileMetaData::Type::Text:
        return mime.startsWith("text/"_L1);
    case KFileMetaData::Type::Archive:
        return contains({"zip"_L1, "-tar"_L1, "compressed"_L1, "x-7z"_L1, "rar"_L1, "x-xz"_L1, "x-bzip"_L1, "zstd"_L1});
    case KFileMetaData::Type::Spreadsheet:
        return contains({"spreadsheet"_L1, "ms-excel"_L1, "text/csv"_L1});
    case KFileMetaData::Type::Presentation:
        return contains({"presentation"_L1, "ms-powerpoint"_L1});
    case KFileMetaData::Type::Document:
        return mime.startsWith("text/"_L1)
            || contains({"pdf"_L1,
                         "opendocument"_L1,
                         "officedocument"_L1,
                         "msword"_L1,
                         "ms-excel"_L1,
                         "ms-powerpoint"_L1,
                         "epub"_L1,
                         "rtf"_L1,
                         "spreadsheet"_L1,
                         "presentation"_L1});
    default:
        return true;
    }
}
} // namespace

/** What the user chose apart from the words. */
struct SearchWorker::Request {
    qint64 earliest = 0;
    QString typeName;
    unsigned options = 0;
    QStringList roots; // the folders searched, with a trailing slash

    /** Whether a match is below a hidden folder or is hidden itself, seen from the searched
     * folder. Such matches are listed as hidden, so the view shows them or not as chosen. */
    bool isHidden(const QString &path) const
    {
        for (const QString &root : roots) {
            if (path.startsWith(root)) {
                return QStringView(path).sliced(root.size() - 1).contains(QLatin1String("/."));
            }
        }
        return path.contains(QLatin1String("/."));
    }

    /** Whether a file passes the type and date filters. */
    bool wants(const QString &path, bool isDir, qint64 modified) const
    {
        if (modified < earliest) {
            return false;
        }
        if (typeName.isEmpty()) {
            return true;
        }
        if (typeName == QLatin1String("Folder")) {
            return isDir;
        }
        if (isDir) {
            return false;
        }
        if (typeName == QLatin1String("Files")) {
            return true;
        }
        if (!ofType) {
            const bool applications = typeName == QLatin1String("Applications");
            const auto type = KFileMetaData::TypeInfo::fromName(typeName).type();
            ofType.emplace([applications, type](const QString &mime) {
                if (applications) {
                    return mime == QLatin1String("application/x-desktop") || mime.contains(QLatin1String("appimage"));
                }
                return isOfType(mime, type);
            });
        }
        return (*ofType)(path.section(QLatin1Char('/'), -1));
    }

    /** Made when the first file needs it. */
    mutable std::optional<Search::TypeCache<std::function<bool(const QString &)>>> ofType;

    KIO::UDSEntry entry(const QString &path, uint32_t mode, qint64 size, qint64 modified, bool isLink) const
    {
        KIO::UDSEntry entry;
        entry.reserve(10);
        if (isHidden(path)) {
            entry.fastInsert(KIO::UDSEntry::UDS_HIDDEN, 1);
        }
        entry.fastInsert(KIO::UDSEntry::UDS_NAME, path.section(QLatin1Char('/'), -1));
        entry.fastInsert(KIO::UDSEntry::UDS_URL, QUrl::fromLocalFile(path).url());
        entry.fastInsert(KIO::UDSEntry::UDS_LOCAL_PATH, path);
        entry.fastInsert(KIO::UDSEntry::UDS_FILE_TYPE, mode & S_IFMT);
        entry.fastInsert(KIO::UDSEntry::UDS_ACCESS, mode & 07777);
        entry.fastInsert(KIO::UDSEntry::UDS_SIZE, size);
        entry.fastInsert(KIO::UDSEntry::UDS_MODIFICATION_TIME, modified);
        if (isLink) {
            entry.fastInsert(KIO::UDSEntry::UDS_LINK_DEST, QFile::symLinkTarget(path));
        }
        return entry;
    }
};

void SearchWorker::listDot()
{
    KIO::UDSEntry dot;
    dot.fastInsert(KIO::UDSEntry::UDS_NAME, QStringLiteral("."));
    dot.fastInsert(KIO::UDSEntry::UDS_FILE_TYPE, S_IFDIR);
    dot.fastInsert(KIO::UDSEntry::UDS_ACCESS, 0500);
    listEntry(dot);
}

KIO::WorkerResult SearchWorker::stat(const QUrl &url)
{
    KIO::UDSEntry entry;
    entry.fastInsert(KIO::UDSEntry::UDS_NAME, QStringLiteral("."));
    entry.fastInsert(KIO::UDSEntry::UDS_FILE_TYPE, S_IFDIR);
    entry.fastInsert(KIO::UDSEntry::UDS_ACCESS, 0500);
    entry.fastInsert(KIO::UDSEntry::UDS_URL, url.url());
    statEntry(entry);
    return KIO::WorkerResult::pass();
}

KIO::WorkerResult SearchWorker::listDir(const QUrl &url)
{
    const QUrlQuery query(url);
    auto value = [&query](const QString &key) {
        return query.queryItemValue(key, QUrl::FullyDecoded);
    };

    const QUrl folderUrl = QUrl::fromUserInput(value(QStringLiteral("url")), QString(), QUrl::AssumeLocalFile);
    const QString folder = folderUrl.isLocalFile() ? folderUrl.toLocalFile() : QString();

    Request request;
    const QDate since = QDate::fromString(value(QStringLiteral("since")), Qt::ISODate);
    request.earliest = since.isValid() ? since.startOfDay().toSecsSinceEpoch() : 0;
    request.typeName = value(QStringLiteral("type"));
    request.options = value(QStringLiteral("match")).toUInt();
    QStringList roots = query.allQueryItemValues(QStringLiteral("folder"), QUrl::FullyDecoded);
    if (roots.isEmpty()) {
        roots.append(folder.isEmpty() ? QStringLiteral("/") : folder);
    }
    for (QString root : std::as_const(roots)) {
        request.roots.append(root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/'));
    }

    if (value(QStringLiteral("checkContent")) == QLatin1String("yes")) {
        return listFromContents(request, query);
    }

    const bool regex = request.options & Search::FileIndex::Regex;
    QString term = value(QStringLiteral("search"));
    if (term.isEmpty()) {
        term = regex ? QStringLiteral(".") : QStringLiteral("*"); // Only filters were chosen
    } else if (regex && !QRegularExpression(term).isValid()) {
        warning(i18n("Not a valid regular expression: %1", QRegularExpression(term).errorString()));
        return KIO::WorkerResult::pass();
    }

    if (value(QStringLiteral("walk")) == QLatin1String("yes")) {
        listFromDisk(request, folder, term);
        return KIO::WorkerResult::pass();
    }
    // An empty folder, or "/", stands for all indexed folders
    return listFromOrca(request, folder == QLatin1String("/") ? QString() : folder, term);
}

KIO::WorkerResult SearchWorker::listFromOrca(const Request &request, const QString &folder, const QString &term)
{
    QLocalSocket socket;
    socket.connectToServer(qEnvironmentVariable(Search::Protocol::SocketVariable));
    if (!socket.waitForConnected(5000)) {
        return KIO::WorkerResult::fail(KIO::ERR_WORKER_DEFINED, i18n("This search can only be opened in Orca."));
    }

    auto send = [&socket](char what, const QByteArray &data) {
        const quint32 length = data.size();
        socket.write(&what, 1);
        socket.write(reinterpret_cast<const char *>(&length), sizeof(length));
        socket.write(data);
    };
    send(Search::Protocol::Folder, QFile::encodeName(folder));
    send(Search::Protocol::Term, term.toUtf8());
    send(Search::Protocol::Options, QByteArray::number(request.options));
    send(Search::Protocol::Hidden, "1"); // views decide themselves whether to show hidden files
    send(Search::Protocol::Go, QByteArray());
    socket.flush();

    listDot();

    QByteArray buffer;
    while (!wasKilled()) {
        qsizetype used = 0;
        KIO::UDSEntryList entries;
        while (buffer.size() - used >= 5) {
            quint32 length;
            memcpy(&length, buffer.constData() + used + 1, sizeof(length));
            if (buffer.size() - used < 5 + qsizetype(length)) {
                break;
            }
            const char what = buffer.at(used);
            const char *data = buffer.constData() + used + 5;
            used += 5 + length;
            if (what == Search::Protocol::End) {
                listEntries(entries);
                return KIO::WorkerResult::pass();
            }

            Search::Protocol::MatchInfo info;
            if (length <= sizeof(info)) {
                continue;
            }
            memcpy(&info, data, sizeof(info));
            const QString path = QFile::decodeName(QByteArray(data + sizeof(info), length - sizeof(info)));
            if (request.wants(path, S_ISDIR(info.mode), info.modified)) {
                entries.append(request.entry(path, info.mode, info.size, info.modified, info.isLink));
            }
        }
        buffer.remove(0, used);
        if (!entries.isEmpty()) {
            listEntries(entries);
        }
        if (socket.bytesAvailable() == 0 && !socket.waitForReadyRead(100)) {
            if (socket.state() != QLocalSocket::ConnectedState && socket.bytesAvailable() == 0) {
                break;
            }
            continue;
        }
        buffer += socket.readAll();
    }
    return KIO::WorkerResult::pass();
}

void SearchWorker::listFromDisk(const Request &request, const QString &folder, const QString &term)
{
    Search::IndexOptions options;
    options.excludes = {"/run/user"}; // /proc, /sys and /dev are always left out
    // Reads with several threads, and matches names the same way as the indexed search
    Search::FileIndex index(QFile::encodeName(folder.isEmpty() ? QStringLiteral("/") : folder).toStdString(), options);
    index.startScan();

    listDot();

    const std::string words = term.toStdString();
    size_t next = 0;
    while (!wasKilled()) {
        const bool complete = index.isComplete(); // asked before looking, so nothing is missed
        index.waitForMore(next);
        std::vector<Search::FileIndex::Match> matches;
        next = index.search(words, true, next, 500, matches, Search::FileIndex::Root, request.options);
        KIO::UDSEntryList entries;
        for (const Search::FileIndex::Match &match : matches) {
            const QString path = QFile::decodeName(match.path.c_str());
            if (request.wants(path, match.isDir, match.modified)) {
                entries.append(request.entry(path, match.mode, match.size, match.modified, match.isLink));
            }
        }
        if (!entries.isEmpty()) {
            listEntries(entries);
        }
        if (complete && next >= index.size()) {
            break;
        }
    }
}

KIO::WorkerResult SearchWorker::listFromContents(const Request &request, const QUrlQuery &query)
{
    // Contents are read by KDE's filenamesearch; its results are filtered here
    QStringList folders = query.allQueryItemValues(QStringLiteral("folder"), QUrl::FullyDecoded);
    if (folders.isEmpty()) {
        folders.append(query.queryItemValue(QStringLiteral("url"), QUrl::FullyDecoded));
    }

    listDot();

    QSet<QString> listed; // indexed folders may be inside each other
    std::optional<KIO::WorkerResult> failure;
    for (const QString &folder : std::as_const(folders)) {
        if (wasKilled()) {
            break;
        }
        QUrlQuery contentQuery;
        contentQuery.addQueryItem(QStringLiteral("search"), query.queryItemValue(QStringLiteral("search"), QUrl::FullyEncoded));
        contentQuery.addQueryItem(QStringLiteral("checkContent"), QStringLiteral("yes"));
        const QUrl folderUrl = QUrl::fromUserInput(folder, QString(), QUrl::AssumeLocalFile);
        contentQuery.addQueryItem(QStringLiteral("url"), QString::fromLatin1(QUrl::toPercentEncoding(folderUrl.url())));
        QUrl url;
        url.setScheme(QStringLiteral("filenamesearch"));
        url.setQuery(contentQuery);

        KIO::ListJob *job = KIO::listDir(url, KIO::HideProgressInfo);
        job->setUiDelegate(nullptr);
        QObject::connect(job, &KIO::ListJob::entries, job, [this, job, &request, &listed](KIO::Job *, const KIO::UDSEntryList &found) {
            if (wasKilled()) {
                job->kill(KJob::EmitResult);
                return;
            }
            KIO::UDSEntryList entries;
            for (const KIO::UDSEntry &entry : found) {
                QString path = entry.stringValue(KIO::UDSEntry::UDS_LOCAL_PATH);
                if (path.isEmpty()) {
                    path = QUrl(entry.stringValue(KIO::UDSEntry::UDS_URL)).toLocalFile();
                }
                if (path.isEmpty() || listed.contains(path)) {
                    continue;
                }
                const bool isDir = entry.isDir();
                if (request.wants(path, isDir, entry.numberValue(KIO::UDSEntry::UDS_MODIFICATION_TIME))) {
                    listed.insert(path);
                    entries.append(entry);
                }
            }
            if (!entries.isEmpty()) {
                listEntries(entries);
            }
        });
        if (!job->exec() && job->error() != KIO::ERR_USER_CANCELED) {
            failure = KIO::WorkerResult::fail(job->error(), job->errorText());
        }
    }
    return failure.value_or(KIO::WorkerResult::pass());
}

class KIOPluginForMetaData : public QObject
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.kde.kio.worker.orcasearch" FILE "orcasearch.json")
};

extern "C" Q_DECL_EXPORT int kdemain(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("kio_orcasearch"));
    KLocalizedString::setApplicationDomain("orca");
    if (argc != 4) {
        return -1;
    }
    SearchWorker worker("orcasearch", argv[2], argv[3]);
    worker.dispatchLoop();
    return 0;
}

#include "worker.moc"
