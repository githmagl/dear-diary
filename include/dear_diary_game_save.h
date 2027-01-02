// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
#pragma once
// A save made by the game itself, on request, and followed to its end.
//
// _REQUEST_SCRIPT_SAVE starts the game's own autosave task (slot 15): screenshot, data, write. It answers 0 and does
// nothing when the task is already running, when saving is blocked, or when Autosave is off in the game's settings.
// _QUEUE_SAVEGAME_OPERATION, used up to 3.8.5, belongs to the console suspend path: it answers 1 and no save follows.
#include <cstdint>

namespace deardiary_save {

enum class Event : uint8_t { None, Queued, Saved, Refused, Failed };

struct TaskView {
    bool valid = false;
    int run = 0;    // 1 running, 0 finished, 2 failed
    int step = 0;   // 0..12; from kStepWriting on the save job has been queued
    bool jobBusy = false;  // the save job or the savegame queue is working
};

constexpr int kStepWriting = 10;
constexpr uint64_t kRetryMs = 250;
constexpr uint64_t kWaitMs = 30000;     // how long to keep asking: an autosave or a cutscene may be in the way
constexpr uint64_t kRunMs = 60000;      // a save that never ends
constexpr int kMaxAttempts = 3;

// Engine: TaskView view(); bool request(); bool autosaveOn(); void setAutosave(bool).
template <class Engine>
class GameSave {
public:
    explicit GameSave(Engine& e) : e_(e) {}
    bool active() const { return phase_ != Phase::Idle; }

    // False: a save is already on its way, the new request joins it.
    bool start(uint64_t nowMs) {
        if (active()) return false;
        phase_ = Phase::Waiting;
        startMs_ = nowMs;
        nextMs_ = nowMs;
        attempts_ = 0;
        return true;
    }

    Event tick(uint64_t nowMs) {
        if (phase_ == Phase::Waiting) return tickWaiting(nowMs);
        if (phase_ == Phase::Running) return tickRunning(nowMs);
        return Event::None;
    }

private:
    enum class Phase : uint8_t { Idle, Waiting, Running };

    Event tickWaiting(uint64_t nowMs) {
        if (nowMs < nextMs_) return Event::None;
        nextMs_ = nowMs + kRetryMs;
        const TaskView v = e_.view();
        if (v.valid && v.run != 1 && !v.jobBusy) {
            // The player asked for this save: the game's Autosave setting only decides about the periodic ones.
            // It is put back as soon as the task has passed its last check.
            flipped_ = !e_.autosaveOn();
            if (flipped_) e_.setAutosave(true);
            if (e_.request()) {
                phase_ = Phase::Running;
                runMs_ = nowMs;
                sawJob_ = false;
                return attempts_++ == 0 ? Event::Queued : Event::None;
            }
            putBack();
        }
        if (nowMs - startMs_ < kWaitMs) return Event::None;
        phase_ = Phase::Idle;
        return attempts_ ? Event::Failed : Event::Refused;
    }

    Event tickRunning(uint64_t nowMs) {
        const TaskView v = e_.view();
        if (v.step >= kStepWriting || v.run != 1) {
            if (v.jobBusy) sawJob_ = true;
            if (sawJob_ || v.run != 1) putBack();
        }
        if (v.valid && v.run == 1) {
            if (nowMs - runMs_ < kRunMs) return Event::None;
            putBack();
            phase_ = Phase::Idle;
            return Event::Failed;
        }
        // The task also ends without an error when the job was never queued: that is not a save.
        if (v.valid && v.run == 0 && sawJob_) {
            phase_ = Phase::Idle;
            return Event::Saved;
        }
        if (attempts_ < kMaxAttempts && nowMs - startMs_ < kWaitMs) {
            phase_ = Phase::Waiting;
            nextMs_ = nowMs + kRetryMs;
            return Event::None;
        }
        phase_ = Phase::Idle;
        return Event::Failed;
    }

    void putBack() {
        if (flipped_) e_.setAutosave(false);
        flipped_ = false;
    }

    Engine& e_;
    Phase phase_ = Phase::Idle;
    uint64_t startMs_ = 0, nextMs_ = 0, runMs_ = 0;
    int attempts_ = 0;
    bool flipped_ = false, sawJob_ = false;
};

}  // namespace deardiary_save
