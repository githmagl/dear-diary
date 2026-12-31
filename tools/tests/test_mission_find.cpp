// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// include/dear_diary_missionfind.h: which live script is the mission, and when the heap search may run.
#include "dear_diary_missionfind.h"

#include <cstdio>

using namespace deardiary_missionfind;

static int g_ok = 0, g_fail = 0;
#define CHECK(c) ((c) ? (void)++g_ok : (void)(++g_fail, std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c)))

namespace {
// Polls at 5 Hz for `ms`; true when the window closed on the way.
bool play(SearchWindow& w, uint64_t& now, uint64_t ms, bool real) {
    bool closed = false;
    for (uint64_t t = 0; t < ms; t += 200) {
        now += 200;
        closed = w.tick(now, real) || closed;
    }
    return closed;
}
}  // namespace

int main() {
    {
        // The mission is the live script that owns the checkpoint, not any script of the catalog
        MissionCatalog c;
        c.add(0xB87825F4, {0x33824F3B, 0x712848FA});
        c.add(0x68F2E830, {0xDA8F5F53, 0x5D40B28D});
        c.add(0xBEC8F987, {0xDA8F5F53, 0x8636F504});
        c.add(0, {0x1});
        CHECK(c.size() == 3);
        const Thread roam[] = {{1, 0x5B5EEFFE}, {7, 0x68F2E830}, {0, 0}};
        CHECK(c.find(roam, 3, 0).tid == 0);
        CHECK(c.find(roam, 3, 0x505C423A).tid == 0);  // a value no mission has
        CHECK(c.find(roam, 3, 0x712848FA).tid == 0);  // left behind by a mission that is over
        const Thread mission[] = {{1, 0x5B5EEFFE}, {7, 0x68F2E830}, {38, 0xB87825F4}};
        const Thread hit = c.find(mission, 3, 0x712848FA);
        CHECK(hit.tid == 38 && hit.script == 0xB87825F4);
        const Thread two[] = {{7, 0x68F2E830}, {8, 0xBEC8F987}};
        CHECK(c.find(two, 2, 0xDA8F5F53).tid == 0);   // shared name, two candidates: no guess
        CHECK(c.find(two, 2, 0x8636F504).tid == 8);
        const Thread twice[] = {{38, 0xB87825F4}, {39, 0xB87825F4}};
        CHECK(c.find(twice, 2, 0x33824F3B).tid == 38);
        const Thread noId[] = {{0, 0xB87825F4}};
        CHECK(c.find(noId, 1, 0x33824F3B).tid == 0);
        CHECK(c.find(nullptr, 0, 0x33824F3B).tid == 0);
        CHECK(MissionCatalog{}.find(mission, 3, 0x712848FA).tid == 0);
    }
    {
        // Open at the start; needs both the passes and the time
        SearchWindow w;
        uint64_t now = 1000;
        CHECK(w.isOpen());
        for (int i = 0; i < SearchWindow::kMinPasses; ++i) w.passDone();
        CHECK(!play(w, now, SearchWindow::kMinRealMs - 1000, true));
        CHECK(w.isOpen());
        CHECK(play(w, now, 2000, true));
        CHECK(!w.isOpen());
        CHECK(!play(w, now, 600000, true));  // nothing more until the next load
        CHECK(!w.isOpen());
    }
    {
        // Time alone is not enough, the last pass closes it
        SearchWindow w;
        uint64_t now = 1000;
        for (int i = 0; i < SearchWindow::kMinPasses - 1; ++i) w.passDone();
        CHECK(!play(w, now, SearchWindow::kMinRealMs + 5000, true));
        w.passDone();
        CHECK(play(w, now, 200, true));
    }
    {
        // An opening cutscene and a pause do not use it up
        SearchWindow w;
        uint64_t now = 1000;
        for (int i = 0; i < SearchWindow::kMinPasses; ++i) w.passDone();
        CHECK(!play(w, now, 600000, false));
        CHECK(w.realMs() == 0);
        play(w, now, 2000, true);
        now += 600000;  // pause menu: no polls
        play(w, now, 2000, true);
        CHECK(w.isOpen() && w.realMs() < 5000);
    }
    {
        // Passes that never complete do not keep it open for ever
        SearchWindow w;
        uint64_t now = 1000;
        CHECK(!play(w, now, SearchWindow::kMaxRealMs - 1000, true));
        CHECK(play(w, now, 2000, true));
    }
    {
        // Found at the first or at the last pass, then opened again by a load
        SearchWindow w;
        uint64_t now = 1000;
        w.close();
        CHECK(!w.isOpen() && !play(w, now, 5000, true));
        CHECK(w.open());
        CHECK(w.isOpen() && w.passes() == 0 && w.realMs() == 0);
        for (int i = 0; i < SearchWindow::kMinPasses - 1; ++i) w.passDone();
        play(w, now, SearchWindow::kMinRealMs + 1000, true);
        CHECK(w.isOpen());
        w.close();
        CHECK(!w.isOpen());
        w.passDone();
        CHECK(w.open() && w.passes() == 0);
    }
    {
        // A load while it is open starts it again from zero
        SearchWindow w;
        uint64_t now = 1000;
        for (int i = 0; i < SearchWindow::kMinPasses; ++i) w.passDone();
        play(w, now, SearchWindow::kMinRealMs - 1000, true);
        CHECK(!w.open());
        CHECK(!play(w, now, 5000, true));
        CHECK(w.isOpen() && w.passes() == 0);
    }
    std::fprintf(stderr, "%d ok, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
