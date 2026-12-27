// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Unplayable checkpoints never reach the UI ("i cp non giocabili non devono essere nemmeno presenti").
// Portable (Linux, the non-_WIN32 path of the storage): loads the REAL data/missions_catalog.json through
// deardiary_storage::Storage and checks getCatalogMissions(), armCatalogMission(), recordCheckpoint() and the
// published checkpoint list. Run: tools/tests/run_catalog_playable.sh
#include "dear_diary_capture.h"
#include "dear_diary_storage.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace deardiary_storage;
using deardiary_storage::detail::unplayableStageReason;

// the minimap renderer is Windows-only (GDI+); never reached here (no locations.txt)
namespace deardiary_capture {
bool renderMinimapJpeg(const std::wstring&, const std::vector<MapPoint>&, double, double, double, double) { return false; }
}  // namespace deardiary_capture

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

static void quietLog(const char*) {}

static const CatalogMissionItem* find(const std::vector<CatalogMissionItem>& v, uint32_t script) {
    for (const auto& m : v)
        if (m.scriptHash == script) return &m;
    return nullptr;
}
static bool hasCp(const CatalogMissionItem* m, uint32_t hash) {
    if (!m) return false;
    for (const auto& c : m->checkpoints)
        if (c.hash == hash) return true;
    return false;
}
static bool hasCpName(const CatalogMissionItem* m, const std::string& name) {
    if (!m) return false;
    for (const auto& c : m->checkpoints)
        if (c.name == name) return true;
    return false;
}

static fs::path makeDiary(const fs::path& root, const std::string& catalogText) {
    fs::remove_all(root);
    fs::create_directories(root / "data");
    std::ofstream(root / "data" / "missions_catalog.json", std::ios::binary) << catalogText;
    return root;
}

// drop the "playable"/"unplayable" keys: an older catalog, the C++ name rule alone must hide the stages
static std::string stripFlags(const std::string& text) {
    json::Value root;
    if (!json::parse(text, root) || !root.isObject()) return "";
    json::Value* ms = root.get("missions");
    for (json::Value& m : ms ? ms->vals : root.vals) {
        json::Value* cl = m.get("checkpoints");
        if (!cl) continue;
        for (json::Value& c : cl->arr) {
            c.erase("playable");
            c.erase("unplayable");
        }
    }
    return json::dump(root);
}

static std::string toUpper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return s;
}

// Returns every mission script hash whose replay_id is non-empty, has a non-empty flow list, does NOT
// appear in flow[].name, and is not in `allowlist`.
static std::vector<std::string> findUnresolvedReplayIds(const json::Value& root,
                                                        const std::set<std::string>& allowlist) {
    std::vector<std::string> bad;
    const json::Value* ms = root.get("missions");
    if (!ms || !ms->isObject()) return bad;
    for (size_t i = 0; i < ms->keys.size(); ++i) {
        const std::string& script = ms->keys[i];
        const json::Value& m = ms->vals[i];
        const json::Value* ridV = m.get("replay_id");
        const json::Value* flV = m.get("flow");
        if (!ridV || !ridV->isString() || ridV->str.empty()) continue;
        if (!flV || !flV->isArray() || flV->arr.empty()) continue;
        const std::string rid = toUpper(ridV->str);
        bool inFlow = false;
        for (const json::Value& f : flV->arr) {
            const json::Value* n = f.get("name");
            if (n && n->isString() && toUpper(n->str) == rid) {
                inFlow = true;
                break;
            }
        }
        if (!inFlow && !allowlist.count(script)) bad.push_back(script + ":" + rid);
    }
    return bad;
}

// Returns duplicate replay_ids shared by two or more story_graph missions.
static std::vector<std::string> findDuplicateStoryReplayIds(const json::Value& root) {
    std::vector<std::string> dups;
    const json::Value* ms = root.get("missions");
    if (!ms || !ms->isObject()) return dups;
    std::map<std::string, std::vector<std::string>> byRid;
    for (size_t i = 0; i < ms->keys.size(); ++i) {
        const json::Value& m = ms->vals[i];
        const json::Value* st = m.get("status");
        const json::Value* ridV = m.get("replay_id");
        if (!st || !st->isString() || st->str != "story_graph") continue;
        if (!ridV || !ridV->isString() || ridV->str.empty()) continue;
        byRid[toUpper(ridV->str)].push_back(ms->keys[i]);
    }
    for (const auto& kv : byRid) {
        if (kv.second.size() > 1) dups.push_back(kv.first);
    }
    return dups;
}

