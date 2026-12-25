/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "indexservice.h"

#include "protocol.h"

#include <chrono>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

using namespace Search;
using Clock = std::chrono::steady_clock;

namespace
{
bool isBelow(const std::string &path, const std::string &folder)
{
    return path == folder || (path.compare(0, folder.size(), folder) == 0 && (folder.back() == '/' || path[folder.size()] == '/'));
}

std::string withoutSlash(std::string path)
{
    while (path.size() > 1 && path.back() == '/') {
        path.pop_back();
    }
    return path;
}
} // namespace

class IndexService::Keeper
{
public:
    Keeper(Folder folder, std::vector<std::string> excludes, std::string cacheFile)
        : folder(std::move(folder))
        , m_excludes(std::move(excludes))
        , m_cacheFile(std::move(cacheFile))
        , m_wake(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK))
    {
        m_thread = std::thread(&Keeper::run, this);
    }

    ~Keeper()
    {
        m_stopping = true;
        wake();
        m_thread.join();
        close(m_wake);
        if (m_inotify >= 0) {
            close(m_inotify);
        }
    }

    void requestScan()
    {
        m_scanWanted = true;
        wake();
    }

    /** The list to search in, and whether a newer or longer one is on its way. */
    std::shared_ptr<FileIndex> current(bool &busy) const
    {
        std::lock_guard lock(m_mutex);
        busy = m_scanWanted || m_busy;
        return m_current;
    }

    Status status() const
    {
        std::lock_guard lock(m_mutex);
        Status status;
        status.scanning = m_scanWanted || m_scanning;
        const auto &index = m_scanning ? m_scanning : m_current;
        status.files = index ? static_cast<long long>(index->size()) : -1;
        status.lastScan = m_lastScanDate;
        return status;
    }

    void cancelScan()
    {
        m_scanWanted = false;
        m_cancelScan = true;
    }

    const Folder folder;

