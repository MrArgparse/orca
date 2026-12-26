/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "fileindex.h"

#include <QRegularExpression>
#include <QString>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <unordered_map>

#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <sys/stat.h>

using namespace Search;

namespace
{
constexpr char Magic[8] = {'o', 'r', 'c', 'a', 'i', 'd', 'x', '2'};
}

FileIndex::FileIndex(std::string root, Options options, FolderHook hook)
    : m_root(std::move(root))
    , m_options(std::move(options))
    , m_hook(std::move(hook))
{
    struct stat info;
    if (stat(m_root.c_str(), &info) == 0) {
        m_rootDevice = info.st_dev;
    }
}

FileIndex::~FileIndex()
{
    cancel();
}

std::string FileIndex::fold(const std::string &text)
{
    std::string folded = text;
    for (char &c : folded) {
        if (static_cast<unsigned char>(c) >= 128) {
            return QString::fromUtf8(text.data(), text.size()).toCaseFolded().toStdString();
        }
        if (c >= 'A' && c <= 'Z') {
            c += 'a' - 'A';
        }
    }
    return folded;
}

void FileIndex::startScan(int threads)
{
    m_queue.push_back({m_root, Root, false});
    for (int i = 0; i < threads; ++i) {
        m_threads.emplace_back(&FileIndex::scanFolders, this);
    }
}

void FileIndex::join()
{
    for (std::thread &thread : m_threads) {
        thread.join();
    }
    m_threads.clear();
}

void FileIndex::cancel()
{
    m_cancelled = true;
    {
        std::lock_guard lock(m_queueMutex);
        m_queueChanged.notify_all();
    }
    join();
}

bool FileIndex::isComplete() const
{
    return m_complete;
}

void FileIndex::waitForMore(size_t known) const
{
    std::unique_lock lock(m_mutex);
    m_changed.wait_for(lock, std::chrono::milliseconds(50), [this, known] {
        return m_complete || m_entries.size() > known;
    });
}

size_t FileIndex::size() const
{
    std::lock_guard lock(m_mutex);
    return m_entries.size();
}

bool FileIndex::isExcluded(const std::string &path, const char *name) const
{
    // Kernel file systems have no files anybody searches for
    if (path == "/proc" || path == "/sys" || path == "/dev") {
        return true;
    }
    for (const std::string &exclude : m_options.excludes) {
        if (!exclude.empty() && exclude.front() == '/' ? path == exclude : fnmatch(exclude.c_str(), name, 0) == 0) {
            return true;
        }
    }
    return false;
}

bool FileIndex::readFolder(const std::string &path, std::vector<Found> &found) const
{
    found.clear();
    DIR *dir = opendir(path.c_str());
    if (!dir) {
        return false;
    }
    std::string fullPath = path;
    if (fullPath.back() != '/') {
        fullPath += '/';
    }
    const size_t prefix = fullPath.size();

    while (const dirent *entry = readdir(dir)) {
        const char *name = entry->d_name;
        if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
            continue;
        }
        fullPath.resize(prefix);
        fullPath += name;
        if (!isExcluded(fullPath, name)) {
            struct stat info = {};
            if (fstatat(dirfd(dir), name, &info, AT_SYMLINK_NOFOLLOW) != 0) {
                continue; // gone already
            }
            const bool isLink = S_ISLNK(info.st_mode);
            const bool isDir = S_ISDIR(info.st_mode); // links are not followed
            struct stat target;
            if (isLink && fstatat(dirfd(dir), name, &target, 0) == 0) {
                info = target;
            }
            found.push_back({name, fold(name), isDir, isLink, info.st_mode, info.st_size, info.st_mtime});
        }
        if (m_cancelled) {
            break;
        }
    }
    closedir(dir);
    return true;
}

