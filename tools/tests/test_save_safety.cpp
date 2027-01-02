// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Unit tests for pre-resume safety backups (Task A) and certain saves-root discovery (Task B).
// Portable (Linux, ASan + UBSan) against synthetic save trees only (never touches real user saves).
// Run: TMPDIR=/var/tmp/dd-neon-sicurezza-tmp bash tools/tests/run_save_safety.sh
#include "dear_diary_capture.h"
#include "dear_diary_storage.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;
using namespace deardiary_storage;

namespace deardiary_capture {
bool renderMinimapJpeg(const std::wstring&, const std::vector<MapPoint>&, double, double, double, double) { return false; }
}  // namespace deardiary_capture

static int g_ok = 0, g_fail = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) {                                                              \
            ++g_ok;                                                              \
        } else {                                                                 \
            ++g_fail;                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

static void quietLog(const char* m) { if (std::getenv("DD_TEST_LOG")) std::fprintf(stderr, "   %s\n", m); }

static std::string readAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

static void writeAll(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(data.data(), std::streamsize(data.size()));
}

static std::string makeAsav(const std::string& slot, const std::string& mission, uint32_t ts, float pct) {
    std::string buf(0x200, '\0');
    std::memcpy(&buf[0], "ASAV", 4);
    buf[0x20] = char(ts & 0xFF);
    buf[0x21] = char((ts >> 8) & 0xFF);
    buf[0x22] = char((ts >> 16) & 0xFF);
    buf[0x23] = char((ts >> 24) & 0xFF);
    for (size_t i = 0; i < mission.size() && i < 60; ++i) {
        buf[0x28 + 2 * i] = mission[i];
        buf[0x28 + 2 * i + 1] = '\0';
    }
    for (size_t i = 0; i < slot.size() && i < 0x20; ++i) buf[0x128 + i] = slot[i];
    std::memcpy(&buf[0x158], &pct, 4);
    buf += "_PAYLOAD_" + slot + "_" + mission;
    return buf;
}

static std::string makeBinaryManifest(const std::string& name, const std::vector<std::string>& blobs) {
    std::vector<std::string> parts = {name, name};
    for (const auto& b : blobs) parts.push_back(b);
    std::string out;
    for (const std::string& s : parts) {
        uint32_t n = uint32_t(s.size());
        out += char(n & 0xFF);
        out += char((n >> 8) & 0xFF);
        out += char((n >> 16) & 0xFF);
        out += char((n >> 24) & 0xFF);
        out += s;
    }
    return out;
}

static void writeSarcVersion(const fs::path& guidDir, const std::string& slot, int ver, const std::string& mission,
                             uint32_t ts) {
    const fs::path vdir = guidDir / detail::containerDirName(slot) / ("v" + std::to_string(ver));
    writeAll(vdir / "0", makeAsav(slot, mission, ts, 25.5f));
    writeAll(vdir / "1", "HDR_" + slot + "_v" + std::to_string(ver) + "_" + mission);
    writeAll(vdir / "manifest", detail::buildLarpManifest(slot));
}

static void writePlayerVersion(const fs::path& guidDir, int ver, const std::string& content) {
    const fs::path vdir = guidDir / detail::containerDirName("Player") / ("v" + std::to_string(ver));
    writeAll(vdir / "0", content);
    writeAll(vdir / "manifest", makeBinaryManifest("Player", {"Player Data"}));
}

static void clearEnvVars() {
    for (const char* k : {"LARP_DATA_DIR", "VICTORY_DATA_DIR", "VICTORY_HOME", "DATA_DIR", "DARNER_DATA_DIR",
                          "DARNER_HOME", "CLANCY_DATA_DIR", "JAXE_DATA_DIR", "LEONIDA_DATA_DIR", "KN_DATA_DIR",
                          "LEILA_DATA_DIR", "VICTORYX_DATA_DIR", "XDG_DATA_HOME", "HOME", "WINEHOMEDIR",
                          "USERPROFILE", "LOCALAPPDATA", "APPDATA", "XSEMU_RUNNERS_DIR"}) {
        unsetenv(k);
    }
}

static void writeMinimalCatalog(const fs::path& diaryDir) {
    const std::string cat = R"({
      "missions": {
        "557D0EB1": {
          "script_hash": "557D0EB1",
          "script_name": "csc_mom_flip",
          "title_it": "La mami",
          "title_en": "Mom Mission",
          "category": "story",
          "replay_id": "12345678",
          "checkpoints": [
            { "ord": 1, "hash": "33824F3B", "name": "introcs", "scene": "Intro" }
          ]
        }
      }
    })";
    writeAll(diaryDir / "data" / "missions_catalog.json", cat);
}

static int newestVersionIn(const fs::path& cdir) {
    int best = -1;
    if (!fs::is_directory(cdir)) return -1;
    for (const auto& e : fs::directory_iterator(cdir)) {
        const std::string n = e.path().filename().string();
        if (n.size() >= 2 && n[0] == 'v') {
            try {
                int v = std::stoi(n.substr(1));
                if (v > best) best = v;
            } catch (...) {
            }
        }
    }
    return best;
}