static void checkReplayIds(const std::string& catalog) {
    std::fprintf(stderr, "-- replay_id integrity\n");
    json::Value root;
    CHECK(json::parse(catalog, root) && root.isObject());
    const json::Value* ms = root.get("missions");
    CHECK(ms && ms->isObject());

    // Documented cases whose replay_id is legitimately absent from flow[] (see RAPPORTO.md):
    //   1 verified valid in zdatb BE40DF04: 477258F8 (FADAE715)
    //   3 hangouts awaiting 1 in-game test: 50ECFB6F, 7A1DF6CC, 9794376E
    //   10 multi-variant charactermission/flowtask awaiting variant confirmation:
    //      0045711D, 03FD29B7, 0FA08AB5, 43D21990, 6785FD93, 80B5A349, A65F57A9, CD3C3C04, E379E0D9, FD01A51A
    //   2 non-mission events with shared/unrelated flow links: 90670B40, BD8809A2
    const std::set<std::string> knownAllow = {
        "477258F8",
        "50ECFB6F", "7A1DF6CC", "9794376E",
        "0045711D", "03FD29B7", "0FA08AB5", "43D21990", "6785FD93",
        "80B5A349", "A65F57A9", "CD3C3C04", "E379E0D9", "FD01A51A",
        "90670B40", "BD8809A2",
    };

    const auto unresolved = findUnresolvedReplayIds(root, knownAllow);
    for (const auto& u : unresolved) std::fprintf(stderr, "  unexpected unresolved replay_id: %s\n", u.c_str());
    CHECK(unresolved.empty());

    // Proven fixes must stay resolved and in sync with zdatb
    auto ridOf = [&](const char* script) -> std::string {
        const json::Value* m = ms ? ms->get(script) : nullptr;
        const json::Value* r = m ? m->get("replay_id") : nullptr;
        return (r && r->isString()) ? toUpper(r->str) : "";
    };
    CHECK(ridOf("B87825F4") == "8D56C37D");  // Crosstown Traffic
    CHECK(ridOf("15AA1361") == "3AA96629");  // Down to Earth
    CHECK(ridOf("2250628A") == "A21F22B2");  // The Unknown Stuntman
    CHECK(ridOf("B48AC667") == "8EAC8C4D");  // Missing Person
    CHECK(ridOf("8F03F4F9") == "14108683");  // The End of the Road (penthouse)
    CHECK(ridOf("DE343EEE") == "96F9A142");  // The End of the Road (finale, disambiguated)
    CHECK(ridOf("477258F8") == "FADAE715");  // Billy - Job Offer (valid in zdatb)
    CHECK(ridOf("0FA08AB5") == "5CDF28ED");  // Quit Your Job, Sell Your House (started in the game)
    CHECK(ridOf("A65F57A9") == "5F5AA1DA");  // Dodo, Rise! (started in the game)

    // Replay never offers a mission the game refused, and still offers the proven ones
    auto hidden = [&](const char* script) {
        const json::Value* m = ms ? ms->get(script) : nullptr;
        const json::Value* r = m ? m->get("replayable") : nullptr;
        return m && r && r->isBool() && !r->b;
    };
    for (const char* h : {"DE343EEE", "8BBF08B3", "0BB76A92", "FD01A51A"}) CHECK(hidden(h));
    for (const char* h : {"B87825F4", "8F03F4F9", "0FA08AB5", "BEC8F987", "0D200FDC"}) CHECK(ms->get(h) && !hidden(h));

    // No two story_graph missions may share the same replay_id
    const auto dups = findDuplicateStoryReplayIds(root);
    for (const auto& d : dups) std::fprintf(stderr, "  duplicate story_graph replay_id: %s\n", d.c_str());
    CHECK(dups.empty());

    // Negative synthetic checks: the validator must catch a newly unresolved replay_id and a story_graph duplicate
    {
        json::Value badRoot = root;
        json::Value* bms = badRoot.get("missions");
        json::Value* ct = bms ? bms->get("B87825F4") : nullptr;
        json::Value* rid = ct ? ct->get("replay_id") : nullptr;
        CHECK(rid && rid->isString());
        if (rid) rid->str = "37BF7E80";  // reverted alias: must be flagged!
        const auto badUnres = findUnresolvedReplayIds(badRoot, knownAllow);
        CHECK(badUnres.size() == 1 && badUnres[0] == "B87825F4:37BF7E80");

        json::Value* fin = bms ? bms->get("DE343EEE") : nullptr;
        json::Value* finRid = fin ? fin->get("replay_id") : nullptr;
        if (finRid) finRid->str = "14108683";  // reverted duplicate with 8F03F4F9: must be flagged!
        const auto badDups = findDuplicateStoryReplayIds(badRoot);
        CHECK(badDups.size() == 1 && badDups[0] == "14108683");
    }
}

