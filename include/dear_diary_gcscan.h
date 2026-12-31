// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// A scan of the script GC heap (up to 256 MB) spread over many frames.
//
// It runs on the script fiber, where a whole pass in one go is a visible stutter: each step stops once its time is
// spent and the next one goes on from there. Portable: memory and clock come from the caller.
#pragma once

#include <algorithm>
#include <cstdint>

namespace deardiary_gcscan {

constexpr uintptr_t kChunk = 0x20000;       // 128 KB between two looks at the clock
constexpr uintptr_t kObjectSize = 0x30;     // bytes of a descriptor that are read
constexpr uint64_t kStepBudgetUs = 400;

enum class Step { More, Hit, Done };

struct Region { uintptr_t end = 0; bool usable = false; };

struct Cursor {
    uintptr_t start = 0, end = 0, at = 0;
    void begin(uintptr_t heapStart, uintptr_t heapEnd) { start = at = heapStart; end = heapEnd; }
};

// query(address, Region&): region holding the address, false when unknown (the pass ends).
// scan(p0, p1): looks at every object that lies in [p0, p1), true to stop the pass there.
// nowUs(): monotonic microseconds. At least one chunk is done per step, whatever the clock says.
template <class Query, class Scan, class Clock>
Step step(Cursor& c, uint64_t budgetUs, Query query, Scan scan, Clock nowUs) {
    const uint64_t t0 = nowUs();
    while (c.at < c.end && c.end - c.at >= kObjectSize) {
        Region r;
        if (!query(c.at, r)) return Step::Done;
        const uintptr_t regionEnd = std::min(r.end, c.end);
        if (regionEnd <= c.at) return Step::Done;
        uintptr_t next = regionEnd;
        if (r.usable) {
            if (regionEnd - c.at > kChunk) next = c.at + kChunk;
            // An object that starts in this chunk may end in the next one.
            if (scan(c.at, std::min(regionEnd, next + kObjectSize - 8))) return Step::Hit;
        }
        c.at = next;
        if (nowUs() - t0 >= budgetUs) return c.at < c.end ? Step::More : Step::Done;
    }
    return Step::Done;
}

// Address ranges already seen readable. The system walks every page up to the end of a region to describe it, and the
// script threads live in one of about 400 MB: asking again before each small read adds up to a stutter of its own.
struct KnownRanges {
    static constexpr int kSlots = 4;
    uintptr_t lo[kSlots] = {}, hi[kSlots] = {};
    int next = 0;

    bool has(uintptr_t at, uintptr_t size) const {
        for (int i = 0; i < kSlots; ++i)
            if (at >= lo[i] && at < hi[i] && size <= hi[i] - at) return true;
        return false;
    }
    void add(uintptr_t from, uintptr_t to) {
        if (from >= to) return;
        for (int i = 0; i < kSlots; ++i) {
            if (lo[i] < hi[i] && from <= hi[i] && to >= lo[i]) {  // the same region, asked from another address
                lo[i] = std::min(lo[i], from);
                hi[i] = std::max(hi[i], to);
                return;
            }
        }
        lo[next] = from;
        hi[next] = to;
        next = (next + 1) % kSlots;
    }
    void clear() { *this = KnownRanges{}; }
};

}  // namespace deardiary_gcscan