// m_mutex must be held
void FileIndex::append(const Folder &folder, const std::vector<Found> &found, std::vector<Folder> &subFolders)
{
    for (const Found &item : found) {
        const bool isHidden = folder.isHidden || item.name[0] == '.';
        const auto index = static_cast<uint32_t>(m_entries.size());
        m_entries.push_back({item.size,
                             item.modified,
                             item.mode,
                             folder.entry,
                             static_cast<uint32_t>(m_names.size()),
                             static_cast<uint32_t>(m_folded.size()),
                             item.isDir,
                             static_cast<uint8_t>((isHidden ? Hidden : 0) | (item.isLink ? Link : 0))});
        m_names.append(item.name).push_back('\0');
        m_folded.append(item.folded).push_back('\0');
        if (item.isDir) {
            std::string path = folder.path;
            if (path.back() != '/') {
                path += '/';
            }
            path += item.name;
            struct stat info;
            if (!m_options.oneFileSystem || (lstat(path.c_str(), &info) == 0 && info.st_dev == m_rootDevice)) {
                subFolders.push_back({std::move(path), index, isHidden});
            }
        }
    }
}

void FileIndex::scanFolders()
{
    std::vector<Found> found;

    while (true) {
        Folder folder;
        {
            std::unique_lock lock(m_queueMutex);
            m_queueChanged.wait(lock, [this] {
                return m_cancelled || m_queueHead < m_queue.size() || m_busy == 0;
            });
            if (m_cancelled || m_queueHead == m_queue.size()) {
                break;
            }
            // First in, first out, so what is close to the start folder is found
            // first
            folder = std::move(m_queue[m_queueHead++]);
            ++m_busy;
        }

        if (m_hook) {
            m_hook(folder.path, folder.entry);
        }
        readFolder(folder.path, found);

        std::vector<Folder> subFolders;
        {
            std::lock_guard lock(m_mutex);
            append(folder, found, subFolders);
        }
        m_changed.notify_all();

        {
            std::lock_guard lock(m_queueMutex);
            for (Folder &subFolder : subFolders) {
                m_queue.push_back(std::move(subFolder));
            }
            --m_busy;
            if (m_busy == 0 && m_queueHead == m_queue.size() && !m_cancelled) {
                m_complete = true;
                m_queue.clear();
                m_queueHead = 0;
                m_changed.notify_all();
            }
        }
        m_queueChanged.notify_all();
    }
}

void FileIndex::refresh(const std::set<uint32_t> &folders)
{
    // What the folders held until now
    std::unordered_map<uint32_t, std::unordered_map<std::string, uint32_t>> known;
    std::vector<Folder> pending;
    {
        std::lock_guard lock(m_mutex);
        for (uint32_t folder : folders) {
            bool gone = false;
            for (uint32_t i = folder; i != Root && i < m_entries.size(); i = m_entries[i].parent) {
                gone = gone || (m_entries[i].flags & Deleted);
            }
            if (!gone && (folder == Root || folder < m_entries.size())) {
                known[folder];
                pending.push_back({folder == Root ? m_root : pathOf(folder), folder, folder != Root && (m_entries[folder].flags & Hidden)});
            }
        }
        for (uint32_t i = 0; i < m_entries.size(); ++i) {
            const auto it = known.find(m_entries[i].parent);
            if (it != known.end() && !(m_entries[i].flags & Deleted)) {
                it->second.emplace(m_names.data() + m_entries[i].name, i);
            }
        }
    }

    std::vector<Found> found;
    for (size_t next = 0; next < pending.size() && !m_cancelled; ++next) {
        const Folder folder = pending[next];
        if (m_hook) {
            m_hook(folder.path, folder.entry);
        }
        const bool readable = readFolder(folder.path, found);

        std::lock_guard lock(m_mutex);
        auto &before = known[folder.entry];
        std::vector<Found> added;
        for (const Found &item : found) {
            const auto it = before.find(item.name);
            if (it != before.end() && m_entries[it->second].isDir == item.isDir) {
                Entry &entry = m_entries[it->second];
                entry.mode = item.mode;
                entry.flags = item.isLink ? entry.flags | Link : entry.flags & ~Link;
                entry.size = item.size;
                entry.modified = item.modified;
                before.erase(it);
            } else {
                added.push_back(item);
            }
        }
        if (readable || folder.entry != Root) {
            for (const auto &[name, index] : before) {
                m_entries[index].flags |= Deleted;
            }
        }
        append(folder, added, pending);
    }
    m_changed.notify_all();
}

