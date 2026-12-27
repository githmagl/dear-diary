// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Frames for the screenshots: gpu_ext's card grab (the title's next presented frame, read back as RGBA by PengVIn).
#include "internal.h"

#include <windows.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <utility>

namespace ddp {
namespace {

std::mutex g_requestLock;  // one request at a time: the host keeps a single pending one
std::mutex g_lock;         // g_arrived
std::condition_variable g_changed;
uint64_t g_arrived = 0;

uint32_t g_seq = 0;         // under g_requestLock, like everything below
bool g_notifySet = false;
RawFrame g_asked;           // time and position of the outstanding snapshot
uint32_t g_askedSeq = 0;    // 0 = none
RawFrame g_kept[2];         // older, newer

void onReady(uintptr_t) {
    std::lock_guard<std::mutex> lock(g_lock);
    ++g_arrived;
    g_changed.notify_all();
}

uint32_t request() {
    const auto& g = host()->gpu_ext;
    if (!g_notifySet) {
        g.card_grab_set_notify(g.ctx, onReady, 0);
        g_notifySet = true;
    }
    if (++g_seq == 0) g_seq = 1;
    g.card_grab_request_cropped(g.ctx, g_seq, false, nullptr);
    return g_seq;
}

struct Taken {
    uint32_t seq = 0;
    RawFrame frame;
};
void onTake(uintptr_t user, uint32_t seq, uint32_t w, uint32_t h, bool, const uint32_t (*)[4], const uint8_t* rgba, size_t len) {
    auto& t = *reinterpret_cast<Taken*>(user);
    t.seq = seq;
    if (!rgba || w == 0 || h == 0 || w > 16384 || h > 16384 || len < size_t(w) * h * 4) return;
    try {
        t.frame.bgra.resize(size_t(w) * h * 4);
    } catch (...) {
        return;
    }
    uint8_t* out = t.frame.bgra.data();
    for (size_t i = 0, n = size_t(w) * h * 4; i < n; i += 4) {
        out[i] = rgba[i + 2];
        out[i + 1] = rgba[i + 1];
        out[i + 2] = rgba[i];
        out[i + 3] = 255;
    }
    t.frame.w = int(w);
    t.frame.h = int(h);
}
bool take(Taken& t) {
    const auto& g = host()->gpu_ext;
    return g.card_grab_has_ready(g.ctx) && g.card_grab_take_cropped(g.ctx, onTake, reinterpret_cast<uintptr_t>(&t));
}

// Moves the outstanding snapshot, if it has arrived, to the kept ones.
void collect() {
    Taken t;
    if (!take(t) || t.frame.bgra.empty() || t.seq != g_askedSeq) return;
    t.frame.atMs = g_asked.atMs;
    t.frame.px = g_asked.px;
    t.frame.py = g_asked.py;
    g_kept[0] = std::move(g_kept[1]);
    g_kept[1] = std::move(t.frame);
    g_askedSeq = 0;
}

}  // namespace

bool grabFrame(RawFrame& out) {
    if (!host()) return false;
    std::lock_guard<std::mutex> only(g_requestLock);
    collect();
    g_askedSeq = 0;
    const uint64_t start = GetTickCount64();
    const uint32_t seq = request();
    for (;;) {
        uint64_t seen;
        {
            std::lock_guard<std::mutex> lock(g_lock);
            seen = g_arrived;
        }
        Taken t;
        if (take(t) && t.seq == seq) {
            if (t.frame.bgra.empty()) return false;
            out = std::move(t.frame);
            out.atMs = start;
            return true;
        }
        const uint64_t spent = GetTickCount64() - start;
        if (spent >= 1500) return false;
        std::unique_lock<std::mutex> lock(g_lock);
        g_changed.wait_for(lock, std::chrono::milliseconds(50), [seen] { return g_arrived != seen; });
    }
}

void requestSnapshot(float px, float py) {
    if (!host()) return;
    std::lock_guard<std::mutex> only(g_requestLock);
    collect();
    g_asked.atMs = GetTickCount64();
    g_asked.px = px;
    g_asked.py = py;
    g_askedSeq = request();
}

std::vector<RawFrame> takeSnapshots() {
    std::vector<RawFrame> out;
    if (!host()) return out;
    std::lock_guard<std::mutex> only(g_requestLock);
    collect();
    for (RawFrame& f : g_kept) {
        if (!f.bgra.empty()) out.push_back(std::move(f));
        f = RawFrame{};
    }
    return out;
}

}  // namespace ddp