private:
    void wake()
    {
        const uint64_t one = 1;
        [[maybe_unused]] const auto written = write(m_wake, &one, sizeof(one));
    }

    void publish(std::shared_ptr<FileIndex> index)
    {
        std::lock_guard lock(m_mutex);
        m_current = std::move(index);
    }

    /** Starts watching anew. The hook adds a watch for each folder it is given. */
    FileIndex::FolderHook watchHook()
    {
        if (folder.monitor) {
            m_inotify = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
        }

        FileIndex::FolderHook hook;
        if (m_inotify >= 0) {
            hook = [this](const std::string &path, uint32_t entry) {
                // If the system's limit of watches is reached, the rest is only found
                // by rescanning
                const int watch =
                    inotify_add_watch(m_inotify, path.c_str(), IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_ATTRIB | IN_ONLYDIR);
                if (watch >= 0) {
                    std::lock_guard lock(m_watchMutex);
                    m_watches[watch] = entry;
                }
            };
        }
        return hook;
    }

    void scan()
    {
        if (m_inotify >= 0) {
            close(m_inotify);
            m_inotify = -1;
        }
        {
            std::lock_guard lock(m_watchMutex);
            m_watches.clear();
        }
        FileIndex::FolderHook hook = watchHook();

        auto index = std::make_shared<FileIndex>(folder.path, FileIndex::Options{folder.oneFileSystem, m_excludes}, std::move(hook));
        bool isFirst;
        {
            std::lock_guard lock(m_mutex);
            m_scanning = index;
            m_cancelScan = false;
            isFirst = !m_current;
            if (isFirst) {
                m_current = index; // Results can be shown while it grows
            }
        }
        index->startScan();
        while (!index->isComplete() && !m_stopping && !m_cancelScan) {
            index->waitForMore(index->size());
        }
        const bool wasGivenUp = !index->isComplete() && !index->isCancelled();
        if (wasGivenUp) {
            index->cancel();
        }
        index->join();
        {
            std::lock_guard lock(m_mutex);
            m_scanning.reset();
            if (!wasGivenUp) {
                m_current = index;
                m_lastScanDate = ::time(nullptr);
            }
        }
        if (!wasGivenUp && !m_cacheFile.empty()) {
            index->save(m_cacheFile);
        }
        m_lastScan = Clock::now();
    }

    void readEvents(std::set<uint32_t> &changed)
    {
        alignas(inotify_event) char buffer[16384];
        ssize_t length;
        while ((length = read(m_inotify, buffer, sizeof(buffer))) > 0) {
            for (char *position = buffer; position < buffer + length;) {
                const auto event = reinterpret_cast<const inotify_event *>(position);
                if (event->mask & IN_Q_OVERFLOW) {
                    m_scanWanted = true; // Changes were lost
                } else if (!(event->mask & IN_IGNORED)) {
                    std::lock_guard lock(m_watchMutex);
                    const auto it = m_watches.find(event->wd);
                    if (it != m_watches.end()) {
                        changed.insert(it->second);
                    }
                }
                position += sizeof(inotify_event) + event->len;
            }
        }
    }

    void run()
    {
        auto saved = std::make_shared<FileIndex>(folder.path, FileIndex::Options{folder.oneFileSystem, m_excludes}, watchHook());
        const bool isSaved = !m_cacheFile.empty() && saved->load(m_cacheFile);
        if (isSaved) {
            publish(saved);
            struct stat info;
            if (stat(m_cacheFile.c_str(), &info) == 0) {
                std::lock_guard lock(m_mutex);
                m_lastScanDate = info.st_mtime;
            }
        }

        const bool scanNow = !isSaved || folder.scanOnStart;
        if (scanNow) {
            m_scanWanted = true;
        }
        m_lastScan = Clock::now();
        m_busy = false;
        if (!scanNow && folder.monitor) {
            // Without a scan, the folders of the saved list are watched
            saved->visitFolders([this] {
                return !m_stopping && !m_scanWanted;
            });
        }
        saved.reset();

        std::set<uint32_t> changed;
        bool isUnsaved = false;
        while (!m_stopping) {
            if (m_scanWanted) {
                m_busy = true;
                m_scanWanted = false;
                changed.clear();
                scan();
                isUnsaved = false;
                m_busy = false;
                continue;
            }

            int timeout = -1;
            if (folder.rescanMinutes > 0) {
                const auto next = m_lastScan + std::chrono::minutes(folder.rescanMinutes);
                timeout = std::max<long long>(0, std::chrono::duration_cast<std::chrono::milliseconds>(next - Clock::now()).count());
            }
            if (isUnsaved) {
                timeout = timeout < 0 ? 5000 : std::min(timeout, 5000);
            }

            pollfd fds[] = {{m_wake, POLLIN, 0}, {m_inotify, POLLIN, 0}};
            const int ready = poll(fds, 2, timeout);
            if (fds[0].revents) {
                uint64_t value;
                [[maybe_unused]] const auto got = read(m_wake, &value, sizeof(value));
            }
            if (fds[1].revents) {
                usleep(200 * 1000); // Changes tend to come in groups
                readEvents(changed);
                if (!changed.empty() && !m_scanWanted) {
                    bool busy;
                    current(busy)->refresh(changed);
                    changed.clear();
                    isUnsaved = true;
                }
            } else if (ready == 0 && isUnsaved) {
                bool busy;
                current(busy)->save(m_cacheFile);
                isUnsaved = false;
            }
            if (folder.rescanMinutes > 0 && Clock::now() >= m_lastScan + std::chrono::minutes(folder.rescanMinutes)) {
                m_scanWanted = true;
            }
        }
        if (isUnsaved) {
            bool busy;
            current(busy)->save(m_cacheFile);
        }
    }

    const std::vector<std::string> m_excludes;
    const std::string m_cacheFile;
    const int m_wake;
    int m_inotify = -1;
    std::mutex m_watchMutex;
    std::unordered_map<int, uint32_t> m_watches;
    mutable std::mutex m_mutex;
    std::shared_ptr<FileIndex> m_current;
    std::shared_ptr<FileIndex> m_scanning;
    long long m_lastScanDate = 0;
    std::atomic_bool m_cancelScan = false;
    Clock::time_point m_lastScan;
    std::atomic_bool m_scanWanted = false;
    std::atomic_bool m_busy = true;
    std::atomic_bool m_stopping = false;
    std::thread m_thread;
};

IndexService::IndexService(std::string cacheDirectory, std::string homeDirectory)
    : m_cacheDirectory(std::move(cacheDirectory))
    , m_homeDirectory(withoutSlash(std::move(homeDirectory)))
{
}

IndexService::~IndexService()
{
    stop();
}

std::shared_ptr<IndexService::Keeper> IndexService::startKeeper(const Folder &folder)
{
    // A list made with other settings holds other files, so it gets another name
    std::string key = folder.path + '\n' + (folder.oneFileSystem ? "1" : "0");
    for (const std::string &exclude : m_excludes) {
        key += '\n' + exclude;
    }
    const std::string cacheFile = m_cacheDirectory + '/' + std::to_string(std::hash<std::string>{}(key)) + ".idx";
    return std::make_shared<Keeper>(folder, m_excludes, cacheFile);
}

