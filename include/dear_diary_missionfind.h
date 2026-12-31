// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Finding a mission whose launch the hook did not see (the mod reloaded during it, a save resumed inside it).
//
// Two ways, both portable here (memory and clock come from the caller):
//   - MissionCatalog: the live script that owns the checkpoint in the game's checkpoint slot. A script of the catalog
//     being alive proves nothing by itself: races, events and some side missions wait around the map in free roam.
//   - SearchWindow: when the slower search of the script GC heap may run. Only for a while after a load, for the
//     missions and checkpoints the catalog does not know; never during normal play.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace deardiary_missionfind {

struct Thread { uint32_t tid = 0, script = 0; };

class MissionCatalog {
public:
    void add(uint32_t script, std::vector<uint32_t> checkpoints) {
        if (script) byScript_[script] = std::move(checkpoints);
    }
    size_t size() const { return byScript_.size(); }
    bool owns(uint32_t script, uint32_t checkpoint) const {
        const auto it = byScript_.find(script);
        return checkpoint != 0 && it != byScript_.end() &&
               std::find(it->second.begin(), it->second.end(), checkpoint) != it->second.end();
    }
    // The only live thread that owns the checkpoint; {} when there is none or more than one script (some checkpoint
    // names are shared by many missions).
    Thread find(const Thread* threads, size_t count, uint32_t checkpoint) const {
        Thread hit{};
        for (size_t i = 0; i < count; ++i) {
            if (!threads[i].tid || !owns(threads[i].script, checkpoint)) continue;
            if (hit.tid && hit.script != threads[i].script) return Thread{};
            if (!hit.tid) hit = threads[i];
        }
        return hit;
    }

private:
    std::unordered_map<uint32_t, std::vector<uint32_t>> byScript_;
};

// Open at the start and after a load; closes when the mission is found, or after enough complete passes that found
// nothing and enough time in real gameplay, so an opening cutscene does not use it up.
class SearchWindow {
public:
    static constexpr int kMinPasses = 5;
    static constexpr uint64_t kMinRealMs = 30000;
    static constexpr uint64_t kMaxRealMs = 120000;  // closes even if no pass could be completed
    static constexpr uint64_t kMaxGapMs = 1000;     // a longer gap between two ticks is a pause, not play

    bool isOpen() const { return open_; }
    int passes() const { return passes_; }
    uint64_t realMs() const { return realMs_; }

    // Starts again from zero, also when already open. True when it was closed.
    bool open() {
        const bool was = open_;
        *this = SearchWindow{};
        return !was;
    }
    void close() { open_ = false; }
    void passDone() {
        if (open_) ++passes_;
    }
    // Every poll without a known mission. True when the window closes now.
    bool tick(uint64_t nowMs, bool realGameplay) {
        if (!open_) return false;
        if (realGameplay && lastRealMs_ != 0 && nowMs - lastRealMs_ <= kMaxGapMs) realMs_ += nowMs - lastRealMs_;
        lastRealMs_ = realGameplay ? nowMs : 0;
        if ((passes_ >= kMinPasses && realMs_ >= kMinRealMs) || realMs_ >= kMaxRealMs) open_ = false;
        return !open_;
    }

private:
    bool open_ = true;
    int passes_ = 0;
    uint64_t realMs_ = 0, lastRealMs_ = 0;
};

}  // namespace deardiary_missionfind