void FileIndex::visitFolders(const std::function<bool()> &goOn)
{
    if (!m_hook) {
        return;
    }
    std::vector<std::pair<std::string, uint32_t>> folders{{m_root, Root}};
    {
        std::lock_guard lock(m_mutex);
        std::vector<bool> gone(m_entries.size());
        for (uint32_t i = 0; i < m_entries.size(); ++i) {
            const Entry &entry = m_entries[i];
            // Parents come before their contents
            gone[i] = (entry.flags & Deleted) || (entry.parent != Root && gone[entry.parent]);
            if (!gone[i] && entry.isDir && !(entry.flags & Link)) {
                folders.emplace_back(pathOf(i), i);
            }
        }
    }
    for (const auto &[path, entry] : folders) {
        if (!goOn()) {
            return;
        }
        struct stat info;
        if (m_options.oneFileSystem && entry != Root && (lstat(path.c_str(), &info) != 0 || info.st_dev != m_rootDevice)) {
            continue;
        }
        m_hook(path, entry);
    }
}

bool FileIndex::findFolder(const std::string &path, uint32_t &folder) const
{
    std::string root = m_root;
    if (root.back() != '/') {
        root += '/';
    }
    if (path == m_root || path + '/' == root) {
        folder = Root;
        return true;
    }
    if (path.compare(0, root.size(), root) != 0) {
        return false;
    }

    std::lock_guard lock(m_mutex);
    uint32_t current = Root;
    size_t from = 0;
    for (size_t start = root.size(); start < path.size();) {
        size_t end = path.find('/', start);
        if (end == std::string::npos) {
            end = path.size();
        }
        const std::string name = path.substr(start, end - start);
        bool ok = false;
        // Folders come before their contents, so the search can go on where it is
        for (size_t i = from; i < m_entries.size(); ++i) {
            const Entry &entry = m_entries[i];
            if (entry.parent == current && entry.isDir && !(entry.flags & Deleted) && name == m_names.data() + entry.name) {
                current = static_cast<uint32_t>(i);
                from = i + 1;
                ok = true;
                break;
            }
        }
        if (!ok) {
            return false;
        }
        start = end + 1;
    }
    folder = current;
    return true;
}

std::string FileIndex::pathOf(uint32_t index) const
{
    std::vector<uint32_t> chain;
    for (uint32_t i = index; i != Root; i = m_entries[i].parent) {
        chain.push_back(i);
    }
    std::string path = m_root;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (path.back() != '/') {
            path += '/';
        }
        path += m_names.data() + m_entries[*it].name;
    }
    return path;
}

namespace
{
/** Whether @p word stands on its own somewhere in @p text, not as part of a
 * longer word. */
bool containsWord(const char *text, const std::string &word)
{
    // Bytes of letters outside of ASCII count as letters
    auto isLetter = [](char c) {
        return (c & 0x80) || std::isalnum(static_cast<unsigned char>(c));
    };
    for (const char *hit = strstr(text, word.c_str()); hit; hit = strstr(hit + 1, word.c_str())) {
        if ((hit == text || !isLetter(hit[-1]) || !isLetter(*hit)) && (!isLetter(hit[word.size()]) || !isLetter(hit[word.size() - 1]))) {
            return true;
        }
    }
    return false;
}

struct Term {
    std::string text; // what was typed, without the quotes and the !
    std::string pattern; // the same for fnmatch(), with what was quoted taken literally
    bool isPattern = false; // has a * or ? outside of quotes
    bool negated = false;
};

/**
 * Splits what was typed: spaces separate words which all have to match, "|" offers one word or
 * another and binds tighter than a space, "!" in front of a word leaves matches out, and quotes
 * keep spaces and these signs as they are.
 */
std::vector<std::vector<Term>> parseTerms(const std::string &query)
{
    std::vector<std::vector<Term>> groups;
    Term term;
    bool quoted = false;
    bool either = false; // a | came since the last word
    auto finish = [&] {
        if (!term.text.empty()) {
            if (!either || groups.empty()) {
                groups.emplace_back();
            }
            groups.back().push_back(std::move(term));
            either = false;
        }
        term = Term();
    };
    for (const char c : query) {
        if (c == '"') {
            quoted = !quoted;
        } else if (!quoted && c == ' ') {
            finish();
        } else if (!quoted && c == '|') {
            finish();
            either = true;
        } else if (!quoted && c == '!' && term.text.empty() && !term.negated) {
            term.negated = true;
        } else {
            term.text += c;
            if (quoted && (c == '*' || c == '?' || c == '[' || c == '\\')) {
                term.pattern += '\\';
            }
            term.pattern += c;
            term.isPattern = term.isPattern || (!quoted && (c == '*' || c == '?'));
        }
    }
    finish();
    return groups;
}
} // namespace