static void testSafetyBackupFullAndCrashProposal(const fs::path& base) {
    std::fprintf(stderr, "-- testSafetyBackupFullAndCrashProposal\n");
    clearEnvVars();
    const fs::path larpData = base / "t1_larp";
    const fs::path guid = larpData / "7952987A" / "saves" / "0009000000000001" / "00000000-0000-0000-0000-00007952987a";
    const fs::path diary = base / "t1_diary";
    writeSarcVersion(guid, "SARC0000", 1, "MissionOne", 1760000100u);
    writeSarcVersion(guid, "SARC0015", 3, "AutoBeforeReplay", 1760000200u);
    writePlayerVersion(guid, 2, "PLAYER_PROFILE_ORIGINAL_BYTES");
    writeMinimalCatalog(diary);
    setenv("LARP_DATA_DIR", larpData.string().c_str(), 1);

    std::string backupId;
    {
        Storage st;
        CHECK(st.init(diary, base / "none.txt"));
        CHECK(st.savesRootFound());
        CHECK(st.savesRootStatus() == SavesRootStatus::Certain);

        // Arming a catalog mission (Riprendi storia) automatically creates a verified safety backup!
        const std::string toast = st.armCatalogMission(0x557D0EB1u, 0x33824F3Bu, 1, true, kCharAny, kLoadoutVanilla);
        CHECK(toast.find("armato") != std::string::npos);

        const auto list = st.listSafetyBackups(true);
        CHECK(list.size() == 1);
        if (!list.empty()) {
            backupId = list[0].id;
            CHECK(list[0].verified);
            CHECK(list[0].reason == "story_resume");
            CHECK(list[0].containerCount == 3);  // SARC0000 + SARC0015 + Player
        }

        // Simulate crash: destroy Storage WITHOUT calling shutdown()!
        // Meanwhile the game overwrote SARC0015 and Player with post-resume state.
        writeSarcVersion(guid, "SARC0015", 4, "AutoAfterResume", 1760000999u);
        writePlayerVersion(guid, 3, "PLAYER_PROFILE_AFTER_RESUME");
    }

    // Re-open after crash: MUST propose recovery, MUST NOT auto-restore!
    {
        Storage st;
        CHECK(st.init(diary, base / "none.txt"));
        std::vector<SaveEntry> es;
        std::vector<CheckpointRec> cs;
        ArmedRec armed;
        PageState ps;
        MapBounds mb;
        st.getSnapshot(es, cs, armed, ps, mb);
        CHECK(ps.crashRecoveryPending);
        CHECK(ps.crashRecoveryBackupId == backupId);
        // Live files MUST NOT be overwritten automatically!
        CHECK(newestVersionIn(guid / detail::containerDirName("SARC0015")) == 4);
        CHECK(newestVersionIn(guid / detail::containerDirName("Player")) == 3);
        CHECK(readAll(guid / detail::containerDirName("Player") / "v3" / "0") == "PLAYER_PROFILE_AFTER_RESUME");

        // Now player explicitly triggers manual restore:
        std::string err, restoredId;
        CHECK(st.restoreSafetyBackup(backupId, err, &restoredId));
        CHECK(err.empty());
        CHECK(restoredId == backupId);
        // Restored as new v<max+1> versions with exact original bytes (including Player!)
        const int autoV = newestVersionIn(guid / detail::containerDirName("SARC0015"));
        const int playerV = newestVersionIn(guid / detail::containerDirName("Player"));
        CHECK(autoV == 5);
        CHECK(playerV == 4);
        CHECK(readAll(guid / detail::containerDirName("Player") / ("v" + std::to_string(playerV)) / "0") ==
              "PLAYER_PROFILE_ORIGINAL_BYTES");
        CHECK(readAll(guid / detail::containerDirName("SARC0015") / ("v" + std::to_string(autoV)) / "1") ==
              "HDR_SARC0015_v3_AutoBeforeReplay");

        st.getSnapshot(es, cs, armed, ps, mb);
        CHECK(!ps.crashRecoveryPending);
        st.shutdown();
    }

    // After clean shutdown, next startup MUST NOT propose crash recovery
    {
        Storage st;
        CHECK(st.init(diary, base / "none.txt"));
        std::vector<SaveEntry> es;
        std::vector<CheckpointRec> cs;
        ArmedRec armed;
        PageState ps;
        MapBounds mb;
        st.getSnapshot(es, cs, armed, ps, mb);
        CHECK(!ps.crashRecoveryPending);
        st.shutdown();
    }
}

static void testInterruptedCopyAndWriteErrors(const fs::path& base) {
    std::fprintf(stderr, "-- testInterruptedCopyAndWriteErrors\n");
    clearEnvVars();
    const fs::path larpData = base / "t2_larp";
    const fs::path guid = larpData / "7952987A" / "saves" / "u1" / "g1";
    const fs::path diary = base / "t2_diary";
    writeSarcVersion(guid, "SARC0000", 1, "Start", 1760001000u);
    writeSarcVersion(guid, "SARC0015", 1, "AutoStart", 1760001005u);
    writePlayerVersion(guid, 1, "PLAYER_V1");
    writeMinimalCatalog(diary);
    setenv("LARP_DATA_DIR", larpData.string().c_str(), 1);

    // Pre-create a leftover interrupted .partial folder before init()
    writeAll(diary / "safety_backups" / "20261226_000000_0001_replay.partial" / "containers" / "SARC0000" / "v1" / "0",
             "HALF_COPIED");

    Storage st;
    CHECK(st.init(diary, base / "none.txt"));
    // Init must drop stale .partial and never list it
    CHECK(!fs::exists(diary / "safety_backups" / "20261226_000000_0001_replay.partial"));
    CHECK(st.listSafetyBackups(false).empty());

    // Create 1 valid baseline backup first
    std::string goodId, err;
    CHECK(st.createSafetyBackup("manual", "GoodBase", goodId, err));
    CHECK(!goodId.empty());

    // 1. Mid-copy interruption / write error (fail on 3rd file write -> simulates disk full / I/O error)
    {
        std::atomic<int> writes{0};
        detail::SafetyBackupTestHooks hooks;
        hooks.onBeforeWriteFile = [&](const fs::path&) { return ++writes <= 2; };
        detail::setSafetyBackupTestHooks(&hooks);

        const std::string toast = st.armCatalogMission(0x557D0EB1u, 0x33824F3Bu, 1, false, kCharAny, kLoadoutVanilla);
        detail::setSafetyBackupTestHooks(nullptr);

        // Resume MUST NOT start when backup fails, and player MUST see the reason!
        CHECK(toast.find("fallita") != std::string::npos);
        std::vector<SaveEntry> es;
        std::vector<CheckpointRec> cs;
        ArmedRec armed;
        PageState ps;
        MapBounds mb;
        st.getSnapshot(es, cs, armed, ps, mb);
        CHECK(!armed.active);

        // No .partial leftover, and the earlier good backup is still intact!
        size_t partialCount = 0;
        for (const auto& e : fs::directory_iterator(diary / "safety_backups")) {
            if (e.path().filename().string().find(".partial") != std::string::npos) ++partialCount;
        }
        CHECK(partialCount == 0);
        const auto list = st.listSafetyBackups(true);
        CHECK(list.size() == 1 && list[0].id == goodId);
    }

    // 2. Real OS read-only failure (permission denied / unwritable dir) when not root
    if (geteuid() != 0) {
        const fs::path sbDir = diary / "safety_backups";
        chmod(sbDir.c_str(), 0555);
        std::string failId, failErr;
        const bool ok = st.createSafetyBackup("replay", "ReadOnlyTest", failId, failErr);
        chmod(sbDir.c_str(), 0755);
        CHECK(!ok);
        CHECK(!failErr.empty());
        CHECK(st.listSafetyBackups(true).size() == 1);
    }

    // 3. Write failure during restore leaves existing live versions untouched
    {
        detail::SafetyBackupTestHooks hooks;
        hooks.onBeforeWriteFile = [&](const fs::path&) { return false; };
        detail::setSafetyBackupTestHooks(&hooks);
        std::string rErr;
        CHECK(!st.restoreSafetyBackup(goodId, rErr));
        detail::setSafetyBackupTestHooks(nullptr);
        CHECK(!rErr.empty());
        CHECK(newestVersionIn(guid / detail::containerDirName("SARC0015")) == 1);
        CHECK(readAll(guid / detail::containerDirName("Player") / "v1" / "0") == "PLAYER_V1");
    }

    st.shutdown();
}

