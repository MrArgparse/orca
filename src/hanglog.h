/*
 * SPDX-FileCopyrightText: 2026 MrArgparse
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Only on the "timing" branch: writes to /tmp/orca-hang.log what the window's thread was doing
 * whenever it did not answer for a while. No file names and no search text are written.
 */
#pragma once

#include "dolphinmainwindow.h"
#include "views/dolphinview.h"

#include <QDateTime>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <cxxabi.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

namespace HangLog
{
constexpr const char *Path = "/tmp/orca-hang.log";
constexpr int MaxFrames = 48;

inline std::atomic<long long> beat{0};
inline void *frames[MaxFrames];
inline std::atomic<int> frameCount{-1};
inline std::mutex stateMutex;
inline std::string state;

inline long long now()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

inline void takeStack(int)
{
    frameCount.store(backtrace(frames, MaxFrames));
}

inline void write(const std::string &line)
{
    if (FILE *file = fopen(Path, "a")) {
        fprintf(file, "%s  %s\n", QDateTime::currentDateTime().toString(QStringLiteral("hh:mm:ss.zzz")).toUtf8().constData(), line.c_str());
        fclose(file);
    }
}

/** The name of the function at @p address. Run outside the window's thread. */
inline std::string nameOf(void *address)
{
    static std::map<void *, std::string> known;
    if (const auto it = known.find(address); it != known.end()) {
        return it->second;
    }
    Dl_info info{};
    std::string name = "?";
    if (dladdr(address, &info) && info.dli_fname) {
        const std::string module = info.dli_fname;
        const std::string shortModule = module.substr(module.rfind('/') + 1);
        char command[1024];
        snprintf(command, sizeof(command), "addr2line -f -C -e '%s' 0x%zx 2>/dev/null", module.c_str(),
                 size_t(static_cast<char *>(address) - static_cast<char *>(info.dli_fbase)) - 1);
        char line[1024] = "";
        if (FILE *pipe = popen(command, "r")) {
            if (fgets(line, sizeof(line), pipe)) {
                line[strcspn(line, "\n")] = 0;
            }
            pclose(pipe);
        }
        if (line[0] && line[0] != '?') {
            name = line;
        } else if (info.dli_sname) {
            int status = 0;
            char *readable = abi::__cxa_demangle(info.dli_sname, nullptr, nullptr, &status);
            name = status == 0 ? readable : info.dli_sname;
            free(readable);
        }
        name = shortModule + "  " + name.substr(0, 200);
    }
    known.emplace(address, name);
    return name;
}

inline void watch(pthread_t window)
{
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const long long since = beat.load();
        if (now() - since < 300) {
            continue;
        }
        std::string before;
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            before = state;
        }
        std::vector<std::vector<void *>> stacks;
        while (beat.load() == since) {
            if (stacks.size() < 12) {
                frameCount.store(-1);
                pthread_kill(window, SIGUSR2);
                for (int i = 0; i < 100 && frameCount.load() < 0; ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                const int count = frameCount.load();
                if (count > 2) {
                    stacks.emplace_back(frames + 2, frames + count); // without the handler itself
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        write("HANG of " + std::to_string(beat.load() - since) + " ms, after: " + before);
        for (size_t s = 0; s < stacks.size(); ++s) {
            write("  sample " + std::to_string(s + 1));
            for (void *address : stacks[s]) {
                write("    " + nameOf(address));
            }
        }
        write("end of hang");
    }
}

inline void start(DolphinMainWindow *window)
{
    void *first[1];
    backtrace(first, 1); // loads what it needs now rather than inside the signal handler
    struct sigaction action {
    };
    action.sa_handler = takeStack;
    action.sa_flags = SA_RESTART;
    sigaction(SIGUSR2, &action, nullptr);

    beat = now();
    auto timer = new QTimer(window);
    QObject::connect(timer, &QTimer::timeout, window, [window, last = 0LL, previous = std::string()]() mutable {
        const long long time = now();
        beat = time;
        if (time - last < 500) {
            return;
        }
        last = time;
        std::string text;
        const auto views = window->findChildren<DolphinView *>();
        for (const DolphinView *view : views) {
            if (!view->isVisible()) {
                continue;
            }
            const char *modes[] = {"icons", "details", "compact"};
            const int mode = view->viewMode();
            text += "[" + view->url().scheme().toStdString() + " " + (mode >= 0 && mode < 3 ? modes[mode] : "other") + " items="
                + std::to_string(view->itemsCount()) + " sort=" + view->sortRole().toStdString() + (view->groupedSorting() ? " grouped" : "")
                + (view->previewsShown() ? " previews" : "") + " columns=" + std::to_string(view->visibleRoles().size()) + "]";
        }
        if (text != previous) {
            previous = text;
            write(text);
        }
        std::lock_guard<std::mutex> lock(stateMutex);
        state = text;
    });
    timer->start(50);
    write("started");
    std::thread(watch, pthread_self()).detach();
}
}