static void checkCatalogView(Storage& st, const char* tag) {
    std::fprintf(stderr, "-- %s\n", tag);
    const auto ms = st.getCatalogMissions();
    CHECK(ms.size() == 339);
    size_t total = 0;
    for (const auto& m : ms) {
        total += m.checkpoints.size();
        for (const auto& c : m.checkpoints) {
            if (unplayableStageReason(c.name)) {
                std::fprintf(stderr, "  unplayable listed: %08X %s\n", m.scriptHash, c.name.c_str());
                CHECK(!"unplayable checkpoint listed");
            }
        }
    }
    std::fprintf(stderr, "  listed checkpoints: %zu\n", total);
    CHECK(total == 2504 - 295);

    // La mami e' sempre la mami: 14 in the game list, CP #13 outrocs and #14 postmission are gone
    const CatalogMissionItem* mami = find(ms, 0x557D0EB1u);
    CHECK(mami != nullptr);
    CHECK(!hasCp(mami, 0xC10AE147u));  // outrocs
    CHECK(!hasCp(mami, 0xB2E547FBu));  // postmission
    CHECK(mami && mami->checkpoints.size() == 12);
    CHECK(hasCp(mami, 0x33824F3Bu));   // introcs stays
    CHECK(hasCp(mami, 0x554E9EF2u));   // CP #12 (excavator) stays
    // Check Out: `outro` gone, the branch listed after it (leave Lucia behind) stays
    const CatalogMissionItem* co = find(ms, 0x0B496285u);
    CHECK(!hasCpName(co, "outro"));
    CHECK(hasCpName(co, "loseenemies") && hasCpName(co, "meetlucia") && hasCpName(co, "meetbuddy"));
    // look-alike names that ARE playable
    CHECK(hasCpName(find(ms, 0xF88ECFB8u), "drivetooutro"));
    CHECK(!hasCpName(find(ms, 0xF88ECFB8u), "outrocs"));
    CHECK(!hasCpName(find(ms, 0xF88ECFB8u), "postmission"));
    CHECK(hasCpName(find(ms, 0xD7FA93B8u), "hiddenpassage"));
    CHECK(hasCpName(find(ms, 0x73E0C081u), "emeticsoutro"));
    CHECK(hasCpName(find(ms, 0xA84E304Au), "torturecomplete"));
    CHECK(hasCpName(find(ms, 0x0CB10EF9u), "chaseend"));
    CHECK(hasCpName(find(ms, 0x4FA9B1F3u), "postchase"));
    // the other end / passed / failed stages
    CHECK(!hasCpName(find(ms, 0x5D6C72C6u), "debugpass"));
    CHECK(!hasCpName(find(ms, 0x12A06BC0u), "postoutro"));
    CHECK(!hasCpName(find(ms, 0x4DEB9A45u), "missionpass"));
    CHECK(!hasCpName(find(ms, 0x14407421u), "missioncomplete"));
    CHECK(!hasCpName(find(ms, 0xFD01A51Au), "outrofailure"));
    CHECK(!hasCpName(find(ms, 0x0D200FDCu), "introfail"));
    // no mission loses all its checkpoints (only the 4 with none in the game data are empty)
    size_t empty = 0;
    for (const auto& m : ms) empty += m.checkpoints.empty();
    CHECK(empty == 4);
}

