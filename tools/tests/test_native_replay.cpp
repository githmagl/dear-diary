// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// Native fwui "Replay Missioni": RBF0 reader / writer and the SCRN_PauseMenu
// generator. Portable (Linux, ASan + UBSan). Run: tools/tests/run_native_replay.sh
//
// The vanilla SCRN_PauseMenu (5e9d2ab23d800c3a.zmt, Rockstar's bytes) is NOT in the repo. Point DD_VANILLA_PAUSE
// at a copy (your own pause menu layout file); DD_RBF_DIR optionally names a
// folder of .zmt files that must all round-trip byte for byte; DD_OUT_LAYOUT writes the generated layout
// (any RBF0 reader can read it back).
#include "dear_diary_capture.h"
#include "dear_diary_rbf.h"
#include "dear_diary_replay_ui.h"
#include "dear_diary_storage.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
namespace rbf = deardiary_rbf;
using namespace deardiary_replay_ui;
using deardiary_storage::CatalogMissionItem;
using deardiary_storage::Storage;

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

static std::vector<uint8_t> readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static double msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

static void testLongTokens() {
    // > 0x1000 names: ids 0x1000..0x1FFF must use 0xFFFE + u32 (the short form would overlap the type bits)
    rbf::Doc d;
    d.root = rbf::element("Root");
    for (int i = 0; i < 0x1400; ++i) {
        rbf::Node n = rbf::element("n" + std::to_string(i));
        rbf::Attr a;
        a.name = "a" + std::to_string(i % 7);
        a.type = 6;
        a.str = "v";
        n.attrs.push_back(a);
        n.kids.push_back(rbf::textNode("t"));
        rbf::Node leaf;
        leaf.kind = rbf::Kind::Int;
        leaf.name = "i" + std::to_string(i);
        leaf.raw = uint64_t(-int64_t(i));
        n.kids.push_back(leaf);
        d.root.kids.push_back(n);
    }
    std::vector<uint8_t> out, again;
    std::string err;
    CHECK(rbf::write(d, out, &err));
    rbf::Doc back;
    CHECK(rbf::parse(out.data(), out.size(), back, &err));
    CHECK(rbf::write(back, again, &err));
    CHECK(out == again);
    CHECK(back.root.kids.size() == 0x1400 && back.root.kids.back().name == "n5119");
    CHECK(back.root.kids.back().kids.size() == 2 && back.root.kids.back().kids[1].raw == uint64_t(-int64_t(5119)));
    // every short token's id is < 0x1000: scan for a long token
    size_t longTokens = 0;
    for (size_t i = 0; i + 1 < out.size(); ++i)
        if (out[i] == 0xFE && out[i + 1] == 0xFF) ++longTokens;
    CHECK(longTokens >= 0x400);
    // malformed inputs never crash (ASan) and are refused
    for (size_t cut = 0; cut < 64 && cut < out.size(); ++cut) {
        rbf::Doc x;
        CHECK(!rbf::parse(out.data(), cut, x, &err));
    }
    std::vector<uint8_t> bad = out;
    bad[12] = 0x7F;  // an out-of-order name id
    rbf::Doc x;
    (void)rbf::parse(bad.data(), bad.size(), x, &err);
}

static bool roundTrip(const std::vector<uint8_t>& b, std::string* err) {
    rbf::Doc d;
    std::vector<uint8_t> o;
    return rbf::parse(b.data(), b.size(), d, err) && rbf::write(d, o, err) && o == b;
}

// every SubscreenLink of the generated screen points at an existing sub-screen (or fwuiExitSubscreen)
static void checkLinks(const rbf::Node& screen, size_t& links, size_t& missing, std::set<std::string>& subscreens) {
    std::function<void(const rbf::Node&)> collect = [&](const rbf::Node& n) {
        if (n.kind != rbf::Kind::Element) return;
        if (n.name == "Item" && rbf::itemType(n) == "rage__fwuiSubScreen") subscreens.insert(rbf::itemName(n));
        for (const auto& k : n.kids) collect(k);
    };
    collect(screen);
    std::function<void(const rbf::Node&)> walk = [&](const rbf::Node& n) {
        if (n.kind != rbf::Kind::Element) return;
        if (n.name == "SubscreenLink") {
            ++links;
            const std::string t = rbf::textOf(n);
            if (t != "fwuiExitSubscreen" && !subscreens.count(t)) {
                ++missing;
                std::fprintf(stderr, "  dangling SubscreenLink %s\n", t.c_str());
            }
        }
        for (const auto& k : n.kids) walk(k);
    };
    walk(screen);
}