size_t
FileIndex::search(const std::string &query, bool includeHidden, size_t from, size_t limit, std::vector<Match> &matches, uint32_t under, unsigned options) const
{
    const QString text = QString::fromUtf8(query.data(), query.size());
    const bool caseSensitive = options & MatchCase;
    const bool wholeWords = options & WholeWords;
    const bool regex = options & Regex;

    struct Word {
        std::string text;
        bool isPath;
        bool isPattern;
        bool negated;
    };
    std::vector<std::vector<Word>> words; // every group has to match, with any one of its words
    std::string first; // a part of the name every match has, to look for quickly
    QRegularExpression expression;
    const bool pathRegex = regex && ((options & MatchPath) || query.find('/') != std::string::npos);
    if (regex) {
        expression.setPattern(wholeWords ? QStringLiteral("\\b(?:%1)\\b").arg(text) : text);
        if (!caseSensitive) {
            expression.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
        }
        if (!expression.isValid()) {
            return size();
        }
    } else {
        for (const std::vector<Term> &group : parseTerms(query)) {
            std::vector<Word> any;
            for (const Term &term : group) {
                std::string word = term.isPattern ? term.pattern : term.text;
                const bool isPath = (options & MatchPath) || term.text.find('/') != std::string::npos;
                if (group.size() == 1 && !term.negated && !isPath && !term.isPattern) {
                    const std::string folded = fold(word);
                    if (folded.size() > first.size()) {
                        first = folded;
                    }
                }
                if (!caseSensitive) {
                    word = fold(word);
                }
                if (isPath && term.isPattern && word.front() != '/' && word.front() != '*') {
                    word.insert(word.begin(), '*');
                }
                any.push_back({std::move(word), isPath, term.isPattern, term.negated});
            }
            words.push_back(std::move(any));
        }
    }

    std::lock_guard lock(m_mutex);
    const size_t count = m_entries.size();
    if (from >= count || (!regex && words.empty())) {
        return count;
    }

    // Folder paths are only put together once
    std::unordered_map<uint32_t, std::string> folderPaths;
    auto wholePath = [&](const Entry &entry, const char *name) {
        auto it = folderPaths.find(entry.parent);
        if (it == folderPaths.end()) {
            std::string path = entry.parent == Root ? m_root : pathOf(entry.parent);
            if (!regex && !caseSensitive) {
                path = fold(path);
            }
            if (path.empty() || path.back() != '/') {
                path += '/';
            }
            it = folderPaths.emplace(entry.parent, std::move(path)).first;
        }
        return it->second + name;
    };

    auto isMatch = [&](const Entry &entry) {
        if (regex) {
            const char *name = m_names.data() + entry.name;
            return expression.match(pathRegex ? QString::fromStdString(wholePath(entry, name)) : QString::fromUtf8(name)).hasMatch();
        }
        const char *name = caseSensitive ? m_names.data() + entry.name : m_folded.data() + entry.folded;
        auto has = [&](const Word &word) {
            std::string path;
            if (word.isPath) {
                path = wholePath(entry, name);
            }
            const char *subject = word.isPath ? path.c_str() : name;
            const bool found = word.isPattern ? fnmatch(word.text.c_str(), subject, 0) == 0
                : wholeWords                  ? containsWord(subject, word.text)
                                              : strstr(subject, word.text.c_str()) != nullptr;
            return found != word.negated;
        };
        return std::all_of(words.begin(), words.end(), [&](const std::vector<Word> &any) {
            return std::any_of(any.begin(), any.end(), has);
        });
    };

    auto accept = [&](size_t index) {
        const Entry &entry = m_entries[index];
        if ((entry.flags & Deleted) || (under == Root && (entry.flags & Hidden) && !includeHidden) || !isMatch(entry)) {
            return;
        }
        // Only the parts below the folder searched from count as hidden
        bool isHidden = false;
        uint32_t parent = static_cast<uint32_t>(index);
        for (; parent != under && parent != Root; parent = m_entries[parent].parent) {
            if (m_entries[parent].flags & Deleted) {
                return;
            }
            isHidden = isHidden || m_names[m_entries[parent].name] == '.';
        }
        if (parent != under || (isHidden && !includeHidden)) {
            return;
        }
        matches.push_back({pathOf(index), entry.isDir != 0, (entry.flags & Link) != 0, entry.mode, entry.size, entry.modified});
    };

    if (first.empty()) {
        for (size_t i = from; i < count; ++i) {
            accept(i);
            if (matches.size() >= limit) {
                return i + 1;
            }
        }
        return count;
    }

    // All names lie in one block of memory, so look through it for the longest
    // word in one go
    const char *const begin = m_folded.data();
    const char *const end = begin + m_folded.size();
    const char *position = begin + m_entries[from].folded;
    size_t index = from;
    while (position < end) {
        const auto hit = static_cast<const char *>(memmem(position, end - position, first.data(), first.size()));
        if (!hit) {
            break;
        }
        const auto offset = static_cast<uint32_t>(hit - begin);
        index = std::upper_bound(m_entries.begin() + index,
                                 m_entries.end(),
                                 offset,
                                 [](uint32_t value, const Entry &entry) {
                                     return value < entry.folded;
                                 })
            - m_entries.begin() - 1;
        accept(index);
        if (matches.size() >= limit) {
            return index + 1;
        }
        if (++index == count) {
            break;
        }
        position = begin + m_entries[index].folded;
    }
    return count;
}

