// SPDX-License-Identifier: GPL-2.0-or-later
// lbppc (debug): switches read while the game runs from the text file LBPPC_LIVE_FILE (re-read every
// 300 ms), one "name=value" per line. Values are hex; lists are comma separated. Without the
// variable every switch keeps its default and nothing is read.
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "common/types.h"

namespace LbppcLive {

struct State {
    std::mutex mutex;
    std::map<std::string, std::string> values;
    std::atomic<s64> next{0};
    std::atomic<u32> generation{0};
};

inline State& GetState() {
    static State state;
    return state;
}

inline const char* File() {
    static const char* file = std::getenv("LBPPC_LIVE_FILE");
    return file;
}

/// Re-reads the file when it is due. Cheap otherwise (one atomic load).
inline void Refresh() {
    const char* file = File();
    if (!file) {
        return;
    }
    auto& st = GetState();
    const s64 now = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count();
    s64 due = st.next.load(std::memory_order_relaxed);
    if (now < due || !st.next.compare_exchange_strong(due, now + 300)) {
        return;
    }
    std::map<std::string, std::string> values;
    if (FILE* f = std::fopen(file, "rb")) {
        char line[512];
        while (std::fgets(line, sizeof(line), f)) {
            char* eq = std::strchr(line, '=');
            if (!eq) {
                continue;
            }
            *eq = 0;
            std::string key = line;
            std::string value = eq + 1;
            while (!value.empty() && (value.back() == '\n' || value.back() == '\r' ||
                                      value.back() == ' ')) {
                value.pop_back();
            }
            values[key] = value;
        }
        std::fclose(f);
    }
    std::scoped_lock lock{st.mutex};
    if (values != st.values) {
        st.values = std::move(values);
        st.generation.fetch_add(1);
        std::string text;
        for (const auto& [k, v] : st.values) {
            text += " " + k + "=" + v;
        }
        std::printf("Live switches:%s\n", text.c_str());
        std::fflush(stdout);
    }
}

inline std::string Get(const char* name) {
    if (!File()) {
        return {};
    }
    Refresh();
    auto& st = GetState();
    std::scoped_lock lock{st.mutex};
    const auto it = st.values.find(name);
    return it == st.values.end() ? std::string{} : it->second;
}

inline u64 Value(const char* name, u64 fallback = 0) {
    const std::string v = Get(name);
    return v.empty() ? fallback : std::strtoull(v.c_str(), nullptr, 16);
}

/// True when the hex list `name` contains `value`. Cached per generation of the file.
inline bool ListHas(const char* name, u32 value) {
    if (!File()) {
        return false;
    }
    const std::string v = Get(name);
    if (v.empty()) {
        return false;
    }
    const char* p = v.c_str();
    while (*p) {
        char* end = nullptr;
        const u32 item = u32(std::strtoull(p, &end, 16));
        if (end == p) {
            break;
        }
        if (item == value) {
            return true;
        }
        p = *end == ',' ? end + 1 : end;
    }
    return false;
}

} // namespace LbppcLive
