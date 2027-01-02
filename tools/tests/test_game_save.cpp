// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// The save asked for by Save Game / the QuickSave key (include/dear_diary_game_save.h) against a model of the game's task.
#include "dear_diary_game_save.h"

#include <cstdio>

using namespace deardiary_save;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

// The game's side, as disassembled: steps 0..9 prepare, 10 writes, the last one ends; the write needs Autosave on and
// an idle job, and is silently skipped otherwise (the task still ends without an error).
struct Game {
    bool autosave = true, blocked = false, otherJob = false, writeFails = false, hangs = false, jobTakenAtWrite = false;
    int run = 0, step = 0, job = 0, left = 0, requests = 0, written = 0;
    bool present = true;
    TaskView view() const {
        TaskView v;
        v.valid = present;
        v.run = run;
        v.step = step;
        v.jobBusy = job != 0 || otherJob;
        return v;
    }
    bool request() {
        ++requests;
        if (blocked || !autosave || run == 1) return false;
        run = 1;
        step = 0;
        return true;
    }
    bool autosaveOn() const { return autosave; }
    void setAutosave(bool on) { autosave = on; }
    void frame() {
        if (run != 1 || hangs) return;
        if (step < 9) { ++step; return; }
        if (step == 9) {
            if (autosave && !otherJob && !jobTakenAtWrite) { job = 1; left = 5; }
            step = 10;
            return;
        }
        if (step == 10) {
            if (job && --left > 0) return;
            const bool wrote = job != 0;
            job = 0;
            if (wrote && writeFails) { run = 2; return; }
            if (wrote) ++written;
            step = 12;
            return;
        }
        run = 0;
    }
};

struct Result { Event last = Event::None; int queued = 0, ends = 0; uint64_t ms = 0; };

template <class Hook>
static Result play(Game& g, GameSave<Game>& s, uint64_t from, uint64_t forMs, Hook hook) {
    Result r;
    for (uint64_t t = from; t < from + forMs; t += 50) {
        hook(t);
        g.frame();
        const Event e = s.tick(t);
        if (e == Event::Queued) ++r.queued;
        else if (e != Event::None) { r.last = e; ++r.ends; r.ms = t - from; }
    }
    return r;
}
static Result play(Game& g, GameSave<Game>& s, uint64_t from = 1000, uint64_t forMs = 120000) {
    return play(g, s, from, forMs, [](uint64_t) {});
}

int main() {
    {   // plain save, then a second one
        Game g; GameSave<Game> s(g);
        CHECK(play(g, s, 0, 1000).ends == 0 && g.requests == 0);
        CHECK(s.start(1000) && !s.start(1001));
        Result r = play(g, s);
        CHECK(r.last == Event::Saved && r.ends == 1 && r.queued == 1 && g.written == 1 && g.requests == 1 && !s.active());
        CHECK(s.start(200000));
        r = play(g, s, 200000);
        CHECK(r.last == Event::Saved && g.written == 2);
    }
    {   // Autosave off in the game: saved all the same, the setting is back off before the write ends
        Game g; g.autosave = false; GameSave<Game> s(g);
        s.start(1000);
        bool offWhileWriting = false;
        Result r = play(g, s, 1000, 120000, [&](uint64_t) { if (g.run == 1 && g.step == 10 && !g.autosave) offWhileWriting = true; });
        CHECK(r.last == Event::Saved && g.written == 1 && !g.autosave && offWhileWriting);
    }
    {   // an autosave is running: wait for it, then make ours
        Game g; GameSave<Game> s(g);
        g.request();
        s.start(1000);
        Result r = play(g, s);
        CHECK(r.last == Event::Saved && g.written == 2 && g.requests == 2);
    }
    {   // blocked for a while, then free
        Game g; g.blocked = true; GameSave<Game> s(g);
        s.start(1000);
        Result r = play(g, s, 1000, 120000, [&](uint64_t t) { g.blocked = t < 11000; });
        CHECK(r.last == Event::Saved && g.written == 1);
    }
    {   // blocked all along, with Autosave off: an honest refusal, the setting untouched
        Game g; g.blocked = true; g.autosave = false; GameSave<Game> s(g);
        s.start(1000);
        Result r = play(g, s);
        CHECK(r.last == Event::Refused && r.ends == 1 && r.queued == 0 && g.written == 0 && !g.autosave && r.ms >= kWaitMs);
    }
    {   // the task ends "well" without having written: never announced as saved
        Game g; g.jobTakenAtWrite = true; GameSave<Game> s(g);
        s.start(1000);
        Result r = play(g, s);
        CHECK(r.last == Event::Failed && r.queued == 1 && g.written == 0 && g.requests == kMaxAttempts);
    }
    {   // same, only the first time: the second attempt saves
        Game g; g.jobTakenAtWrite = true; GameSave<Game> s(g);
        s.start(1000);
        Result r = play(g, s, 1000, 120000, [&](uint64_t) { if (g.requests > 1) g.jobTakenAtWrite = false; });
        CHECK(r.last == Event::Saved && g.written == 1 && r.queued == 1);
    }
    {   // write error
        Game g; g.writeFails = true; g.autosave = false; GameSave<Game> s(g);
        s.start(1000);
        Result r = play(g, s);
        CHECK(r.last == Event::Failed && g.written == 0 && !g.autosave && g.requests == kMaxAttempts);
    }
    {   // never ends
        Game g; g.hangs = true; g.autosave = false; GameSave<Game> s(g);
        s.start(1000);
        Result r = play(g, s);
        CHECK(r.last == Event::Failed && r.ms >= kRunMs && !g.autosave && !s.active());
    }
    {   // task object not there yet
        Game g; g.present = false; GameSave<Game> s(g);
        s.start(1000);
        Result r = play(g, s);
        CHECK(r.last == Event::Refused && g.requests == 0);
    }
    std::printf("game_save: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