static void testCorruptedBackupRefused(const fs::path& base) {
    std::fprintf(stderr, "-- testCorruptedBackupRefused\n");
    clearEnvVars();
    const fs::path larpData = base / "t3_larp";
    const fs::path guid = larpData / "7952987A" / "saves" / "u1" / "g1";
    const fs::path diary = base / "t3_diary";
    writeSarcVersion(guid, "SARC0015", 1, "LiveOne", 1760002000u);
    writePlayerVersion(guid, 1, "PLAYER_LIVE_1");
    setenv("LARP_DATA_DIR", larpData.string().c_str(), 1);

    Storage st;
    CHECK(st.init(diary, base / "none.txt"));
    std::string bid, err;
    CHECK(st.createSafetyBackup("replay", "BeforeCorrupt", bid, err));

    // Modify live state so we can verify restore does NOT touch live saves if backup is corrupt
    writeSarcVersion(guid, "SARC0015", 2, "LiveTwo", 1760002500u);

    // Flip 1 byte inside backed-up SARC0015/v1/0
    const fs::path blob0 = diary / "safety_backups" / bid / "containers" / detail::containerDirName("SARC0015") / "v1" / "0";
    std::string bytes = readAll(blob0);
    CHECK(!bytes.empty());
    bytes[bytes.size() - 1] ^= 0x55;
    writeAll(blob0, bytes);

    CHECK(!st.restoreSafetyBackup(bid, err));
    CHECK(err.find("corrotta") != std::string::npos);
    // Live save version MUST NOT have advanced!
    CHECK(newestVersionIn(guid / detail::containerDirName("SARC0015")) == 2);
    CHECK(st.listSafetyBackups(true).empty());
    st.shutdown();
}

static void testVersionWrittenDuringCopy(const fs::path& base) {
    std::fprintf(stderr, "-- testVersionWrittenDuringCopy\n");
    clearEnvVars();
    const fs::path larpData = base / "t4_larp";
    const fs::path guid = larpData / "7952987A" / "saves" / "u1" / "g1";
    const fs::path diary = base / "t4_diary";
    writeSarcVersion(guid, "SARC0000", 1, "Slot0", 1760003000u);
    writeSarcVersion(guid, "SARC0015", 1, "AutoV1", 1760003001u);
    writePlayerVersion(guid, 1, "PLAYER_1");
    writeMinimalCatalog(diary);
    setenv("LARP_DATA_DIR", larpData.string().c_str(), 1);

    Storage st;
    CHECK(st.init(diary, base / "none.txt"));

    // Subcase A: Game writes complete SARC0015/v2 mid-backup on attempt 0 -> retry MUST capture v2 cleanly!
    {
        bool injected = false;
        detail::SafetyBackupTestHooks hooks;
        hooks.onAfterContainerCopy = [&](const std::string& cname, int attempt) {
            if (!injected && attempt == 0 && cname.rfind("SARC0015", 0) == 0) {
                injected = true;
                writeSarcVersion(guid, "SARC0015", 2, "AutoV2DuringCopy", 1760003010u);
            }
        };
        detail::setSafetyBackupTestHooks(&hooks);
        std::string bid, err;
        const bool ok = st.createSafetyBackup("replay", "ConcurrentComplete", bid, err);
        detail::setSafetyBackupTestHooks(nullptr);
        CHECK(ok);
        CHECK(injected);
        // The committed backup MUST contain v2 (not stale v1)!
        const fs::path v2Hdr =
            diary / "safety_backups" / bid / "containers" / detail::containerDirName("SARC0015") / "v2" / "1";
        CHECK(fs::exists(v2Hdr));
        CHECK(readAll(v2Hdr) == "HDR_SARC0015_v2_AutoV2DuringCopy");
    }

    // Subcase B: Game keeps writing a new version on EVERY attempt -> MUST abort cleanly without arming!
    {
        int nextVer = 3;
        detail::SafetyBackupTestHooks hooks;
        hooks.onAfterContainerCopy = [&](const std::string& cname, int) {
            if (cname.rfind("SARC0015", 0) == 0) {
                const int v = nextVer++;
                writeSarcVersion(guid, "SARC0015", v, "AutoChurn", 1760003100u + uint32_t(v));
            }
        };
        detail::setSafetyBackupTestHooks(&hooks);
        const std::string toast = st.armCatalogMission(0x557D0EB1u, 0x33824F3Bu, 1, false, kCharAny, kLoadoutVanilla);
        detail::setSafetyBackupTestHooks(nullptr);
        CHECK(toast.find("fallita") != std::string::npos);
        std::vector<SaveEntry> es;
        std::vector<CheckpointRec> cs;
        ArmedRec armed;
        PageState ps;
        MapBounds mb;
        st.getSnapshot(es, cs, armed, ps, mb);
        CHECK(!armed.active);
    }

    // Subcase C: Incomplete top version (v99 with only blob 0, missing blob 1) -> backup refuses cleanly
    {
        writeAll(guid / detail::containerDirName("SARC0015") / "v99" / "0", "HALF_WRITTEN_SAVE");
        std::string bid, err;
        CHECK(!st.createSafetyBackup("replay", "IncompleteLive", bid, err));
        CHECK(!err.empty());
    }

    // Subcase D: the same half version and a staging folder, left by a crash long ago -> not a save in progress
    {
        const fs::path c = guid / detail::containerDirName("SARC0015");
        writeAll(c / "v100.new" / "0", "STAGING");
        const auto old = fs::file_time_type::clock::now() - std::chrono::hours(3);
        for (const char* v : {"v99", "v100.new"}) {
            fs::last_write_time(c / v / "0", old);
            fs::last_write_time(c / v, old);
        }
        std::string bid, err;
        CHECK(st.createSafetyBackup("replay", "StaleLeftovers", bid, err));
        CHECK(!bid.empty());
        // Restoring keeps a copy of what was there
        const size_t n = st.listSafetyBackups(true).size();
        CHECK(st.restoreSafetyBackup(bid, err));
        CHECK(st.listSafetyBackups(true).size() == n + 1);
        CHECK(fs::exists(c / "v99" / "0"));
    }

    st.shutdown();
}