void IndexService::configure(const std::vector<Folder> &folders, const std::vector<std::string> &excludes)
{
    std::list<std::shared_ptr<Keeper>> old; // ends the threads after the lock is let go
    {
        std::lock_guard lock(m_mutex);
        const bool excludesChanged = excludes != m_excludes;
        m_excludes = excludes;
        m_folders = folders;
        for (Folder &folder : m_folders) {
            folder.path = withoutSlash(folder.path);
        }
        old.swap(m_keepers);
        for (const Folder &folder : m_folders) {
            if (!folder.active) {
                continue;
            }
            const auto it = std::find_if(old.begin(), old.end(), [&folder](const auto &keeper) {
                return keeper && keeper->folder == folder;
            });
            if (it != old.end() && !excludesChanged) {
                m_keepers.push_back(std::move(*it));
                old.erase(it);
            } else if (folder.scanOnStart || folder.monitor || folder.rescanMinutes > 0) {
                m_keepers.push_back(startKeeper(folder));
            } // otherwise it is only scanned once it is searched
        }
    }
}

std::vector<std::shared_ptr<IndexService::Keeper>> IndexService::keepersFor(const std::string &path)
{
    std::lock_guard lock(m_mutex);
    std::vector<std::shared_ptr<Keeper>> result;

    auto keeperOf = [this](const Folder &folder) {
        for (const auto &keeper : m_keepers) {
            if (keeper->folder.path == folder.path) {
                return keeper;
            }
        }
        m_keepers.push_back(startKeeper(folder));
        return m_keepers.back();
    };

    if (path.empty()) {
        for (const Folder &folder : m_folders) {
            if (folder.active) {
                result.push_back(keeperOf(folder));
            }
        }
        if (!result.empty()) {
            return result;
        }
    }

    const std::string target = path.empty() ? m_homeDirectory : withoutSlash(path);
    const Folder *best = nullptr;
    for (const Folder &folder : m_folders) {
        if (folder.active && isBelow(target, folder.path) && (!best || folder.path.size() > best->path.size())) {
            best = &folder;
        }
    }
    if (best) {
        return {keeperOf(*best)};
    }

    // Only indexed folders are searched this way. A search saved from a folder which has since
    // been removed still works: it is read once, and nothing of it is kept or watched.
    Folder folder;
    folder.path = target;
    folder.monitor = false;
    folder.scanOnStart = true;
    return {std::make_shared<Keeper>(folder, m_excludes, std::string())};
}

bool IndexService::covers(const std::string &path) const
{
    const std::string target = withoutSlash(path);
    std::lock_guard lock(m_mutex);
    return std::any_of(m_folders.cbegin(), m_folders.cend(), [&](const Folder &folder) {
        return folder.active && (path.empty() || isBelow(target, folder.path));
    });
}

void IndexService::prepare(const std::string &path)
{
    if (covers(path)) {
        keepersFor(path);
    }
}

void IndexService::rescan(const std::string &path)
{
    if (!covers(path)) {
        return;
    }
    for (const auto &keeper : keepersFor(path)) {
        keeper->requestScan();
    }
}

long long IndexService::count(const std::string &path) const
{
    std::lock_guard lock(m_mutex);
    for (const auto &keeper : m_keepers) {
        bool busy;
        if (keeper->folder.path == withoutSlash(path)) {
            const auto index = keeper->current(busy);
            return index ? static_cast<long long>(index->size()) : -1;
        }
    }
    return -1;
}

std::vector<std::shared_ptr<IndexService::Keeper>> IndexService::keepersShowing(const std::string &path) const
{
    std::lock_guard lock(m_mutex);
    std::vector<std::shared_ptr<Keeper>> result;
    if (path.empty()) {
        result.assign(m_keepers.begin(), m_keepers.end());
        return result;
    }
    const std::string wanted = withoutSlash(path);
    std::shared_ptr<Keeper> best;
    {
        for (const auto &keeper : m_keepers) {
            const std::string &root = keeper->folder.path;
            const bool contains = wanted == root
                || (wanted.size() > root.size() && wanted.compare(0, root.size(), root) == 0 && (root.back() == '/' || wanted[root.size()] == '/'));
            if (contains && (!best || root.size() > best->folder.path.size())) {
                best = keeper;
            }
        }
    }
    if (best) {
        result.push_back(best);
    }
    return result;
}

IndexService::Status IndexService::status(const std::string &path) const
{
    Status total;
    for (const auto &keeper : keepersShowing(path)) {
        const Status status = keeper->status();
        total.scanning = total.scanning || status.scanning;
        if (status.files >= 0) {
            total.files = std::max(total.files, 0LL) + status.files;
        }
        total.lastScan = std::max(total.lastScan, status.lastScan);
    }
    return total;
}

void IndexService::cancelScan(const std::string &path)
{
    for (const auto &keeper : keepersShowing(path)) {
        keeper->cancelScan();
    }
}

