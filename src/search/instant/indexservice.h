/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include "fileindex.h"

#include <algorithm>
#include <list>
#include <memory>

namespace Search
{

/**
 * @brief Keeps the file lists of the indexed folders up to date and answers the
 * search worker.
 *
 * Every folder has one thread which loads the saved list, scans, watches for
 * changes and rescans.
 */
class IndexService
{
public:
    struct Folder {
        std::string path;
        bool active = true;
        bool monitor = true;
        bool scanOnStart = false;
        bool oneFileSystem = false;
        int rescanMinutes = 0; // 0 never

        bool operator==(const Folder &) const = default;
    };

    /** @param cacheDirectory where the lists are saved between runs */
    IndexService(std::string cacheDirectory, std::string homeDirectory);
    ~IndexService();

    void configure(const std::vector<Folder> &folders, const std::vector<std::string> &excludes);
    /** Gets ready for searching in @p path, or in all indexed folders if empty.
     */
    void prepare(const std::string &path);
    void rescan(const std::string &path);
    /** @return whether @p path is in an active indexed folder; empty asks whether there is any. */
    bool covers(const std::string &path) const;
    /** @return the number of files known below the indexed folder @p path, or -1.
     */
    long long count(const std::string &path) const;

    struct Status {
        bool scanning = false;
        long long files = -1; // found so far, -1 if the folder has no list
        long long lastScan = 0; // seconds since 1970, 0 if never
    };
    /** How things stand for the folder @p path is in, or for all indexed folders if empty. */
    Status status(const std::string &path) const;
    /** Gives up the scans which status() of @p path reports. What was found stays. */
    void cancelScan(const std::string &path);

    /** Listens for the search worker on a socket at @p socketPath. */
    bool listen(const std::string &socketPath);
    void stop();

private:
    class Keeper;
    std::vector<std::shared_ptr<Keeper>> keepersFor(const std::string &path);
    std::shared_ptr<Keeper> startKeeper(const Folder &folder);
    std::vector<std::shared_ptr<Keeper>> keepersShowing(const std::string &path) const;
    void acceptClients();
    void serve(int client);

    const std::string m_cacheDirectory;
    const std::string m_homeDirectory;
    mutable std::mutex m_mutex;
    std::vector<Folder> m_folders;
    std::vector<std::string> m_excludes;
    std::list<std::shared_ptr<Keeper>> m_keepers; // the indexed folders

    std::string m_socketPath;
    int m_socket = -1;
    std::thread m_acceptThread;
    std::atomic_bool m_stopping = false;
    std::atomic_int m_clients = 0;
};

} // namespace Search