static void testRotationNeverDeletesLastGoodCopy(const fs::path& base) {
    std::fprintf(stderr, "-- testRotationNeverDeletesLastGoodCopy\n");
    clearEnvVars();
    const fs::path larpData = base / "t5_larp";
    const fs::path guid = larpData / "7952987A" / "saves" / "u1" / "g1";
    const fs::path diary = base / "t5_diary";
    writeSarcVersion(guid, "SARC0015", 1, "RotSave", 1760004000u);
    writePlayerVersion(guid, 1, "PLAYER_ROT");
    setenv("LARP_DATA_DIR", larpData.string().c_str(), 1);

    Storage st;
    CHECK(st.init(diary, base / "none.txt"));

    std::vector<std::string> ids;
    for (int i = 0; i < 5; ++i) {
        std::string id, err;
        CHECK(st.createSafetyBackup("replay", "Run_" + std::to_string(i), id, err, 3));
        ids.push_back(id);
    }
    auto list = st.listSafetyBackups(true);
    CHECK(list.size() == 3);
    // Newest 3 kept: ids[4], ids[3], ids[2]; oldest 2 rotated out
    CHECK(!fs::exists(diary / "safety_backups" / ids[0]));
    CHECK(!fs::exists(diary / "safety_backups" / ids[1]));
    CHECK(fs::exists(diary / "safety_backups" / ids[2]));
    CHECK(fs::exists(diary / "safety_backups" / ids[3]));
    CHECK(fs::exists(diary / "safety_backups" / ids[4]));

    // Corrupt the 2 newest backups (ids[4] and ids[3]) so ids[2] is the ONLY good copy left!
    for (const std::string& cid : {ids[4], ids[3]}) {
        const fs::path p = diary / "safety_backups" / cid / "containers" / detail::containerDirName("Player") / "v1" / "0";
        writeAll(p, "CORRUPTED_BYTES");
    }
    CHECK(st.listSafetyBackups(true).size() == 1);
    CHECK(st.listSafetyBackups(true)[0].id == ids[2]);

    // Trigger a failed new backup (must NEVER delete ids[2], the only good copy!)
    {
        detail::SafetyBackupTestHooks hooks;
        hooks.onBeforeWriteFile = [&](const fs::path&) { return false; };
        detail::setSafetyBackupTestHooks(&hooks);
        std::string failId, failErr;
        CHECK(!st.createSafetyBackup("replay", "FailAfterCorrupt", failId, failErr, 1));
        detail::setSafetyBackupTestHooks(nullptr);
    }
    const auto afterFail = st.listSafetyBackups(true);
    CHECK(afterFail.size() == 1 && afterFail[0].id == ids[2]);

    // Now create 1 good backup with maxKeep=1: only AFTER it is verified & committed does ids[2] rotate out
    std::string freshId, freshErr;
    CHECK(st.createSafetyBackup("replay", "FreshOnlyGood", freshId, freshErr, 1));
    const auto finalGood = st.listSafetyBackups(true);
    CHECK(finalGood.size() == 1 && finalGood[0].id == freshId);
    st.shutdown();
}