int main() {
    setLogSink(quietLog);
    // unit: exact-name rule
    CHECK(unplayableStageReason("outrocs") != nullptr);
    CHECK(unplayableStageReason("OUTRO") != nullptr);
    CHECK(unplayableStageReason("postmission") != nullptr);
    CHECK(unplayableStageReason("debugpass") != nullptr);
    CHECK(unplayableStageReason("drivetooutro") == nullptr);
    CHECK(unplayableStageReason("emeticsoutro") == nullptr);
    CHECK(unplayableStageReason("hiddenpassage") == nullptr);
    CHECK(unplayableStageReason("introcs") == nullptr);
    CHECK(unplayableStageReason("torturecomplete") == nullptr);
    CHECK(unplayableStageReason("") == nullptr);

    const char* src = std::getenv("DD_CATALOG");
    std::ifstream in(src ? src : "data/missions_catalog.json", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string catalog = ss.str();
    CHECK(catalog.size() > 100000);
    const fs::path tmp = fs::temp_directory_path() / "dd_test_catalog_playable";
    // no real saves root: safe mode (nothing on the save side is touched)
#ifdef _WIN32
    _putenv_s("LARP_DATA_DIR", (tmp / "no-saves").string().c_str());
#else
    setenv("LARP_DATA_DIR", (tmp / "no-saves").string().c_str(), 1);
#endif

    {
        Storage st;
        CHECK(st.init(makeDiary(tmp / "flagged", catalog), tmp / "none.txt"));
        checkCatalogView(st, "catalog with playable:false flags");
        checkReplayIds(catalog);

        // arming the unplayable CP is refused, nothing gets armed
        std::string t = st.armCatalogMission(0x557D0EB1u, 0xC10AE147u, 13, false, kCharAny, kLoadoutVanilla);
        CHECK(t.find("non giocabile") != std::string::npos);
        t = st.armCatalogMission(0x557D0EB1u, 0xB2E547FBu, 14, false, kCharAny, kLoadoutVanilla);
        CHECK(t.find("non giocabile") != std::string::npos);
        std::vector<SaveEntry> es;
        std::vector<CheckpointRec> cs;
        ArmedRec armed;
        PageState ps;
        MapBounds mb;
        st.getSnapshot(es, cs, armed, ps, mb);
        CHECK(!armed.active);
        // a playable CP still arms
        t = st.armCatalogMission(0x557D0EB1u, 0x554E9EF2u, 12, false, kCharAny, kLoadoutVanilla);
        CHECK(t.find("armato") != std::string::npos);
        st.disarmCheckpoint();

        // live checkpoints: the outro is never recorded, a playable stage is
        CheckpointInput ci;
        ci.missionScript = 0x557D0EB1u;
        ci.checkpointHash = 0xC10AE147u;
        ci.ord = 13;
        CHECK(st.recordCheckpoint(ci, LivePos{}, nullptr).empty());
        ci.checkpointHash = 0x554E9EF2u;
        ci.ord = 12;
        CHECK(!st.recordCheckpoint(ci, LivePos{}, nullptr).empty());
        st.getSnapshot(es, cs, armed, ps, mb);
        CHECK(cs.size() == 1 && cs[0].checkpointHash == 0x554E9EF2u);
        for (const auto& c : cs) CHECK(c.checkpointHash != 0xC10AE147u);
        st.shutdown();
    }
    {
        Storage st;
        const std::string old = stripFlags(catalog);
        CHECK(old.size() > 100000 && old.find("\"playable\"") == std::string::npos);
        CHECK(st.init(makeDiary(tmp / "unflagged", old), tmp / "none.txt"));
        checkCatalogView(st, "older catalog without flags (C++ name rule)");
        st.shutdown();
    }
    fs::remove_all(tmp);
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "OK", g_ok + g_fail, g_fail);
    return g_fail ? 1 : 0;
}
