/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace Search
{

struct IndexOptions {
    bool oneFileSystem = false;
    std::vector<std::string> excludes; // paths, or wildcard patterns for names
};

/**
 * @brief The names of everything below one folder, kept in memory for searching
 * as you type.
 *
 * Only names and whether something is a folder are collected, so a file is
 * never asked for its details while scanning. Folders are read by several
 * threads, which matters most on network shares. All methods are thread safe.
 */
class FileIndex
{
public:
    static constexpr uint32_t Root = UINT32_MAX;
    using Options = IndexOptions;
    /** Called before a folder is read, so it can be watched without missing
     * changes. May be called from several threads at once. */
    using FolderHook = std::function<void(const std::string &path, uint32_t entry)>;

    enum MatchOption : unsigned {
        MatchCase = 1,
        WholeWords = 2,
        MatchPath = 4, // all words are looked for in the whole path
        Regex = 8, // the query is one regular expression
    };

    struct Match {
        std::string path;
        bool isDir;
        bool isLink;
        uint32_t mode; // of the target, for links
        int64_t size;
        int64_t modified; // seconds since 1970
    };

    explicit FileIndex(std::string root, Options options = {}, FolderHook hook = {});
    ~FileIndex();

    void startScan(int threads = 8);
    void cancel();
    /** Waits for the threads of a finished scan to end. */
    void join();
    bool isComplete() const;
    bool isCancelled() const
    {
        return m_cancelled;
    }
    void waitForMore(size_t known) const;
    size_t size() const;
    const std::string &root() const
    {
        return m_root;
    }

    /** Reads the given folders again and takes over what was added or removed.
     * Must not run while a scan is running. */
    void refresh(const std::set<uint32_t> &folders);
    /** Looks up the folder at @p path. @return false if the path is not below the
     * root or not known. */
    bool findFolder(const std::string &path, uint32_t &folder) const;

    /**
     * Appends to @p matches the entries from number @p from onwards whose name
     * matches all words of @p query. A word containing * or ? is a wildcard
     * pattern for the whole name, and a word containing / is matched against the
     * whole path. "a|b" matches either word, "!a" leaves out what matches, and
     * quotes keep spaces, |, !, * and ? as they are.
     * @p options is a combination of MatchOption flags. Without MatchCase, upper
     * and lower case are treated alike.
     *
     * @return the number of the first entry which was not looked at yet.
     */
    size_t search(const std::string &query,
                  bool includeHidden,
                  size_t from,
                  size_t limit,
                  std::vector<Match> &matches,
                  uint32_t under = Root,
                  unsigned options = 0) const;

    /** Gives every folder of the list to the hook, for a list which was loaded rather than
     * scanned. Stops when @p goOn returns false. */
    void visitFolders(const std::function<bool()> &goOn);

    bool save(const std::string &fileName) const;
    bool load(const std::string &fileName);

    static std::string fold(const std::string &text);

private:
    struct Entry {
        int64_t size;
        int64_t modified;
        uint32_t mode;
        uint32_t parent;
        uint32_t name; // offset into m_names
        uint32_t folded; // offset into m_folded
        uint8_t isDir;
        uint8_t flags;
    };
    static constexpr uint8_t Hidden = 1; // the entry itself or one of its parents
    static constexpr uint8_t Deleted = 2;
    static constexpr uint8_t Link = 4;
    struct Found {
        std::string name;
        std::string folded;
        bool isDir;
        bool isLink;
        uint32_t mode;
        int64_t size;
        int64_t modified;
    };

    void scanFolders();
    std::string pathOf(uint32_t index) const;
    bool readFolder(const std::string &path, std::vector<Found> &found) const;
    bool isExcluded(const std::string &path, const char *name) const;

    const std::string m_root;
    const Options m_options;
    const FolderHook m_hook;
    uint64_t m_rootDevice = 0;
    mutable std::mutex m_mutex;
    mutable std::condition_variable_any m_changed;
    std::vector<Entry> m_entries;
    std::string m_names; // zero separated
    std::string m_folded; // zero separated, in the order of m_entries

    struct Folder {
        std::string path;
        uint32_t entry;
        bool isHidden;
    };
    void append(const Folder &folder, const std::vector<Found> &found, std::vector<Folder> &subFolders);
    std::mutex m_queueMutex;
    std::condition_variable_any m_queueChanged;
    std::vector<Folder> m_queue;
    size_t m_queueHead = 0;
    int m_busy = 0;
    std::vector<std::thread> m_threads;
    std::atomic_bool m_cancelled = false;
    std::atomic_bool m_complete = false;
};

} // namespace Search