static void testTwoCandidatesAmbiguousAndBecomesCertain(const fs::path& base) {
    std::fprintf(stderr, "-- testTwoCandidatesAmbiguousAndBecomesCertain\n");
    clearEnvVars();
    const fs::path fakeLocal = base / "t6_localappdata";
    const fs::path g1 = fakeLocal / "larp" / "data" / "7952987A" / "saves" / "u1" / "g1";
    const fs::path g2 = fakeLocal / "victory" / "data" / "7952987A" / "saves" / "u1" / "g2";
    const fs::path diary = base / "t6_diary";
    writeSarcVersion(g1, "SARC0000", 1, "LarpOld", 1760005000u);
    writeSarcVersion(g1, "SARC0001", 1, "LarpOld2", 1760005010u);  // MORE SARCs than g2!
    writeSarcVersion(g2, "SARC0000", 1, "VictoryOld", 1760005000u);
    writePlayerVersion(g2, 1, "PLAYER_G2");

    setenv("LOCALAPPDATA", fakeLocal.string().c_str(), 1);
    setenv("HOME", (base / "t6_empty_home").string().c_str(), 1);

    Storage st;
    CHECK(st.init(diary, base / "none.txt"));
    // Even though g1 has MORE SARCs than g2, we MUST NOT guess -> Ambiguous safe mode!
    CHECK(!st.savesRootFound());
    CHECK(st.savesRootStatus() == SavesRootStatus::Ambiguous);
    std::vector<SaveEntry> es;
    std::vector<CheckpointRec> cs;
    ArmedRec armed;
    PageState ps;
    MapBounds mb;
    st.getSnapshot(es, cs, armed, ps, mb);
    CHECK(ps.ambiguousCandidates.size() == 2);

    // Safe mode refuses backup & direct load with guidance
    std::string bid, berr;
    CHECK(!st.createSafetyBackup("replay", "BlockedAmbig", bid, berr));
    CHECK(berr.find("saves_root") != std::string::npos);
    std::string merr;
    CHECK(st.mountSaveForDirectLoad("20250101_000000_SARC0000_v1", merr) < 0);
    CHECK(merr.find("saves_root") != std::string::npos);

    // Touching a non-SARC file (SettingsProfileSettings) in g2 MUST NOT resolve ambiguity!
    writeAll(g2 / detail::containerDirName("SettingsProfileSettings") / "v1" / "0", "SETTINGS_ONLY");
    st.pollNewSaves(LivePos{}, nullptr);
    CHECK(!st.savesRootFound());
    CHECK(st.savesRootStatus() == SavesRootStatus::Ambiguous);

    // Now simulate the running game saving a SARC into g2 ONLY -> MUST automatically become certain!
    writeSarcVersion(g2, "SARC0015", 1, "LiveSaveInG2", 1760005500u);
    const std::string transitionToast = st.pollNewSaves(LivePos{}, nullptr);
    CHECK(st.savesRootFound());
    CHECK(st.savesRootStatus() == SavesRootStatus::Certain);
    CHECK(fs::canonical(st.savesRoot()) == fs::canonical(g2));
    CHECK(transitionToast.find("confermata") != std::string::npos);

    // Two polls vault the new SARC from g2, and g1 was NEVER touched
    st.pollNewSaves(LivePos{}, nullptr);
    st.pollNewSaves(LivePos{}, nullptr);
    CHECK(newestVersionIn(g1 / detail::containerDirName("SARC0000")) == 1);
    CHECK(!fs::exists(g1 / detail::containerDirName("SARC0015")));

    // Safety backup now works on g2!
    CHECK(st.createSafetyBackup("replay", "AfterCertain", bid, berr));
    CHECK(!bid.empty());
    st.shutdown();

    // Also verify: if BOTH candidates get a SARC written after startup, it stays Ambiguous;
    // setting saves_root= in config.ini resolves it!
    const fs::path diary2 = base / "t6_diary2";
    Storage st2;
    CHECK(st2.init(diary2, base / "none.txt"));
    CHECK(st2.savesRootStatus() == SavesRootStatus::Ambiguous);
    writeSarcVersion(g1, "SARC0014", 1, "Both1", 1760005600u);
    writeSarcVersion(g2, "SARC0014", 1, "Both2", 1760005600u);
    st2.pollNewSaves(LivePos{}, nullptr);
    CHECK(!st2.savesRootFound());
    CHECK(st2.savesRootStatus() == SavesRootStatus::Ambiguous);
    // Setting saves_root= in config.ini immediately resolves it on poll
    writeAll(diary2 / "config.ini", "saves_root=" + g1.string() + "\n");
    st2.pollNewSaves(LivePos{}, nullptr);
    CHECK(st2.savesRootFound());
    CHECK(st2.savesRootStatus() == SavesRootStatus::Certain);
    CHECK(fs::canonical(st2.savesRoot()) == fs::canonical(g1));
    st2.shutdown();
}

static void testSymlinksToSameFolderCertain(const fs::path& base) {
    std::fprintf(stderr, "-- testSymlinksToSameFolderCertain\n");
    clearEnvVars();
    const fs::path fakeLocal = base / "t7_localappdata";
    const fs::path fakeApp = base / "t7_appdata";
    const fs::path realData = fakeLocal / "larp" / "data";
    const fs::path realGuid = realData / "7952987A" / "saves" / "u1" / "g1";
    const fs::path diary = base / "t7_diary";
    writeSarcVersion(realGuid, "SARC0000", 1, "SharedSave", 1760006000u);

    // Create two symlinks pointing to the SAME folder via different runner locations:
    // 1. LOCALAPPDATA/victory/data -> symlink to LOCALAPPDATA/larp/data
    fs::create_directories(fakeLocal / "victory");
    fs::create_directory_symlink(realData, fakeLocal / "victory" / "data");
    // 2. APPDATA/app.skuza.vodka/data/7952987A/saves/u1/g1 -> symlink directly to realGuid
    fs::create_directories(fakeApp / "app.skuza.vodka" / "data" / "7952987A" / "saves" / "u1");
    fs::create_directory_symlink(realGuid, fakeApp / "app.skuza.vodka" / "data" / "7952987A" / "saves" / "u1" / "g1");

    setenv("LOCALAPPDATA", fakeLocal.string().c_str(), 1);
    setenv("APPDATA", fakeApp.string().c_str(), 1);
    setenv("HOME", (base / "t7_empty_home").string().c_str(), 1);

    Storage st;
    CHECK(st.init(diary, base / "none.txt"));
    CHECK(st.savesRootFound());
    CHECK(st.savesRootStatus() == SavesRootStatus::Certain);
    CHECK(fs::canonical(st.savesRoot()) == fs::canonical(realGuid));
    st.shutdown();
}