bool FileIndex::save(const std::string &fileName) const
{
    const std::string temporary = fileName + ".new";
    FILE *file = fopen(temporary.c_str(), "wbe");
    if (!file) {
        return false;
    }
    // The list shows which files somebody has, so only they may read it
    fchmod(fileno(file), 0600);

    std::lock_guard lock(m_mutex);
    const uint64_t sizes[] = {m_root.size(), m_entries.size(), m_names.size(), m_folded.size()};
    auto write = [file](const void *data, size_t size) {
        return size == 0 || fwrite(data, size, 1, file) == 1;
    };
    bool ok = write(Magic, sizeof(Magic)) && write(sizes, sizeof(sizes)) && write(m_root.data(), m_root.size())
        && write(m_entries.data(), m_entries.size() * sizeof(Entry)) && write(m_names.data(), m_names.size()) && write(m_folded.data(), m_folded.size());
    ok = fclose(file) == 0 && ok;
    return ok && rename(temporary.c_str(), fileName.c_str()) == 0;
}

bool FileIndex::load(const std::string &fileName)
{
    FILE *file = fopen(fileName.c_str(), "rbe");
    if (!file) {
        return false;
    }
    auto read = [file](void *data, size_t size) {
        return size == 0 || fread(data, size, 1, file) == 1;
    };

    char magic[sizeof(Magic)];
    uint64_t sizes[4];
    struct stat info;
    std::vector<Entry> entries;
    std::string root, names, folded;
    bool ok = fstat(fileno(file), &info) == 0 && read(magic, sizeof(magic)) && memcmp(magic, Magic, sizeof(Magic)) == 0 && read(sizes, sizeof(sizes));
    for (int i = 0; ok && i < 4; ++i) {
        ok = sizes[i] <= static_cast<uint64_t>(info.st_size);
    }
    if (ok) {
        root.resize(sizes[0]);
        entries.resize(sizes[1]);
        names.resize(sizes[2]);
        folded.resize(sizes[3]);
        ok = read(root.data(), root.size()) && read(entries.data(), entries.size() * sizeof(Entry)) && read(names.data(), names.size())
            && read(folded.data(), folded.size()) && root == m_root && (names.empty() || names.back() == '\0') && (folded.empty() || folded.back() == '\0');
    }
    fclose(file);

    // A damaged file must not lead to reading outside of the lists
    for (size_t i = 0; ok && i < entries.size(); ++i) {
        const Entry &entry = entries[i];
        ok = (entry.parent == Root || entry.parent < i) && entry.name < names.size() && entry.folded < folded.size()
            && (i == 0 || entry.folded > entries[i - 1].folded);
    }
    if (!ok) {
        return false;
    }

    std::lock_guard lock(m_mutex);
    m_entries = std::move(entries);
    m_names = std::move(names);
    m_folded = std::move(folded);
    m_complete = true;
    return true;
}