int main() {
    deardiary_storage::setLogSink([](const char*) {});
    testLongTokens();

    const char* vp = std::getenv("DD_VANILLA_PAUSE");
    const std::vector<uint8_t> vanilla = vp ? readFile(vp) : std::vector<uint8_t>();
    if (vanilla.empty()) {
        std::fprintf(stderr, "DD_VANILLA_PAUSE not set / unreadable: generator tests skipped\n");
    } else {
        std::string err;
        CHECK(layout::isVanillaPause(vanilla.data(), vanilla.size()));
        CHECK(roundTrip(vanilla, &err));
        std::vector<uint8_t> tampered = vanilla;
        tampered[2000] ^= 1;
        CHECK(!layout::isVanillaPause(tampered.data(), tampered.size()));
        layout::Builder refused;
        CHECK(!refused.init(tampered.data(), tampered.size(), &err));
    }
    if (const char* dir = std::getenv("DD_RBF_DIR")) {
        size_t ok = 0, bad = 0;
        for (const auto& e : fs::recursive_directory_iterator(dir)) {
            if (!e.is_regular_file() || e.path().extension() != ".zmt") continue;
            const auto b = readFile(e.path());
            if (b.size() < 4 || std::memcmp(b.data(), "RBF0", 4) != 0) continue;
            std::string err;
            if (roundTrip(b, &err)) ++ok;
            else {
                ++bad;
                std::fprintf(stderr, "  round-trip failed: %s (%s)\n", e.path().c_str(), err.c_str());
            }
        }
        std::fprintf(stderr, "RBF0 round-trip: %zu identical, %zu failed (%s)\n", ok, bad, dir);
        CHECK(ok > 0 && bad == 0);
    }

    // real catalog through the storage (playable checkpoints only)
    const char* src = std::getenv("DD_CATALOG");
    std::ifstream in(src ? src : "data/missions_catalog.json", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    const fs::path tmp = fs::temp_directory_path() / "dd_test_native_replay";
    fs::remove_all(tmp);
    fs::create_directories(tmp / "diary" / "data");
    std::ofstream(tmp / "diary" / "data" / "missions_catalog.json", std::ios::binary) << ss.str();
    setenv("LARP_DATA_DIR", (tmp / "no-saves").string().c_str(), 1);
    Storage st;
    CHECK(st.init(tmp / "diary", tmp / "none.txt"));
    const std::vector<CatalogMissionItem> cat = st.getCatalogMissions();
    CHECK(cat.size() > 300);

    for (int variant = 0; variant < 4; ++variant) {
        const int side = variant < 2;
        model::Options o;
        o.includeSide = side != 0;
        o.slimRows = variant & 1;
        o.showAllMissions = true;
        o.lastScript = 0x557D0EB1u;  // La mami è sempre la mami
        model::Menu menu;
        auto t0 = std::chrono::steady_clock::now();
        CHECK(model::buildMenu(cat, o, menu));
        const double menuMs = msSince(t0);
        CHECK(menu.error.empty());
        size_t rows = 0, cps = 0, story = 0;
        for (const auto& p : menu.layout.pages) rows += p.rows.size();
        for (const auto& m : menu.missions) {
            cps += m.checkpoints.size();
            story += model::matchesFilter(m, model::kFilterStory);
        }
        std::fprintf(stderr, "%s: %zu missions (%zu story), %zu CP, %zu pages, %zu rows, %zu events, menu %.1f ms\n",
                     variant == 0 ? "A-full story+side" : variant == 1 ? "A-full story+side, soviet rows" : variant == 2 ? "A-full story only" : "A-full story only, soviet rows", menu.missions.size(), story, cps,
                     menu.layout.pages.size(), rows, menu.actions.size(), menuMs);
        CHECK(menu.layout.pages.size() > 90);
        CHECK(menu.layout.pages[0].name == "SS_DD_Replay");
        CHECK(menu.layout.pages[0].rows[0].label.rfind("Ultima: ", 0) == 0);
        // every checkpoint row has an action that resolves to its own mission / checkpoint
        size_t launches = 0;
        for (const auto& [h, a] : menu.actions) {
            CHECK(joaatStr(a.name) == h);
            if (a.kind != model::Action::kLaunch) continue;
            ++launches;
            LaunchRequest r;
            CHECK(model::launchRequest(menu, a, o, r));
            CHECK(r.checkpointHash != 0 && r.missionScript == menu.missions[size_t(a.mission)].scriptHash);
            CHECK(a.forceStory == (a.name.rfind("dd_sr_", 0) == 0));
            CHECK(!a.forceStory || r.storyResume);
        }
        CHECK(launches >= cps);
        // print where the E2E target lives (La mami CP #9) for the input script
        for (size_t pi = 0; pi < menu.layout.pages.size(); ++pi) {
            const auto& p = menu.layout.pages[pi];
            for (size_t ri = 0; ri < p.rows.size(); ++ri) {
                const auto& r = p.rows[ri];
                if (r.subscreen.rfind("SS_DD_M_", 0) == 0 || r.subscreen.rfind("SS_DD_Ch", 0) == 0 || r.event.find("557d0eb1_fd01d132") != std::string::npos)
                    if (r.label.find("mami") != std::string::npos || r.event.find("557d0eb1_fd01d132") != std::string::npos ||
                        p.name == "SS_DD_Replay")
                        std::fprintf(stderr, "  %-14s row %2zu: %s -> %s %s\n", p.name.c_str(), ri, r.label.c_str(),
                                     r.subscreen.c_str(), r.event.c_str());
            }
        }

        if (vanilla.empty()) continue;
        layout::Builder b;
        std::string err;
        t0 = std::chrono::steady_clock::now();
        CHECK(b.init(vanilla.data(), vanilla.size(), &err));
        const double initMs = msSince(t0);
        if (!err.empty()) std::fprintf(stderr, "  init: %s\n", err.c_str());
        std::vector<uint8_t> out;
        layout::Stats stats;
        t0 = std::chrono::steady_clock::now();
        CHECK(b.build(menu.layout, out, &stats, &err));
        const double buildMs = msSince(t0);
        std::fprintf(stderr, "  layout: %zu bytes, %zu pages, %zu rows, %zu objects; init %.1f ms, build %.1f ms\n",
                     stats.bytes, stats.pages, stats.rows, stats.objects, initMs, buildMs);
        rbf::Doc d;
        t0 = std::chrono::steady_clock::now();
        CHECK(rbf::parse(out.data(), out.size(), d, &err));
        std::fprintf(stderr, "  re-parse %.1f ms\n", msSince(t0));
        std::vector<uint8_t> again;
        CHECK(rbf::write(d, again, &err) && again == out);
        CHECK(rbf::itemName(d.root) == "SCRN_PauseMenu");
        // Partita: Salva, Carica, Replay Missioni, Nuova, Esci
        rbf::Node* stack = rbf::findItem(d.root, "STACK_Navigation_SaveGame_Index");
        CHECK(stack != nullptr);
        if (stack) {
            std::vector<std::string> names;
            for (const auto& k : rbf::child(*stack, "Children")->kids) names.push_back(rbf::itemName(k));
            CHECK(names.size() == 7 && names[2] == "PREFAB_List_Item_Load" && names[3] == "PREFAB_List_Item_DD_Replay");
        }
        size_t links = 0, missing = 0;
        std::set<std::string> subs;
        checkLinks(d.root, links, missing, subs);
        CHECK(missing == 0);
        CHECK(subs.size() == menu.layout.pages.size() + 2);
        std::fprintf(stderr, "  %zu SubscreenLinks, %zu sub-screens\n", links, subs.size());
        // nesting (E1): SS_DD_M_<La mami> lives in SS_DD_Ch_3 in SS_DD_Replay in Partita; the Back hotkey of our pages
        // posts DEAR_DIARY dd_back; Partita's blade is hidden while SS_DD_Replay is open
        {
            std::vector<std::string> chain;
            std::function<bool(const rbf::Node&)> find = [&](const rbf::Node& n) -> bool {
                if (n.kind != rbf::Kind::Element) return false;
                const bool sub = n.name == "Item" && rbf::itemType(n) == "rage__fwuiSubScreen";
                if (sub) chain.push_back(rbf::itemName(n));
                if (sub && chain.back() == "SS_DD_M_37") return true;
                for (const auto& k : n.kids)
                    if (find(k)) return true;
                if (sub) chain.pop_back();
                return false;
            };
            CHECK(find(d.root));
            CHECK((chain == std::vector<std::string>{"SS_SaveGame_Index_Open", "SS_DD_Replay", "SS_DD_Ch_3", "SS_DD_M_37"}));
            rbf::Node* m37 = rbf::findItem(d.root, "SS_DD_M_37");
            rbf::Node* hk = m37 ? rbf::behavior(*m37, "selectable") : nullptr;
            CHECK(hk && rbf::textOf(*rbf::child(*rbf::child(*hk, "ScriptEventOp"), "HashParameter")) == "dd_back");
            rbf::Node* partita = rbf::findItem(d.root, "SS_SaveGame_Index_Open");
            rbf::Node* blade = partita ? &rbf::child(*partita, "Children")->kids[0] : nullptr;
            CHECK(blade && rbf::itemName(*blade) == "PAN_DD_Hidden_By_Child");
            size_t reqs = 0;
            std::string path;
            if (blade) {
                const rbf::Node* bs = rbf::child(*blade, "BindingSet");
                const rbf::Node* lr = bs ? rbf::child(*bs, "LinkRequests") : nullptr;
                reqs = lr ? lr->kids.size() : 0;
                const rbf::Node* setup = lr && !lr->kids.empty() ? rbf::child(lr->kids[0], "BindingSetup") : nullptr;
                const rbf::Node* pth = setup ? rbf::child(*setup, "Path") : nullptr;
                path = pth ? rbf::textOf(*pth) : "";
            }
            CHECK(reqs == 1);
            CHECK(path == "@.SCRN_PauseMenu.Children.SS_SaveGame_Index_Open.Children.SS_DD_Replay.Visible");
            // one wrapper per parent (26 LinkRequests for the 26 missions of Capitolo 3), never a chain
            rbf::Node* ch3 = rbf::findItem(d.root, "SS_DD_Ch_3");
            rbf::Node* w = ch3 ? &rbf::child(*ch3, "Children")->kids[0] : nullptr;
            CHECK(w && rbf::itemName(*w) == "PAN_DD_Hidden_By_Child");
            CHECK(w && rbf::itemName(rbf::child(*w, "Children")->kids[0]) != "PAN_DD_Hidden_By_Child");
            const rbf::Node* lr3 = w ? rbf::child(*rbf::child(*w, "BindingSet"), "LinkRequests") : nullptr;
            CHECK(lr3 && lr3->kids.size() == 26);
            std::function<int(const rbf::Node&)> depth = [&](const rbf::Node& n) {
                int m = 0;
                for (const auto& k : n.kids)
                    if (k.kind == rbf::Kind::Element) m = std::max(m, depth(k));
                return m + 1;
            };
            const int dep = depth(d.root);
            printf("  tree depth %d (vanilla 28, game UI max 36)\n", dep);
            CHECK(dep <= 48);
        }
        // a mission page with many checkpoints is wrapped in a ScrollViewer around the vanilla stack
        CHECK(rbf::findItem(d.root, "SV_DD_List") != nullptr);
        {
            // E2 (runs B2..B10): the viewer owns the navigation, names its scroll bar sibling inside the host panel,
            // and the stack it moves has its own sprite
            rbf::Node* host = nullptr;
            size_t idx = 0;
            rbf::Node* sv = rbf::findItem(d.root, "SV_DD_List", &host, &idx);
            CHECK(sv && host && host->name == "Children" && host->kids.size() == 2);
            CHECK(host && host->kids.size() == 2 && rbf::itemName(host->kids[1]) == "PAN_ScrollBar_Container");
            const rbf::Node* path = sv ? rbf::child(*sv, "ScrollBarObjectPathLocal") : nullptr;
            CHECK(path && rbf::child(*path, "pathElements") && rbf::child(*path, "pathElements")->kids.size() == 3);
            const rbf::Node* st = sv ? &rbf::child(*sv, "Children")->kids[0] : nullptr;
            bool nav = false, sprite = false;
            if (st)
                if (const rbf::Node* bs = rbf::child(*st, "BehaviorSet"))
                    for (const auto& b : rbf::child(*bs, "Behaviors")->kids) {
                        nav = nav || rbf::itemType(b) == "uiScreenNavigationBehavior";
                        sprite = sprite || rbf::itemType(b) == "rage__fwuiDisplayObjectBehavior";
                    }
            CHECK(!nav && sprite);
            CHECK(sv && rbf::behavior(*sv, "navigable") != nullptr);
        }
        // the vanilla part is untouched: SS_Mission_Options still there, Partita keeps its Back hotkey
        CHECK(rbf::findItem(d.root, "SS_Mission_Options") != nullptr);
        if (variant == 0) {
            if (const char* o2 = std::getenv("DD_OUT_LAYOUT")) {
                std::ofstream(o2, std::ios::binary).write(reinterpret_cast<const char*>(out.data()), long(out.size()));
                std::fprintf(stderr, "  written %s\n", o2);
            }
        }
    }
    // ---- Native Save / Load (2a Delete, 2b Filters, 2c Pagination >160, 2d Detail panel, 2e Savegame+) ----
    {
        std::vector<SaveItem> saves;
        for (int i = 0; i < 200; ++i) {
            SaveItem s;
            s.id = "save_" + std::to_string(i);
            s.title = "Missione " + std::to_string(i);
            s.subtitle = "Vice Beach 21/12 09:00";
            s.timestamp = "2026-12-21 09:00";
            s.place = "Vice Beach";
            s.district = "Vice City";
            s.region = "Leonida";
            s.clockStr = "14:30";
            s.pct = "42%";
            s.activeMissions = "Boobie Trap, Real Dimez";
            if (i % 10 == 0) {
                s.isCheckpoint = true;
                s.kind = "checkpoint";
                s.baseSaveId = "save_1";
                s.cpOrd = 3;
                s.cpScene = "Inseguimento";
            } else if (i % 4 == 0) {
                s.kind = "quicksave";
            } else if (i % 3 == 0) {
                s.kind = "autosave";
            } else {
                s.kind = "manual";
            }
            s.starred = (i % 7 == 0);
            saves.push_back(std::move(s));
        }
        model::Options opt;
        opt.includeSide = true;
        opt.slimRows = true;
        opt.replaceSaveLoad = true;
        opt.showAllMissions = true;
        opt.savePageOffset = 0;
        model::Menu menu;
        CHECK(model::buildMenu(cat, saves, opt, menu));
        CHECK(menu.error.empty());
        CHECK(!menu.layout.saveEntry.event.empty());
        CHECK(menu.layout.loadEntry.subscreen == "SS_DD_Load");
        auto findPage = [&](const std::string& name) -> const layout::Page* {
            for (const auto& p : menu.layout.pages)
                if (p.name == name) return &p;
            return nullptr;
        };
        const layout::Page* p1 = findPage("SS_DD_Load");
        const layout::Page* pInv = findPage("SS_DD_Load_Inv");
        const layout::Page* pCh3 = findPage("SS_DD_Ch_3");
        CHECK(p1 && pInv && pCh3);
        CHECK(p1->split && p1->tabOf.empty() && p1->flipSubscreen == "SS_DD_Load_Inv" && p1->parent.empty() && p1->tabs.size() == 6);
        CHECK(pInv->split && pInv->tabOf == "SS_DD_Load" && pInv->flipSubscreen == "fwuiExitSubscreen" && pInv->parent == "SS_DD_Load" && pInv->tabs.size() == 6);
        CHECK(p1->previewTxd == "dd_diary_txd" && p1->previewTex == "dd_preview");
        CHECK(pCh3->split && pCh3->previewTxd == "dd_diary_txd" && pCh3->previewTex == "dd_preview");
        CHECK(menu.pagePreviews.count("SS_DD_Ch_3") == 1 && !menu.pagePreviews["SS_DD_Ch_3"].empty());
        auto actionOf = [&](const std::string& ev) -> const model::Action* {
            auto it = menu.actions.find(joaatStr(ev));
            return it == menu.actions.end() || it->second.name != ev ? nullptr : &it->second;
        };
        // Every save row, in every list: focus -> its own picture, A -> the question, Y -> the options, L3 -> the
        // other order. Each of them about the same save.
        for (const layout::Page* pg : {p1, pInv}) {
            const bool inv = pg == pInv;
            const std::string sfx = inv ? "_Inv" : "";
            for (const layout::Tab& t : pg->tabs) {
                size_t saveRows = 0;
                CHECK(!t.label.empty() && !t.subtitle.empty() && !t.rows.empty());
                for (const layout::Row& r : t.rows) {
                    if (r.date.empty()) continue;  // next / previous page
                    ++saveRows;
                    const model::Action *fo = actionOf(r.focusEvent), *pk = actionOf(r.event);
                    CHECK(fo && fo->kind == model::Action::kFocusSave && pk && pk->kind == model::Action::kPickSave);
                    if (!fo || !pk) continue;
                    CHECK(fo->cp == pk->cp && r.toggleEvent == r.event && !r.exitToGame && !r.toggleExitToGame);
                    const SaveItem& sv = menu.saves[size_t(pk->cp)];
                    CHECK(r.event == "dd_pk_" + sv.id && r.label == sv.title + " (42%)");
                    CHECK(r.date == "21/12/2026  09:00");
                    CHECK(r.subscreen == (sv.isCheckpoint ? "SS_DD_Ask_Cp" : "SS_DD_Ask_Save") + sfx);
                    CHECK(r.toggleSubscreen == std::string(sv.isCheckpoint ? "SS_DD_Opt_Cp" : "SS_DD_Opt_Save") +
                                                   (sv.starred ? "_Fav" : "") + sfx);
                    CHECK(findPage(r.subscreen) && findPage(r.toggleSubscreen));
                }
                CHECK(saveRows == model::kSavesPerTab);
            }
            const layout::Page *cp = findPage("SS_DD_Ask_Cp" + sfx), *sv = findPage("SS_DD_Ask_Save" + sfx),
                               *del = findPage("SS_DD_Ask_Del" + sfx);
            CHECK(cp && sv && del && cp->parent == pg->name && sv->parent == pg->name && del->parent == pg->name);
            if (!cp || !sv || !del) continue;
            CHECK(cp->subtitle == "Vuoi caricare il save base o il checkpoint?" && cp->rows.size() == 3);
            CHECK(actionOf(cp->rows[0].event)->kind == model::Action::kLoadPicked && cp->rows[0].exitToGame);
            CHECK(actionOf(cp->rows[1].event)->kind == model::Action::kLoadPickedBase && cp->rows[1].exitToGame);
            CHECK(cp->rows[2].subscreen == "fwuiExitSubscreen" && !cp->rows[2].exitToGame);
            CHECK(sv->rows.size() == 2 && actionOf(sv->rows[0].event)->kind == model::Action::kLoadPicked);
            CHECK(del->rows.size() == 2 && actionOf(del->rows[0].event)->kind == model::Action::kSubBack &&
                  actionOf(del->rows[1].event)->kind == model::Action::kDeletePicked);
        }
        // Manual: what the player saved, no autosaves and no checkpoints
        for (const layout::Page* pg : {p1, pInv}) {
            CHECK(pg->tabs[2].label == "Manuali");
            for (const layout::Row& r : pg->tabs[2].rows) {
                if (r.date.empty()) continue;
                const SaveItem& sv = menu.saves[size_t(actionOf(r.event)->cp)];
                CHECK(!sv.isCheckpoint && sv.kind != "autosave");
            }
        }
        // the game's own Save / Load: no page and no event of ours there, Mission Replay as before
        {
            model::Options o2 = opt;
            o2.replaceSaveLoad = false;
            model::Menu m2;
            CHECK(model::buildMenu(cat, {}, o2, m2));
            CHECK(m2.layout.saveEntry.event.empty() && m2.layout.loadEntry.subscreen.empty() && m2.layout.loadEntry.event.empty());
            bool chapter = false;
            for (const auto& p : m2.layout.pages) {
                CHECK(p.name.rfind("SS_DD_Load", 0) != 0 && p.name.rfind("SS_DD_Ask", 0) != 0);
                chapter |= p.name == "SS_DD_Ch_3";
            }
            CHECK(chapter && m2.layout.entry.label == menu.layout.entry.label);
        }
        // the other order is the same list the other way round
        {
            const SaveItem &a = menu.saves[size_t(actionOf(p1->tabs[0].rows[0].event)->cp)],
                           &b = menu.saves[size_t(actionOf(pInv->tabs[0].rows[0].event)->cp)];
            CHECK(a.id == "save_0" && b.id == "save_199");
        }
        // run options in the mod host's settings (PengVIn): no rows and no pages for them
        {
            model::Options o2 = opt;
            o2.hostRunOptions = true;
            model::Menu m2;
            CHECK(model::buildMenu(cat, saves, o2, m2));
            CHECK(m2.layout.pages.size() == menu.layout.pages.size() - 3);
            for (const auto& p : m2.layout.pages)
                for (const auto& r : p.rows) CHECK(r.subscreen != "SS_DD_Opt_Char" && r.subscreen != "SS_DD_Opt_Mode");
        }

        // English UI build check
        {
            model::Options optEn = opt;
            optEn.english = true;
            model::Menu menuEn;
            CHECK(model::buildMenu(cat, saves, optEn, menuEn));
            CHECK(menuEn.error.empty());
            CHECK(menuEn.layout.entry.label == "Mission Replay");
            const layout::Page* pEn = nullptr;
            for (const auto& p : menuEn.layout.pages)
                if (p.name == "SS_DD_Load") pEn = &p;
            CHECK(pEn && pEn->header.find("Load Game") != std::string::npos);
        }

        // Window 2 (offset 15 -> page 2/14 with Prev window action)
        opt.savePageOffset = model::kSavesPerTab;
        model::Menu menu2;
        CHECK(model::buildMenu(cat, saves, opt, menu2));
        bool sawPrevWin = false;
        for (const auto& kv : menu2.actions)
            if (kv.second.kind == model::Action::kSavePagePrev) sawPrevWin = true;
        CHECK(sawPrevWin);
        const layout::Page* p2 = nullptr;
        for (const auto& p : menu2.layout.pages)
            if (p.name == "SS_DD_Load") p2 = &p;
        CHECK(p2 && p2->header.find("(2/14)") != std::string::npos);
        if (!vanilla.empty()) {
            layout::Builder bld;
            std::string berr;
            CHECK(bld.init(vanilla.data(), vanilla.size(), &berr));
            std::vector<uint8_t> out;
            layout::Stats st;
            CHECK(bld.build(menu.layout, out, &st, &berr));
            rbf::Doc parsed;
            CHECK(rbf::parse(out.data(), out.size(), parsed, &berr));
            // Invariants across all 1,168 vanilla UI layouts:
            //  1. No rage__fwuiGrid may lack both Style and SpecializedLayoutParams.
            //  2. No relative PATH_LOCAL in BindingSetup may exceed 15 segments (16-segment engine stack cap).
            size_t badGrids = 0, maxDepth = 0, longRelPaths = 0;
            std::function<void(const rbf::Node&, size_t)> checkTree = [&](const rbf::Node& nd, size_t depth) {
                if (nd.kind != rbf::Kind::Element) return;
                if (depth > maxDepth) maxDepth = depth;
                if (nd.name == "Item" && rbf::itemType(nd) == "rage__fwuiGrid") {
                    if (!rbf::child(nd, "Style") && !rbf::child(nd, "SpecializedLayoutParams")) {
                        ++badGrids;
                        std::fprintf(stderr, "  GRID missing Style and SpecializedLayoutParams: %s\n",
                                     rbf::itemName(nd).c_str());
                    }
                }
                if (nd.name == "Path") {
                    const std::string p = rbf::textOf(nd);
                    if (!p.empty() && p[0] == '^') {
                        size_t segs = 1;
                        for (char c : p) if (c == '.') ++segs;
                        if (segs > 15) {
                            ++longRelPaths;
                            std::fprintf(stderr, "  RELATIVE PATH_LOCAL TOO LONG (%zu segs): %s\n", segs, p.c_str());
                        }
                    }
                }
                for (const auto& k : nd.kids) checkTree(k, depth + 1);
            };
            checkTree(parsed.root, 1);
            // Every local path of our pages leads somewhere: "^" is the XML parent, "@" the screen's parent, a name is an
            // Item inside a Children collection, the last segment a property.
            size_t paths = 0, broken = 0, twins = 0, gated = 0;
            std::vector<const rbf::Node*> up;
            std::function<void(const rbf::Node&, bool)> walk = [&](const rbf::Node& nd, bool ours) {
                if (nd.kind != rbf::Kind::Element) return;
                ours = ours || (nd.name == "Item" && rbf::itemName(nd).rfind("SS_DD_", 0) == 0);
                up.push_back(&nd);
                const rbf::Node* bs = nd.name == "Item" ? rbf::child(nd, "BindingSet") : nullptr;
                const rbf::Node* lr = ours && bs ? rbf::child(*bs, "LinkRequests") : nullptr;
                for (size_t q = 0; lr && q < lr->kids.size(); ++q) {
                    const rbf::Node* pth = rbf::child(*rbf::child(lr->kids[q], "BindingSetup"), "Path");
                    const rbf::Node* mem = rbf::child(*rbf::child(lr->kids[q], "MemberPath"), "Path");
                    if (rbf::textOf(*mem) == "BehaviorSet.Behaviors.navigable.Enabled") {
                        const rbf::Node* bh = rbf::child(*rbf::child(nd, "BehaviorSet"), "Behaviors");
                        for (const auto& k : bh->kids) gated += rbf::itemName(k) == "navigable";
                    }
                    std::vector<std::string> seg;
                    std::stringstream ss(rbf::textOf(*pth));
                    for (std::string x; std::getline(ss, x, '.');) seg.push_back(x);
                    ++paths;
                    size_t at = up.size() - 1, i = 0;
                    const rbf::Node* cur = &nd;
                    if (seg[0] == "@") {
                        cur = seg[1] == "SCRN_PauseMenu" ? &parsed.root : nullptr;
                        i = 2;
                    } else {
                        for (; i < seg.size() && seg[i] == "^" && at > 0; ++i) cur = up[--at];
                    }
                    for (; cur && i + 1 < seg.size(); ++i) {
                        const rbf::Node* next = nullptr;
                        if (cur->name == "Children" || cur->name == "Behaviors") {
                            for (const auto& k : cur->kids)
                                if (k.kind == rbf::Kind::Element && rbf::itemName(k) == seg[i]) next = &k;
                        } else {
                            next = rbf::child(*cur, seg[i]);
                        }
                        cur = next;
                    }
                    if (!cur || cur->name != "Item") {
                        ++broken;
                        std::fprintf(stderr, "  PATH LEADS NOWHERE: %s: %s\n", rbf::itemName(nd).c_str(), rbf::textOf(*pth).c_str());
                    } else if (seg.back() == "CurrentContentIndex") {
                        CHECK(rbf::itemType(*cur) == "rage__fwuiTabControl");
                        ++twins;
                    } else if (seg.back() == "Active") {
                        CHECK(rbf::itemType(*cur) == "rage__fwuiTabItemControl");
                    }
                }
                for (const auto& k : nd.kids) walk(k, ours);
                up.pop_back();
            };
            walk(parsed.root, false);
            std::fprintf(stderr, "  %zu local paths followed, %zu broken\n", paths, broken);
            CHECK(paths > 100 && broken == 0);
            CHECK(twins == 1 && gated == 10);  // two pages of five lists: only the list on screen takes input
            // fwui objects (pool) of the whole screen
            size_t fwui = 0;
            std::function<void(const rbf::Node&)> count = [&](const rbf::Node& nd) {
                const std::string ty = nd.name == "Item" ? rbf::itemType(nd) : "";
                if (rbf::child(nd, "LayoutParams") || ty == "rage__fwuiGrid") ++fwui;
                for (const auto& k : nd.kids)
                    if (k.kind == rbf::Kind::Element) count(k);
            };
            count(parsed.root);
            std::fprintf(stderr, "  %zu fwui objects\n", fwui);
            CHECK(badGrids == 0);
            CHECK(longRelPaths == 0);
            CHECK(maxDepth <= 48);
            if (const char* o = std::getenv("DD_OUT_SAVELOAD_LAYOUT")) {
                std::ofstream(o, std::ios::binary).write(reinterpret_cast<const char*>(out.data()),
                                                         std::streamsize(out.size()));
                std::fprintf(stderr, "  written %s\n", o);
            }
            std::fprintf(stderr,
                         "  Native Save/Load RBF0 build+parse: %zu bytes, %zu pages, %zu rows, %zu objects, maxDepth=%zu, badGrids=%zu, longRelPaths=%zu\n",
                         st.bytes, st.pages, st.rows, st.objects, maxDepth, badGrids, longRelPaths);
        }
        std::fprintf(stderr, "Native Save/Load (200 saves, vanilla tabs both ways, L3, question on A, options on Y): done\n");
    }

    // ---- Spoiler filter in Replay Missioni (completed / Vault / recorded CP / unreadable / Show all missions) ----
    {
        auto findPage = [](const model::Menu& m, const std::string& name) -> const layout::Page* {
            for (const auto& p : m.layout.pages)
                if (p.name == name) return &p;
            return nullptr;
        };
        auto hasRowContaining = [](const layout::Page* p, const std::string& needle) -> bool {
            if (!p) return false;
            for (const auto& r : p->rows)
                if (r.label.find(needle) != std::string::npos) return true;
            return false;
        };
        auto hasCompletionId = [](const CatalogMissionItem& m, uint32_t h) -> bool {
            for (uint32_t id : m.completionIds)
                if (id == h) return true;
            return false;
        };

        // 0. Defaults & catalog completion IDs
        {
            model::Options def;
            CHECK(!def.showAllMissions);
            const CatalogMissionItem *co = nullptr, *ch = nullptr, *pr = nullptr;
            for (const auto& m : cat) {
                if (m.scriptHash == 0x0B496285u) co = &m;  // Checking Out (violent & non-violent)
                if (m.scriptHash == 0x541853B2u) ch = &m;  // Coming Home (two flow variants)
                if (m.scriptHash == 0xB5DDD565u) pr = &m;  // Prologue
            }
            CHECK(co && hasCompletionId(*co, 0x23BF8778u) && hasCompletionId(*co, 0xE0F59574u));
            CHECK(ch && hasCompletionId(*ch, 0x7E930962u) && hasCompletionId(*ch, 0xE5A812FEu));
            CHECK(pr && hasCompletionId(*pr, 0x62131F35u));
        }

        // Sample save with mixed finished / unfinished activatable missions (including a comma-containing title)
        SaveItem sampleSave;
        sampleSave.id = "save_spoiler_check";
        sampleSave.title = "Prologo";
        sampleSave.timestamp = "2026-12-26 12:00";
        sampleSave.kind = "manual";
        sampleSave.activeMissions = "Check out, La mami \xC3\xA8 sempre la mami, Twist Wrist, Smash, Grab, Feng Shui";

        // 1. Nessuna missione finita (showAllMissions = false, completionReadable = true)
        {
            model::Options o;
            o.includeSide = true;
            o.replaceSaveLoad = true;
            o.completionReadable = true;
            o.lastScript = 0x557D0EB1u;  // unfinished La mami must NOT appear as Ultima missione
            model::Menu m;
            CHECK(model::buildMenu(cat, {sampleSave}, o, m));
            CHECK(m.error.empty());
            CHECK(m.missions.empty());
            CHECK(m.finishedTotalCount == 0 && m.recordedOnlyCount == 0);
            CHECK(m.pagePreviews.empty());
            CHECK(!findPage(m, "SS_DD_Ch_1") && !findPage(m, "SS_DD_Ch_3") && !findPage(m, "SS_DD_Side") &&
                  !findPage(m, "SS_DD_Last"));
            const layout::Page* root = findPage(m, "SS_DD_Replay");
            CHECK(root != nullptr);
            CHECK(hasRowContaining(root, "Nessuna missione completata"));
            CHECK(hasRowContaining(root, "Mostra tutte le missioni"));
            CHECK(hasRowContaining(root, "F4 > Dear Diary"));
            CHECK(!hasRowContaining(root, "Ultima:"));
            CHECK(m.saves.size() == 1 && m.saves[0].activeMissions.empty());

            // English + PengVIn variant
            o.english = true;
            o.hostRunOptions = true;
            model::Menu mEn;
            CHECK(model::buildMenu(cat, {sampleSave}, o, mEn));
            const layout::Page* rootEn = findPage(mEn, "SS_DD_Replay");
            CHECK(hasRowContaining(rootEn, "No completed missions yet"));
            CHECK(hasRowContaining(rootEn, "Show all missions"));
            CHECK(hasRowContaining(rootEn, "PengVIn > Mods > Dear Diary"));
        }

        // 2. Alcune missioni finite (native + Vault + side mission; chapter counts, Ultima, preview & activeMissions)
        {
            std::vector<CatalogMissionItem> catSome = cat;
            for (auto& m : catSome) {
                if (m.scriptHash == 0xE01162B1u) m.vaultCompleted = true;  // Feng Shui (Ch 1) from Vault
            }
            model::Options o;
            o.includeSide = true;
            o.replaceSaveLoad = true;
            o.completionReadable = true;
            o.completedScripts = {
                0xB5DDD565u,  // Prologue (Ch 1)
                0x0B496285u,  // Checking Out (Ch 2)
                0x05DFEEA1u,  // Advanced Skunk Apeonomics (side)
                0xF88ECFB8u,  // Twist Wrist, Smash, Grab (Ch 3 / comma in EN title)
            };
            o.lastScript = 0x557D0EB1u;  // unfinished La mami -> must NOT show Ultima
            model::Menu m;
            CHECK(model::buildMenu(catSome, {sampleSave}, o, m));
            CHECK(m.error.empty());
            CHECK(m.missions.size() == 5);
            CHECK(m.finishedNativeCount == 4 && m.finishedVaultCount == 1 && m.finishedTotalCount == 5 &&
                  m.recordedOnlyCount == 0);
            const layout::Page* root = findPage(m, "SS_DD_Replay");
            CHECK(root != nullptr);
            CHECK(!hasRowContaining(root, "Ultima:"));
            CHECK(!findPage(m, "SS_DD_Last"));
            CHECK(hasRowContaining(root, "Capitolo 1  \xC2\xB7  2 missioni"));
            CHECK(hasRowContaining(root, "Capitolo 2  \xC2\xB7  2 missioni"));
            CHECK(hasRowContaining(root, "Secondarie  \xC2\xB7  1 missione"));
            CHECK(!findPage(m, "SS_DD_Ch_3") && !findPage(m, "SS_DD_Ch_4") && !findPage(m, "SS_DD_Ch_5") &&
                  !findPage(m, "SS_DD_Ch_0"));
            // Unfinished La mami must not appear in any preview or activeMissions
            for (const auto& [pgName, pts] : m.pagePreviews) {
                for (const auto& pt : pts) {
                    CHECK(pt.title.find("mami") == std::string::npos);
                    CHECK(pt.detailText.find("mami") == std::string::npos);
                }
            }
            CHECK(m.saves.size() == 1);
            CHECK(m.saves[0].activeMissions == "Check out, Twist Wrist, Smash, Grab, Feng Shui");

            // With lastScript pointing to a finished mission, Ultima appears
            o.lastScript = 0x0B496285u;
            model::Menu mLast;
            CHECK(model::buildMenu(catSome, {sampleSave}, o, mLast));
            CHECK(hasRowContaining(findPage(mLast, "SS_DD_Replay"), "Ultima: Check out"));
            CHECK(findPage(mLast, "SS_DD_Last") != nullptr);
        }

        // 3. Tutte le missioni finite (showAllMissions = false, all eligible scripts completed)
        {
            model::Options o;
            o.includeSide = true;
            o.replaceSaveLoad = true;
            o.completionReadable = true;
            for (const auto& m : cat)
                if (m.scriptHash && !m.checkpoints.empty()) o.completedScripts.insert(m.scriptHash);
            model::Menu m;
            CHECK(model::buildMenu(cat, {sampleSave}, o, m));
            CHECK(m.error.empty());
            CHECK(m.missions.size() == 113);
            CHECK(m.finishedTotalCount == 113 && m.recordedOnlyCount == 0);
            CHECK(findPage(m, "SS_DD_Ch_1") && findPage(m, "SS_DD_Ch_5") && findPage(m, "SS_DD_Side"));
            CHECK(m.saves.size() == 1 && m.saves[0].activeMissions == sampleSave.activeMissions);
            // Cards show the mission, never the research notes of the catalog
            for (const auto& [pgName, pts] : m.pagePreviews)
                for (const auto& pt : pts)
                    for (const char* src : {"PowerPyx", "games.gg", "VGC", "gta.wiki", "Wiki", "Sources", "Mythras", "FinalBoss"}) {
                        const bool leak = pt.detailText.find(src) != std::string::npos;
                        if (leak) std::fprintf(stderr, "  %s: %s\n", pgName.c_str(), pt.detailText.c_str());
                        CHECK(!leak);
                    }
        }

        // 4. Stato illeggibile (showAllMissions = false, completionReadable = false)
        {
            model::Options o;
            o.includeSide = true;
            o.replaceSaveLoad = true;
            o.completionReadable = false;
            model::Menu m;
            CHECK(model::buildMenu(cat, {sampleSave}, o, m));
            CHECK(m.error.empty());
            CHECK(m.missions.empty());
            CHECK(m.pagePreviews.empty());
            const layout::Page* root = findPage(m, "SS_DD_Replay");
            CHECK(root && !root->rows.empty());
            CHECK(hasRowContaining(root, "Stato missioni non leggibile"));
            CHECK(hasRowContaining(root, "Mostra tutte le missioni"));
            CHECK(hasRowContaining(root, "F4 > Dear Diary"));
            CHECK(m.saves.size() == 1 && m.saves[0].activeMissions.empty());

            // English + PengVIn variant
            o.english = true;
            o.hostRunOptions = true;
            model::Menu mEn;
            CHECK(model::buildMenu(cat, {sampleSave}, o, mEn));
            const layout::Page* rootEn = findPage(mEn, "SS_DD_Replay");
            CHECK(hasRowContaining(rootEn, "Cannot read mission progress"));
            CHECK(hasRowContaining(rootEn, "Show all missions"));
            CHECK(hasRowContaining(rootEn, "PengVIn > Mods > Dear Diary"));

            // Unreadable live state + 1 Vault-finished mission: shows that mission AND keeps the notice
            std::vector<CatalogMissionItem> catVault = cat;
            for (auto& cm : catVault)
                if (cm.scriptHash == 0xE01162B1u) cm.vaultCompleted = true;
            o.english = false;
            model::Menu mPartial;
            CHECK(model::buildMenu(catVault, {sampleSave}, o, mPartial));
            CHECK(mPartial.missions.size() == 1 && mPartial.finishedVaultCount == 1);
            const layout::Page* rootP = findPage(mPartial, "SS_DD_Replay");
            CHECK(hasRowContaining(rootP, "Capitolo 1  \xC2\xB7  1 missione"));
            CHECK(hasRowContaining(rootP, "Stato partita non leggibile"));
            CHECK(hasRowContaining(rootP, "Mostra tutte le missioni"));
        }

        // 5. Checkpoint registrato di una missione non finita (visible up to highest recorded ord, no guide spoilers)
        {
            std::vector<CatalogMissionItem> catRec = cat;
            for (auto& cm : catRec) {
                if (cm.scriptHash == 0x557D0EB1u) {  // La mami è sempre la mami (12 playable CPs)
                    cm.bestShotRel = "guide_shots/557D0EB1.jpg";
                    for (auto& cp : cm.checkpoints) {
                        if (cp.ord == 3) {
                            cp.recorded = true;
                            cp.shotRel = "shots/my_cp3.jpg";
                        } else {
                            cp.shotRel = "guide_shots/557D0EB1.jpg";
                        }
                    }
                    cm.recordedCheckpoints = 1;
                }
            }
            model::Options o;
            o.includeSide = true;
            o.replaceSaveLoad = true;
            o.completionReadable = true;
            model::Menu m;
            CHECK(model::buildMenu(catRec, {sampleSave}, o, m));
            CHECK(m.error.empty());
            CHECK(m.missions.size() == 1);
            CHECK(m.finishedTotalCount == 0 && m.recordedOnlyCount == 1);
            CHECK(m.missions[0].scriptHash == 0x557D0EB1u);
            CHECK(m.missions[0].checkpoints.size() == 3);  // only ord <= 3, NOT all 12!
            for (const auto& cp : m.missions[0].checkpoints) CHECK(cp.ord <= 3);
            const layout::Page* root = findPage(m, "SS_DD_Replay");
            CHECK(hasRowContaining(root, "Capitolo 3  \xC2\xB7  1 missione"));
            CHECK(!findPage(m, "SS_DD_Ch_1") && !findPage(m, "SS_DD_Ch_2") && !findPage(m, "SS_DD_Side"));
            // Preview must NOT expose guide_shots/
            CHECK(m.pagePreviews.count("SS_DD_Ch_3") == 1 && m.pagePreviews["SS_DD_Ch_3"].size() == 1);
            const PreviewTarget& mpt = m.pagePreviews["SS_DD_Ch_3"][0];
            CHECK(mpt.shotRel.empty());
            CHECK(mpt.detailText.find("3 checkpoint") != std::string::npos);
            CHECK(m.pagePreviews.count("SS_DD_M_0") == 1 && m.pagePreviews["SS_DD_M_0"].size() == 3);
            for (const auto& cpt : m.pagePreviews["SS_DD_M_0"])
                CHECK(cpt.shotRel.rfind("guide_shots/", 0) != 0);
            CHECK(m.pagePreviews["SS_DD_M_0"][2].shotRel == "shots/my_cp3.jpg");
            // Unfinished mission must still be filtered out of save activeMissions
            CHECK(m.saves.size() == 1 && m.saves[0].activeMissions.empty());

            // Once the same mission IS finished, all 12 playable checkpoints become visible
            o.completedScripts = {0x557D0EB1u};
            model::Menu mDone;
            CHECK(model::buildMenu(catRec, {sampleSave}, o, mDone));
            CHECK(mDone.missions.size() == 1 && mDone.missions[0].checkpoints.size() == 12);
        }

        // 6. Opzione accesa (showAllMissions = true, even with empty completedScripts and unreadable state)
        {
            model::Options o;
            o.includeSide = true;
            o.replaceSaveLoad = true;
            o.showAllMissions = true;
            o.completionReadable = false;
            o.lastScript = 0x557D0EB1u;
            model::Menu m;
            CHECK(model::buildMenu(cat, {sampleSave}, o, m));
            CHECK(m.error.empty());
            CHECK(m.missions.size() == 113);
            const layout::Page* root = findPage(m, "SS_DD_Replay");
            CHECK(hasRowContaining(root, "Ultima: La mami"));
            CHECK(!hasRowContaining(root, "Stato missioni non leggibile"));
            CHECK(!hasRowContaining(root, "Nessuna missione completata"));
            CHECK(m.saves.size() == 1 && m.saves[0].activeMissions == sampleSave.activeMissions);
        }

        std::fprintf(stderr, "Spoiler filter (none / some / all / unreadable / recorded CP / show all): OK\n");

        // 7. Vault completion through Storage: ASAV header title (unambiguous only) + save_mission_tree (Vault IDs only)
        {
            const fs::path tmpV = fs::temp_directory_path() / "dd_test_vault_completion";
            fs::remove_all(tmpV);
            const fs::path savesBase = tmpV / "larp_data" / "7952987A" / "saves" / "0009000000000001" /
                                       "00000000-0000-0000-0000-00007952987a";
            fs::create_directories(savesBase);
            fs::create_directories(tmpV / "diary" / "data");
            std::ofstream(tmpV / "diary" / "data" / "missions_catalog.json", std::ios::binary) << ss.str();

            // Build minimal ASAV headers (magic "ASAV", title UTF-16LE at +0x28, slot at +0x128)
            auto makeAsavBlob = [](const std::string& slot, const std::string& titleAscii) {
                std::string b(0x180, '\0');
                b[0] = 'A'; b[1] = 'S'; b[2] = 'A'; b[3] = 'V';
                uint32_t ts = 1797600000u;
                std::memcpy(&b[0x20], &ts, 4);
                for (size_t i = 0; i < titleAscii.size() && i < 120; ++i) b[0x28 + i * 2] = titleAscii[i];
                for (size_t i = 0; i < slot.size() && i < 0x20; ++i) b[0x128 + i] = slot[i];
                return b;
            };
            auto fnv64 = [](const std::string& s) {
                uint64_t h = 0xCBF29CE484222325ull;
                for (unsigned char c : s) h = (h ^ c) * 0x100000001B3ull;
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)h);
                return std::string(buf);
            };
            auto writeAsav = [&](const std::string& slot, const std::string& title) {
                const fs::path vdir = savesBase / (slot + "~" + fnv64(slot)) / "v1";
                fs::create_directories(vdir);
                const std::string blob = makeAsavBlob(slot, title);
                std::ofstream(vdir / "0", std::ios::binary).write(blob.data(), long(blob.size()));
                std::ofstream(vdir / "1", std::ios::binary) << "HDR";
                std::ofstream(vdir / "manifest", std::ios::binary) << slot;
            };
            writeAsav("SARC0000", "(Salvataggio automatico) Feng Shui");
            writeAsav("SARC0001", "Dubbia provenienza");  // multi-part ambiguous title -> must NOT unlock parts

            // Also provide a save_mission_tree.json with an UNRELATED save ID (must NOT leak!)
            std::ofstream(tmpV / "diary" / "data" / "save_mission_tree.json", std::ios::binary)
                << R"({"saves":{"20261201_000000_SARC0009_v1":{"completion_records":[{"hash":"23bf8778","type":1,"title":"Checking Out"}]}}})";

            setenv("LARP_DATA_DIR", (tmpV / "larp_data").string().c_str(), 1);
            Storage stV;
            CHECK(stV.init(tmpV / "diary", tmpV / "none.txt"));
            deardiary_storage::LivePos lp;
            lp.valid = true;
            lp.inWorld = true;
            stV.pollNewSaves(lp, nullptr);
            stV.pollNewSaves(lp, nullptr);

            const auto vcat = stV.getCatalogMissions();
            bool fengDone = false, checkOutDone = false, dubDone = false;
            for (const auto& cm : vcat) {
                if (cm.scriptHash == 0xE01162B1u) fengDone = cm.vaultCompleted;      // Feng Shui
                if (cm.scriptHash == 0x0B496285u) checkOutDone = cm.vaultCompleted;  // Checking Out (only in foreign tree save!)
                if (cm.scriptHash == 0x981EF5ACu) dubDone = cm.vaultCompleted;       // antiquerecover (Dubious Provenance)
            }
            CHECK(fengDone);
            CHECK(!checkOutDone);
            CHECK(!dubDone);
            stV.shutdown();
            fs::remove_all(tmpV);
            std::fprintf(stderr, "Vault completion (ASAV header unambiguous + no foreign tree leak): OK\n");
        }
    }

    // ---- Storage E2E: deleteEntry (trash + Savegame+ protection), mountSaveForDirectLoad, Savegame+ arm ----
    {
        const fs::path tmp2 = fs::temp_directory_path() / "dd_test_storage_v36";
        fs::remove_all(tmp2);
        const fs::path savesBase = tmp2 / "larp_data" / "7952987A" / "saves" / "0009000000000001" /
                                   "00000000-0000-0000-0000-00007952987a";
        fs::create_directories(savesBase);
        fs::create_directories(tmp2 / "diary");

        auto fnv64 = [](const std::string& s) {
            uint64_t h = 0xCBF29CE484222325ull;
            for (unsigned char b : s) h = (h ^ b) * 0x100000001B3ull;
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)h);
            return std::string(buf);
        };
        auto writeSaveSlot = [&](const std::string& slot, const std::string& payload) {
            const fs::path vdir = savesBase / (slot + "~" + fnv64(slot)) / "v1";
            fs::create_directories(vdir);
            std::ofstream(vdir / "0", std::ios::binary) << payload;
            std::ofstream(vdir / "1", std::ios::binary) << (payload + "_HDR");
            std::ofstream(vdir / "manifest", std::ios::binary) << slot;
        };
        writeSaveSlot("SARC0000", "SAVE_A_PAYLOAD_00000000");
        writeSaveSlot("SARC0001", "SAVE_B_PAYLOAD_11111111");

        setenv("LARP_DATA_DIR", (tmp2 / "larp_data").string().c_str(), 1);
        Storage st2;
        CHECK(st2.init(tmp2 / "diary", tmp2 / "none.txt"));
        CHECK(st2.savesRootFound());
        deardiary_storage::LivePos lp;
        lp.valid = true;
        lp.inWorld = true;
        lp.clock = "14:25";
        // P0-2 stability gate: two consecutive polls with identical sizes commit into Vault
        st2.pollNewSaves(lp, nullptr);
        st2.pollNewSaves(lp, nullptr);

        std::vector<deardiary_storage::SaveEntry> entries;
        std::vector<deardiary_storage::CheckpointRec> cps;
        deardiary_storage::ArmedRec armed;
        deardiary_storage::PageState ps;
        deardiary_storage::MapBounds mb;
        st2.getSnapshot(entries, cps, armed, ps, mb);
        CHECK(entries.size() == 2);
        if (entries.size() == 2) {
            // Record a Savegame+ mid-mission checkpoint (binds to entries[0] as baseSaveId)
            deardiary_storage::CheckpointInput ci;
            ci.missionScript = 0x557D0EB1u;
            ci.checkpointHash = 0xFD01D132u;
            ci.ord = 3;
            ci.scene = "Inseguimento";
            ci.manualQs = true;
            const std::string recToast = st2.recordCheckpoint(ci, lp, nullptr);
            CHECK(!recToast.empty());

            st2.getSnapshot(entries, cps, armed, ps, mb);
            CHECK(cps.size() == 1);
            const std::string cpId = cps[0].id;
            const std::string baseId = cps[0].baseSaveId;
            const std::string otherId = (entries[0].id == baseId) ? entries[1].id : entries[0].id;
            CHECK(!baseId.empty() && otherId != baseId);

            // 2a: Deleting the baseSaveId of a Savegame+ MUST be refused!
            bool delOk = true;
            const std::string refuseMsg = st2.deleteEntry(baseId, &delOk);
            CHECK(!delOk);
            CHECK(refuseMsg.find("protetto") != std::string::npos);
            CHECK(fs::exists(tmp2 / "diary" / "vault" / baseId / "0"));

            // 2a: Deleting the unprotected save MUST succeed and move it to trash/ (72h)
            delOk = false;
            const std::string okMsg = st2.deleteEntry(otherId, &delOk);
            CHECK(delOk);
            CHECK(okMsg.find("cestino") != std::string::npos);
            CHECK(!fs::exists(tmp2 / "diary" / "vault" / otherId));
            size_t trashCount = 0;
            if (fs::exists(tmp2 / "diary" / "trash")) {
                for (const auto& te : fs::directory_iterator(tmp2 / "diary" / "trash")) {
                    if (te.path().filename().string().rfind(otherId + "__", 0) == 0 &&
                        fs::exists(te.path() / "vault" / "0"))
                        ++trashCount;
                }
            }
            CHECK(trashCount == 1);

            // 2e: Arm Savegame+ in Story Resume mode + mountSaveForDirectLoad(baseId)
            const std::string armMsg = st2.armCheckpoint(cpId, "story");
            CHECK(!armMsg.empty());
            st2.getSnapshot(entries, cps, armed, ps, mb);
            CHECK(armed.active && armed.id == cpId && armed.baseSaveId == baseId);
            std::string mountErr;
            const int slot = st2.mountSaveForDirectLoad(baseId, mountErr);
            CHECK(slot >= 0 && slot <= 15);
            CHECK(mountErr.empty());

            // Delete the Savegame+ checkpoint -> disarms it, and now baseId can be deleted too!
            st2.deleteCheckpoint(cpId);
            st2.getSnapshot(entries, cps, armed, ps, mb);
            CHECK(cps.empty() && !armed.active);
            delOk = false;
            st2.deleteEntry(baseId, &delOk);
            CHECK(delOk);
            st2.getSnapshot(entries, cps, armed, ps, mb);
            CHECK(entries.empty());
        }
        st2.shutdown();
        fs::remove_all(tmp2);
        std::fprintf(stderr, "Storage E2E (deleteEntry trash, Savegame+ protection, arm + mountSaveForDirectLoad): OK\n");
    }

    st.shutdown();
    std::fprintf(stderr, "%d ok, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