// A container as a runner writes it: blobs sorted by name, file i = blob i, plus the blob count of newer runners.
static void writeNamedBlobs(const fs::path& guid, const std::string& slot, int ver, std::vector<std::pair<std::string, std::string>> blobs) {
    std::sort(blobs.begin(), blobs.end());
    const fs::path vdir = guid / detail::containerDirName(slot) / ("v" + std::to_string(ver));
    std::vector<std::string> names;
    for (size_t i = 0; i < blobs.size(); ++i) {
        names.push_back(blobs[i].first);
        writeAll(vdir / std::to_string(i), blobs[i].second);
    }
    writeAll(vdir / "blobs", std::string{char(blobs.size()), 0, 0, 0});
    writeAll(vdir / "manifest", makeBinaryManifest(slot, names));
}

// What a runner reads back from the newest version of a slot; empty = it refuses the version.
static std::vector<std::pair<std::string, std::string>> runnerReads(const fs::path& guid, const std::string& slot) {
    const fs::path cdir = guid / detail::containerDirName(slot);
    const int v = newestVersionIn(cdir);
    if (v < 0) return {};
    const fs::path vdir = cdir / ("v" + std::to_string(v));
    const std::string m = readAll(vdir / "manifest");
    const auto names = detail::manifestBlobNames(m);
    if (m != detail::buildLarpManifest(slot, names)) return {};
    if (fs::exists(vdir / "blobs") && readAll(vdir / "blobs") != std::string{char(names.size()), 0, 0, 0}) return {};
    std::vector<std::pair<std::string, std::string>> out;
    for (size_t i = 0; i < names.size(); ++i) {
        if (!fs::exists(vdir / std::to_string(i))) return {};
        out.push_back({names[i], readAll(vdir / std::to_string(i))});
    }
    return out;
}

static std::vector<SaveEntry> entriesOf(Storage& st) {
    std::vector<SaveEntry> es;
    std::vector<CheckpointRec> cs;
    ArmedRec armed;
    PageState ps;
    MapBounds mb;
    st.getSnapshot(es, cs, armed, ps, mb);
    return es;
}

static void testBlobsOfOtherMods(const fs::path& base) {
    std::fprintf(stderr, "-- testBlobsOfOtherMods\n");
    clearEnvVars();
    const fs::path larpData = base / "t8_larp";
    const fs::path guid = larpData / "7952987A" / "saves" / "0009000000000001" / "00000000-0000-0000-0000-00007952987a";
    const fs::path diary = base / "t8_diary";
    setenv("LARP_DATA_DIR", larpData.string().c_str(), 1);

    // "A mod" sorts before the game's blobs, "Trainer" after them; the third save holds nothing we recognise.
    const std::string dataA = makeAsav("SARC0000", "MissionA", 1760000100u, 25.5f), dataB = makeAsav("SARC0001", "MissionB", 1760000200u, 50.f);
    const std::vector<std::pair<std::string, std::string>> a = {{"A mod", "MOD-A"}, {"Save Game Data", dataA}, {"Save Game Header", "HDR-A"}},
                                                           b = {{"Save Game Data", dataB}, {"Save Game Header", "HDR-B"}, {"Trainer", ""}},
                                                           c = {{"Save Game Data", "XXXX-C"}, {"Save Game Header", "HDR-C"}};
    writeNamedBlobs(guid, "SARC0000", 12, a);
    writeNamedBlobs(guid, "SARC0001", 1, b);
    writeNamedBlobs(guid, "SARC0002", 1, c);

    LivePos lp;
    std::string idA, idB, idC;
    {
        Storage st;
        CHECK(st.init(diary, base / "none.txt"));
        for (int i = 0; i < 3; ++i) st.pollNewSaves(lp, nullptr);
        const auto es = entriesOf(st);
        CHECK(es.size() == 3);
        for (const SaveEntry& e : es) (e.slot == "SARC0000" ? idA : e.slot == "SARC0001" ? idB : idC) = e.id;
        for (const SaveEntry& e : es) {
            if (e.id == idA) CHECK(e.mission == "MissionA" && e.pct == "25.50%" && e.timestamp.rfind("2025-10-09", 0) == 0);
            if (e.id == idB) CHECK(e.mission == "MissionB");
            if (e.id == idC) CHECK(e.mission.empty());
        }
        CHECK(readAll(diary / "vault" / idA / "2") == "HDR-A");
        CHECK(fs::exists(diary / "vault" / idC / "unrecognised"));

        // Everything out of the slots and back again: copied from the Vault, blob for blob
        auto mountedAll = [&] {
            std::vector<std::vector<std::pair<std::string, std::string>>> got;
            for (int i = 0; i < 14; ++i) {
                char slot[16];
                std::snprintf(slot, sizeof slot, "SARC%04d", i);
                if (const auto r = runnerReads(guid, slot); !r.empty()) got.push_back(r);
            }
            CHECK(got.size() == 3);
            for (const auto& want : {a, b, c}) CHECK(std::count(got.begin(), got.end(), want) == 1);
        };
        st.setStarredOnly(true);
        CHECK(runnerReads(guid, "SARC0000").empty());
        st.setStarredOnly(false);
        mountedAll();
        // Our own mounted copies are not new saves, not even the one without a header (its folder time is new)
        for (int i = 0; i < 3; ++i) st.pollNewSaves(lp, nullptr);
        CHECK(entriesOf(st).size() == 3);

        // A newer save shifts the page: containers are moved, not copied
        writeNamedBlobs(guid, "SARC0014", 1, {{"Save Game Data", makeAsav("SARC0014", "MissionD", 2000000000u, 60.f)}, {"Save Game Header", "HDR-D"}});
        for (int i = 0; i < 3; ++i) st.pollNewSaves(lp, nullptr);
        CHECK(entriesOf(st).size() == 4);
        st.ensurePageMounted();
        const std::string idD = entriesOf(st).front().id;
        CHECK(!runnerReads(guid, "SARC0000").empty() && runnerReads(guid, "SARC0000")[1].second == "HDR-D");
        bool ok = false;
        st.deleteEntry(idD, &ok);
        CHECK(ok);
        st.ensurePageMounted();
        mountedAll();
        st.shutdown();
    }
    // Copies made by 3.8.3 lack the third blob: B's extra one is lost but the save is whole, A's header is not there
    fs::remove(diary / "vault" / idA / "2");
    fs::remove(diary / "vault" / idB / "2");
    {
        Storage st;
        CHECK(st.init(diary, base / "none.txt"));
        for (const SaveEntry& e : entriesOf(st)) CHECK(e.inVault == (e.id != idA));
        // the slot still holds A whole: it goes back to the Vault before the slot is touched
        for (int i = 0; i < 3; ++i) st.pollNewSaves(lp, nullptr);
        int whole = 0;
        for (const SaveEntry& e : entriesOf(st))
            whole += e.id != idA && e.inVault && e.mission == "MissionA" && readAll(diary / "vault" / e.id / "2") == "HDR-A";
        CHECK(whole == 1);
        st.shutdown();
    }
    {
        Storage st;
        CHECK(st.init(diary, base / "none.txt"));
        for (const SaveEntry& e : entriesOf(st)) CHECK(e.inVault == (e.id != idA));
        st.shutdown();
    }
}