bool IndexService::listen(const std::string &socketPath)
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (socketPath.size() >= sizeof(address.sun_path)) {
        return false;
    }
    strcpy(address.sun_path, socketPath.c_str());
    unlink(socketPath.c_str());

    m_socket = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (m_socket < 0 || bind(m_socket, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 || chmod(socketPath.c_str(), 0600) != 0
        || ::listen(m_socket, 8) != 0) {
        return false;
    }
    m_socketPath = socketPath;
    m_acceptThread = std::thread(&IndexService::acceptClients, this);
    return true;
}

void IndexService::stop()
{
    m_stopping = true;
    if (m_acceptThread.joinable()) {
        shutdown(m_socket, SHUT_RDWR);
        m_acceptThread.join();
        close(m_socket);
        unlink(m_socketPath.c_str());
    }
    while (m_clients > 0) {
        usleep(10 * 1000);
    }
    std::lock_guard lock(m_mutex);
    m_keepers.clear();
}

void IndexService::acceptClients()
{
    while (!m_stopping) {
        const int client = accept4(m_socket, nullptr, nullptr, SOCK_CLOEXEC);
        if (client < 0) {
            break;
        }
        ++m_clients;
        std::thread([this, client] {
            serve(client);
            close(client);
            --m_clients;
        }).detach();
    }
}

void IndexService::serve(int client)
{
    auto receive = [client](void *data, size_t size) {
        return size == 0 || recv(client, data, size, MSG_WAITALL) == static_cast<ssize_t>(size);
    };
    std::string folder, term;
    bool includeHidden = false;
    unsigned options = 0;
    while (true) {
        char type;
        uint32_t length;
        if (!receive(&type, 1) || !receive(&length, sizeof(length)) || length > 65536) {
            return;
        }
        std::string data(length, '\0');
        if (!receive(data.data(), length)) {
            return;
        }
        if (type == Protocol::Folder) {
            folder = data;
        } else if (type == Protocol::Term) {
            term = data;
        } else if (type == Protocol::Hidden) {
            includeHidden = data == "1";
        } else if (type == Protocol::Options) {
            options = std::strtoul(data.c_str(), nullptr, 10);
        } else if (type == Protocol::Go) {
            break;
        }
    }

    std::string out;
    auto record = [&out](char type, const std::string &data) {
        const auto length = static_cast<uint32_t>(data.size());
        out.append(1, type).append(reinterpret_cast<const char *>(&length), sizeof(length)).append(data);
    };
    auto flush = [client, &out] {
        for (size_t sent = 0; sent < out.size();) {
            const ssize_t written = ::send(client, out.data() + sent, out.size() - sent, MSG_NOSIGNAL);
            if (written <= 0) {
                return false;
            }
            sent += written;
        }
        out.clear();
        return true;
    };

    struct Source {
        std::shared_ptr<Keeper> keeper;
        std::shared_ptr<FileIndex> index;
        size_t next = 0;
    };
    std::vector<Source> sources;
    for (auto &keeper : keepersFor(folder)) {
        sources.push_back({keeper, nullptr});
    }

    std::unordered_set<std::string> sent;
    std::vector<FileIndex::Match> matches;
    bool busy = true;
    while (busy && !m_stopping) {
        busy = false;
        bool progressed = false;
        for (Source &source : sources) {
            bool scanning;
            const auto index = source.keeper->current(scanning);
            busy = busy || scanning;
            if (!index) {
                continue;
            }
            if (index != source.index) {
                source.index = index;
                source.next = 0;
            }
            uint32_t under = FileIndex::Root;
            if (!folder.empty() && !index->findFolder(withoutSlash(folder), under)) {
                busy = busy || (!index->isComplete() && !index->isCancelled()) && !index->isCancelled();
                continue;
            }
            busy = busy || (!index->isComplete() && !index->isCancelled()) && !index->isCancelled();

            matches.clear();
            const size_t next = index->search(term, includeHidden, source.next, 500, matches, under, options);
            progressed = progressed || next > source.next;
            source.next = next;
            busy = busy || next < index->size();
            for (const FileIndex::Match &match : matches) {
                if (sent.insert(match.path).second) {
                    const Protocol::MatchInfo info{match.size, match.modified, match.mode, match.isLink};
                    record(Protocol::Match, std::string(reinterpret_cast<const char *>(&info), sizeof(info)) + match.path);
                }
            }
            if (!flush()) {
                return; // The search was given up
            }
        }
        if (busy && !progressed) {
            // Wait for the scan, and notice if nobody is listening any more
            pollfd fd{client, POLLIN, 0};
            if (poll(&fd, 1, 30) > 0) {
                return;
            }
        }
    }
    record(Protocol::End, std::string());
    flush();
}
