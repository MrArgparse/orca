/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "foldersizecalculator.h"

#include <KIO/DirectorySizeJob>

#include <QFile>

#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include <fts.h>
#include <sys/stat.h>

/** What the reading thread and the window share. Whoever is last to let go frees it. */
struct FolderSizeCalculator::State {
    struct Folder {
        QUrl url;
        QByteArray path;
    };
    struct Result {
        QUrl url;
        qulonglong bytes;
        bool partial;
    };
    std::mutex mutex;
    std::deque<Folder> queue;
    std::vector<Result> results;
    bool running = false;
    std::atomic_bool stop = false;

    void report(const QUrl &url, qulonglong bytes, bool partial)
    {
        std::lock_guard lock(mutex);
        results.push_back({url, bytes, partial});
    }

    void walk(const Folder &folder)
    {
        QByteArray root = folder.path;
        char *paths[]{root.data(), nullptr};
        FTS *tree = fts_open(paths, FTS_COMFOLLOW | FTS_PHYSICAL | FTS_NOCHDIR, nullptr);
        if (!tree) {
            report(folder.url, 0, true);
            return;
        }
        qulonglong bytes = 0;
        bool incomplete = false;
        auto reported = std::chrono::steady_clock::now();
        while (FTSENT *node = fts_read(tree)) {
            if (stop) {
                break;
            }
            switch (node->fts_info) {
            case FTS_D:
                // Not files anybody stores
                if (strcmp(node->fts_path, "/proc") == 0 || strcmp(node->fts_path, "/sys") == 0 || strcmp(node->fts_path, "/dev") == 0) {
                    fts_set(tree, node, FTS_SKIP);
                }
                break;
            case FTS_F:
                bytes += node->fts_statp->st_size;
                break;
            case FTS_DNR:
            case FTS_ERR:
            case FTS_NS:
                incomplete = true;
                break;
            default:
                break;
            }
            const auto now = std::chrono::steady_clock::now();
            if (now - reported > std::chrono::milliseconds(250)) {
                reported = now;
                report(folder.url, bytes, true);
            }
        }
        fts_close(tree);
        report(folder.url, bytes, incomplete);
    }

    static void run(std::shared_ptr<State> state)
    {
        while (true) {
            Folder folder;
            {
                std::lock_guard lock(state->mutex);
                if (state->stop || state->queue.empty()) {
                    state->running = false;
                    return;
                }
                folder = state->queue.front();
                state->queue.pop_front();
            }
            state->walk(folder);
        }
    }
};

FolderSizeCalculator::FolderSizeCalculator(QObject *parent)
    : QObject(parent)
    , m_state(std::make_shared<State>())
{
    m_timer.setInterval(200);
    connect(&m_timer, &QTimer::timeout, this, &FolderSizeCalculator::collect);
}

FolderSizeCalculator::~FolderSizeCalculator()
{
    cancel();
}

void FolderSizeCalculator::add(const QUrl &url, const QString &localPath)
{
    if (localPath.isEmpty()) {
        KIO::DirectorySizeJob *job = KIO::directorySize(url);
        job->setUiDelegate(nullptr);
        m_jobs.append(job);
        Q_EMIT size(url, 0, true);
        connect(job, &KJob::result, this, [this, job, url] {
            m_jobs.removeAll(job);
            Q_EMIT size(url, job->totalSize(), job->error() != 0);
            checkFinished();
        });
        return;
    }

    bool start = false;
    {
        std::lock_guard lock(m_state->mutex);
        m_state->queue.push_back({url, QFile::encodeName(localPath)});
        // Shown as counting from the start
        m_state->results.push_back({url, 0, true});
        start = !m_state->running;
        m_state->running = true;
    }
    if (start) {
        std::thread(&State::run, m_state).detach();
    }
    m_timer.start();
}

void FolderSizeCalculator::cancel()
{
    m_state->stop = true;
    m_state = std::make_shared<State>(); // the old thread keeps the old one until it notices
    const auto jobs = std::exchange(m_jobs, {});
    for (const auto &job : jobs) {
        if (job) {
            job->kill();
        }
    }
    m_timer.stop();
}

bool FolderSizeCalculator::isBusy() const
{
    std::lock_guard lock(m_state->mutex);
    return m_state->running || !m_state->results.empty() || !m_jobs.isEmpty();
}

void FolderSizeCalculator::collect()
{
    std::vector<State::Result> results;
    {
        std::lock_guard lock(m_state->mutex);
        results.swap(m_state->results);
    }
    for (const auto &result : results) {
        Q_EMIT size(result.url, result.bytes, result.partial);
    }
    checkFinished();
}

void FolderSizeCalculator::checkFinished()
{
    if (!isBusy()) {
        m_timer.stop();
        Q_EMIT finished();
    }
}

#include "moc_foldersizecalculator.cpp"