static void testAutosaveBurst(const fs::path& base) {
    std::fprintf(stderr, "-- testAutosaveBurst\n");
    clearEnvVars();
    const fs::path larpData = base / "t9_larp";
    const fs::path guid = larpData / "7952987A" / "saves" / "0009000000000001" / "00000000-0000-0000-0000-00007952987a";
    const fs::path diary = base / "t9_diary";
    setenv("LARP_DATA_DIR", larpData.string().c_str(), 1);
    writePlayerVersion(guid, 1, "PLAYER");  // the folder is there from the start
    Storage st;
    CHECK(st.init(diary, base / "none.txt"));
    CHECK(st.savesRootFound());
    LivePos lp;
    int ver = 0;
    auto autosave = [&](uint32_t ts) {
        writeSarcVersion(guid, "SARC0015", ++ver, "Auto", ts);
        for (int i = 0; i < 3; ++i) st.pollNewSaves(lp, nullptr);
    };
    auto versions = [&] {  // newest first
        std::string out;
        for (const SaveEntry& e : entriesOf(st)) out += e.ver + " ";
        return out;
    };
    const uint32_t t0 = 1760000000u;
    for (uint32_t m = 0; m < 4; ++m) autosave(t0 + m * 300);  // v1..v4, five minutes apart
    CHECK(versions() == "v4 v3 v2 v1 ");
    for (uint32_t i = 0; i < 6; ++i) autosave(t0 + 1200 + 2 * i);  // v5..v10, one every two seconds
    CHECK(versions() == "v10 v5 v4 v3 v2 ");  // one of the burst, the newest, and the older ones still there
    CHECK(fs::exists(diary / "vault" / entriesOf(st).front().id / "0"));
    autosave(t0 + 1500);
    CHECK(versions() == "v11 v5 v4 v3 v2 ");
    // a favorite is never dropped
    autosave(t0 + 1502);
    st.toggleStar(entriesOf(st).front().id);
    autosave(t0 + 1504);
    autosave(t0 + 1506);
    CHECK(versions().rfind("v14 v12 v11 ", 0) == 0);
    size_t inTrash = 0;
    for (const auto& d : fs::directory_iterator(diary / "trash")) inTrash += fs::exists(d.path() / "vault" / "0");
    CHECK(inTrash + entriesOf(st).size() == size_t(ver));  // dropped ones are in the trash, none is lost
    st.shutdown();
}

