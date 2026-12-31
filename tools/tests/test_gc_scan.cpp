// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// include/dear_diary_gcscan.h: a step keeps to its time, and all steps together miss no object.
// Run: tools/tests/run_gc_scan.sh
#include "dear_diary_gcscan.h"

#include <cstdio>
#include <vector>

using namespace deardiary_gcscan;

static int g_fail = 0, g_ok = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) {                                                              \
            ++g_ok;                                                              \
        } else {                                                                 \
            ++g_fail;                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

namespace {
constexpr uintptr_t kBase = 0x100000;
struct Heap {
    struct Part { uintptr_t end; bool usable; };
    std::vector<Part> parts;
    uint64_t clock = 0;
    uint64_t chunkUs = 100;      // cost of one scanned range
    uintptr_t object = 0;        // address of the object looked for (0 = none)
    uintptr_t largest = 0;
    bool touchedUnusable = false;
    int visits = 0;              // how many ranges held the whole object

    Step run(Cursor& c, uint64_t budget) {
        return step(
            c, budget,
            [&](uintptr_t at, Region& r) {
                for (const Part& p : parts)
                    if (at < p.end) {
                        r.end = p.end;
                        r.usable = p.usable;
                        return true;
                    }
                return false;
            },
            [&](uintptr_t p0, uintptr_t p1) {
                clock += chunkUs;
                largest = std::max(largest, p1 - p0);
                uintptr_t from = kBase;
                for (const Part& p : parts) {
                    if (!p.usable && p0 < p.end && p1 > from) touchedUnusable = true;
                    from = p.end;
                }
                if (object && object >= p0 && object + kObjectSize <= p1) {
                    ++visits;
                    return true;
                }
                return false;
            },
            [&] { return clock; });
    }
};
}  // namespace

int main() {
    const uintptr_t size = 0x10000000;  // the largest heap accepted
    {
        Heap h;
        h.parts = {{kBase + size, true}};
        Cursor c;
        c.begin(kBase, kBase + size);
        int steps = 1;
        uint64_t worst = 0;
        for (;; ++steps) {
            const uint64_t t = h.clock;
            const Step s = h.run(c, 400);
            worst = std::max(worst, h.clock - t);
            if (s != Step::More) {
                CHECK(s == Step::Done);
                break;
            }
        }
        CHECK(worst <= 400);  // was the whole heap in one frame
        CHECK(steps == int(size / kChunk / 4));
        CHECK(h.largest <= kChunk + kObjectSize);
    }
    // Found wherever it starts, also across two chunks, and by one range only
    for (uintptr_t off = kChunk - 0x40; off <= kChunk + 0x10; off += 8) {
        Heap h;
        h.parts = {{kBase + 4 * kChunk, true}};
        h.object = kBase + off;
        Cursor c;
        c.begin(kBase, kBase + 4 * kChunk);
        Step s;
        while ((s = h.run(c, 1)) == Step::More) {}
        CHECK(s == Step::Hit);
        CHECK(h.visits == 1);
    }
    {
        // Unusable parts are skipped, never read; the last object of the heap is still seen
        Heap h;
        const uintptr_t end = kBase + 0x90000;
        h.parts = {{kBase + 0x10000, true}, {kBase + 0x50000, false}, {end, true}};
        h.object = end - kObjectSize;
        Cursor c;
        c.begin(kBase, end);
        Step s;
        while ((s = h.run(c, 1)) == Step::More) {}
        CHECK(s == Step::Hit);
        CHECK(!h.touchedUnusable);
    }
    {
        // A slow machine still goes forward: one chunk per step
        Heap h;
        h.chunkUs = 50000;
        h.parts = {{kBase + 3 * kChunk, true}};
        Cursor c;
        c.begin(kBase, kBase + 3 * kChunk);
        CHECK(h.run(c, 400) == Step::More);
        CHECK(h.run(c, 400) == Step::More);
        CHECK(h.run(c, 400) == Step::Done);
    }
    {
        // Unknown memory and an empty heap end the pass
        Heap h;
        Cursor c;
        c.begin(kBase, kBase + kChunk);
        CHECK(h.run(c, 400) == Step::Done);
        c.begin(kBase, kBase);
        CHECK(h.run(c, 400) == Step::Done);
    }
    {
        // Ranges already seen readable: bounds, joining, forgetting the oldest
        KnownRanges k;
        CHECK(!k.has(0, 1));
        CHECK(!k.has(0x5000, 8));
        k.add(0x5000, 0x9000);
        CHECK(k.has(0x5000, 8) && k.has(0x8FF8, 8));
        CHECK(!k.has(0x8FF9, 8) && !k.has(0x4FF8, 8) && !k.has(0x9000, 1));
        CHECK(!k.has(0x8000, ~uintptr_t(0)));
        k.add(0x2000, 0x9000);  // asked from an address before the first one
        CHECK(k.has(0x2000, 0x7000) && k.next == 1);
        for (uintptr_t i = 1; i <= 4; ++i) k.add(i * 0x100000, i * 0x100000 + 0x1000);
        CHECK(!k.has(0x5000, 8) && k.has(0x400000, 8) && k.has(0x100000, 8));
        k.add(0x10, 0x10);
        CHECK(!k.has(0x10, 1));
        k.clear();
        CHECK(!k.has(0x400000, 8));
    }
    std::fprintf(stderr, "%d ok, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