static void testAutosavePolicy(const fs::path& base) {
    std::fprintf(stderr, "-- testAutosavePolicy\n");
    clearEnvVars();
    const fs::path larpData = base / "t10_larp";
    const fs::path guid = larpData / "7952987A" / "saves" / "0009000000000001" / "00000000-0000-0000-0000-00007952987a";
    const fs::path diary = base / "t10_diary";
    setenv("LARP_DATA_DIR", larpData.string().c_str(), 1);
    writePlayerVersion(guid, 1, "PLAYER");
    writeMinimalCatalog(diary);
    Storage st;
    CHECK(st.init(diary, base / "none.txt"));
    std::vector<std::pair<std::string, ShotKind>> shots;
    const CaptureCallback capture = [&](const std::string& id, ShotKind k, const LivePos&) {
        shots.push_back({id, k});
        return "shots/" + id + ".jpg";
    };
    LivePos lp;
    lp.valid = true;
    lp.pos = Vec3{100.f, 200.f, 5.f};
    LivePos paused = lp;
    paused.inWorld = false;
    auto poll = [&](const LivePos& p, int n) { for (int i = 0; i < n; ++i) st.pollNewSaves(p, capture); };
    auto page = [&] {
        std::vector<SaveEntry> e; std::vector<CheckpointRec> c; ArmedRec a; PageState p; MapBounds m;
        st.getSnapshot(e, c, a, p, m);
        return p;
    };
    auto copied = [&](const std::string& id) { return fs::exists(diary / "vault" / id / "0"); };
    const uint32_t t0 = 1760000000u;
    poll(lp, 2);

    // copies on: later than the save, and a short stall of the game does not bring it forward
    st.setAutosavePolicy(true, 400, 300);
    writeSarcVersion(guid, "SARC0015", 1, "One", t0);
    poll(lp, 3);
    poll(paused, 3);
    CHECK(entriesOf(st).empty() && shots.empty());
    usleep(420 * 1000);
    poll(lp, 1);
    CHECK(entriesOf(st).size() == 1 && shots.size() == 1 && shots[0].second == ShotKind::Autosave);
    const std::string one = entriesOf(st).front().id;
    CHECK(copied(one) && page().liveAutosaveId == one);

    // copies off: only listed, nothing copied, however long it takes
    st.setAutosavePolicy(false, 0, 300);
    writeSarcVersion(guid, "SARC0015", 2, "Two", t0 + 300);
    poll(lp, 4);
    writeSarcVersion(guid, "SARC0015", 3, "Three", t0 + 600);
    poll(lp, 4);
    CHECK(entriesOf(st).size() == 2 && entriesOf(st).front().ver == "v3" && entriesOf(st).front().kind == "autosave");
    const std::string three = entriesOf(st).front().id;
    CHECK(page().liveAutosaveId == three && !copied(three) && shots.size() == 1);
    CHECK(readAll(diary / "index.txt").find(three) == std::string::npos);

    // a stall is not a pause, a pause is
    poll(paused, 2);
    CHECK(!copied(three));
    usleep(320 * 1000);
    poll(paused, 1);
    CHECK(copied(three) && entriesOf(st).size() == 2 && page().liveAutosaveId == three);
    CHECK(shots.size() == 2 && shots[1].second == ShotKind::AutosaveLate);
    CHECK(entriesOf(st).front().hasPos && entriesOf(st).front().shotRel == "shots/" + three + ".jpg");

    // far from where the save was made: no picture, the position is the one of the save
    poll(lp, 1);
    writeSarcVersion(guid, "SARC0015", 4, "Four", t0 + 900);
    poll(lp, 2);
    LivePos far = lp;
    far.pos.x = 900.f;
    poll(far, 2);
    far.inWorld = false;
    far.menuOpen = true;  // the Save/Load screen: no need to wait
    poll(far, 1);
    CHECK(copied(entriesOf(st).front().id) && entriesOf(st).front().ver == "v4" && shots.size() == 2);
    CHECK(entriesOf(st).front().pos.x == 100.f);

    // a checkpoint starts from the newest autosave, not from the last one copied
    poll(lp, 1);
    writeSarcVersion(guid, "SARC0015", 5, "Five", t0 + 1200);
    poll(lp, 3);
    const std::string five = entriesOf(st).front().id;
    CHECK(!copied(five));
    CheckpointInput in;
    in.missionScript = 0x557D0EB1u;
    in.checkpointHash = 0x33824F3Bu;
    st.recordCheckpoint(in, lp, nullptr);
    std::vector<SaveEntry> e; std::vector<CheckpointRec> c; ArmedRec a; PageState p; MapBounds m;
    st.getSnapshot(e, c, a, p, m);
    CHECK(copied(five) && c.size() == 1 && c[0].baseSaveId == five);

    // loading: SARC0015 is used for the autosave it holds, never for an older one
    writeSarcVersion(guid, "SARC0015", 6, "Six", t0 + 1500);
    poll(lp, 3);
    std::string err;
    CHECK(st.mountSaveForDirectLoad(five, err) != 15 && err.empty());
    CHECK(st.mountSaveForDirectLoad(entriesOf(st).front().id, err) == 15 && entriesOf(st).front().ver == "v6");

    // a QuickSave never waits
    st.tagQuickSave();
    writeSarcVersion(guid, "SARC0015", 7, "Seven", t0 + 1800);
    poll(lp, 3);
    CHECK(entriesOf(st).front().kind == "quicksave" && copied(entriesOf(st).front().id));

    // the game made the slot anew: versions start from 1 again and are still copied, once each
    const size_t before = entriesOf(st).size();
    for (const auto& c : fs::directory_iterator(guid))
        if (c.path().filename().string().rfind("SARC0015", 0) == 0) { fs::remove_all(c.path()); break; }
    st.tagQuickSave();
    writeSarcVersion(guid, "SARC0015", 1, "Anew", t0 + 1900);
    poll(lp, 4);
    CHECK(entriesOf(st).size() == before + 1 && entriesOf(st).front().ver == "v1");
    CHECK(entriesOf(st).front().kind == "quicksave" && copied(entriesOf(st).front().id));
    poll(lp, 4);
    CHECK(entriesOf(st).size() == before + 1);

    // the game closed while one was waiting: copied at the next start
    writeSarcVersion(guid, "SARC0015", 8, "Eight", t0 + 2100);
    poll(lp, 3);
    CHECK(!copied(entriesOf(st).front().id));
    st.shutdown();
    Storage again;
    CHECK(again.init(diary, base / "none.txt"));
    again.setAutosavePolicy(false, 0, 300);
    for (int i = 0; i < 3; ++i) again.pollNewSaves(lp, nullptr);
    CHECK(entriesOf(again).front().ver == "v8" && copied(entriesOf(again).front().id));
    again.shutdown();
}

// The picture taken before the pause: a dark close-up is the game, the same softness after the pause is the menu.
static void testLiveFrameGate() {
    deardiary_capture::Quality sharp, soft, fade, black;
    sharp.ok = true;
    soft.edge = 5.6, soft.mean = 59.0, soft.maxStd = 44.0;  // measured in the game, bathroom mirror
    fade.edge = 2.7, fade.mean = 5.3, fade.maxStd = 20.0;  // measured in the game, dying in a mission
    black.uniform = true;
    CHECK(deardiary_capture::usableLiveFrame(sharp, true) && deardiary_capture::usableLiveFrame(sharp, false));
    CHECK(deardiary_capture::usableLiveFrame(soft, true) && !deardiary_capture::usableLiveFrame(soft, false));
    CHECK(!deardiary_capture::usableLiveFrame(fade, true));
    CHECK(!deardiary_capture::usableLiveFrame(black, true) && !deardiary_capture::usableLiveFrame(black, false));
}

int main() {
    setLogSink(quietLog);
    const fs::path tmp = fs::temp_directory_path() / "dd_test_save_safety";
    fs::remove_all(tmp);
    fs::create_directories(tmp);

    testSafetyBackupFullAndCrashProposal(tmp);
    testInterruptedCopyAndWriteErrors(tmp);
    testCorruptedBackupRefused(tmp);
    testVersionWrittenDuringCopy(tmp);
    testRotationNeverDeletesLastGoodCopy(tmp);
    testTwoCandidatesAmbiguousAndBecomesCertain(tmp);
    testSymlinksToSameFolderCertain(tmp);
    testBlobsOfOtherMods(tmp);
    testAutosaveBurst(tmp);
    testAutosavePolicy(tmp);
    testLiveFrameGate();

    fs::remove_all(tmp);
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "OK", g_ok + g_fail, g_fail);
    return g_fail ? 1 : 0;
}
