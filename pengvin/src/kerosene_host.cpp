// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
// A minimal Kerosene for one addon: kerosene_addon_init() runs unchanged against this table. Toggles, lists and
// actions become PengVIn settings (Pause > PengVIn > Mods, kept by the host), toasts go to PengVIn's, the
// tick comes from pengvin_mod_callbacks_t. Labels are registered in the system's language.
#include "internal.h"
#include "dear_diary_phrases.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <vector>

#include "kerosene_addon.h"

extern "C" {
int32_t kerosene_addon_init(const KeroseneApiV1* api);
void kerosene_addon_shutdown(void);
}

namespace ddp {
namespace {

enum class What { Toggle, List, Action, Info };
struct Item {
    What what;
    std::string label;
    KeroToggleFn onInt = nullptr;  // toggles and lists share the signature
    KeroActionFn onAction = nullptr;
    KeroTextFn info = nullptr;
    void* user = nullptr;
};
std::deque<Item> g_items;  // stable addresses: PengVIn's callbacks point into it
KeroTickFn g_tick = nullptr;
void* g_tickUser = nullptr;
std::atomic<int> g_language{0};  // "Native UI Language": 0 system, 1 English, 2 Italian
KeroseneApiV1 g_api{};

bool english() {
    const int l = g_language.load(std::memory_order_relaxed);
    return l == 0 ? systemLanguageIsEnglish() : l == 1;
}

// ---- texts --------------------------------------------------------------------------------------------------------
struct Text {
    const char* key;  // the addon's label
    const char* id;   // settings key; null = not offered on PengVIn (`off` is applied instead)
    const char *en, *enHelp, *it, *itHelp;
};
const Text kTexts[] = {
    // The card over the game's own Save/Load page is a Windows (GDI+) window: the native pages replace it here.
    {"Save/Load Overlay (Photo + Map)", nullptr, "", "", "", ""},
    {"Save/Load Search & Click GUI", nullptr, "", "", "", ""},
    {"Save Opens on Empty Slot", nullptr, "", "", "", ""},
    {"Show Location in Slot Titles", "slot_titles", "Show Location in Slot Titles",
     "Adds the place to each slot title in RAM only; save files are never modified.", "Luogo nei titoli degli slot",
     "Aggiunge il luogo al titolo di ogni slot, solo in RAM: i file di salvataggio non vengono mai modificati."},
    {"Pre-Pause D3D12 Shot", "pre_pause_shot", "Pre-Pause Shot",
     "While in the world, PengVIn reads one frame per second back: a save made from the pause menu gets the last "
     "in-world frame, not the menu. Off: the shot is taken at save time.",
     "Foto prima della pausa",
     "Mentre giochi PengVIn legge un fotogramma al secondo: un salvataggio dal menu di pausa mostra l'ultima "
     "inquadratura di gioco, non il menu. Spento: la foto si fa al momento del salvataggio."},
    {"Auto-Record Checkpoints", "auto_checkpoints", "Auto-Record Checkpoints",
     "Records every mission checkpoint you reach (Mission Replay shows them with their screenshot).",
     "Registra i checkpoint", "Registra ogni checkpoint di missione raggiunto (li trovi in Replay Missioni con la foto)."},
    {"Auto-Warp to Trigger", "auto_warp", "Auto-Warp to Trigger",
     "After loading an armed checkpoint's base save, moves you onto the mission start spot.", "Teletrasporto all'avvio missione",
     "Dopo aver caricato il salvataggio di un checkpoint armato ti porta nel punto di inizio della missione."},
    {"Save Notification Toast", "save_toast", "Save Notification", "Corner message when a save or QuickSave is recorded.",
     "Notifica di salvataggio", "Messaggio nell'angolo quando viene registrato un salvataggio o un QuickSave."},
    // The game itself handles LB / RB, L3 and Y on the native pages.
    {"Gamepad Shortcuts", nullptr, "", "", "", ""},
    {"QuickSave Hotkey", "quicksave_key", "QuickSave Hotkey", "Key that saves at once during gameplay.", "Tasto QuickSave",
     "Tasto che salva subito mentre giochi."},
    {"Keep Autosaves", "keep_autosaves", "Keep Autosaves",
     "How many autosaves the Vault keeps (starred ones are always kept).", "Autosave conservati",
     "Quanti salvataggi automatici tiene il Vault (quelli preferiti restano sempre)."},
    {"Copy Autosaves While Playing", "copy_autosaves", "Copy Autosaves While Playing",
     "On: every autosave goes into the Vault with its screenshot. Off: no copy or screenshot while you play; only the "
     "latest autosave is kept, copied when you pause or reach a mission checkpoint. The game still autosaves.",
     "Copia gli autosave mentre giochi",
     "Acceso: ogni salvataggio automatico va nel Vault con la foto. Spento: nessuna copia o foto mentre giochi; resta solo "
     "l'ultimo, copiato quando metti in pausa o arrivi a un checkpoint di missione. Il gioco salva comunque."},
    {"Native UI Language", "language", "Language",
     "Language of the Load Game and Mission Replay pages. Applies from the next time the game starts.", "Lingua",
     "Lingua delle pagine Carica partita e Replay Missioni. Vale dal prossimo avvio del gioco."},
    {"Show all missions", "show_all_missions", "Show all missions",
     "Shows every mission in Mission Replay, including unfinished ones (spoilers). Off: only completed missions and recorded checkpoints.",
     "Mostra tutte le missioni",
     "Mostra tutte le missioni in Replay Missioni, anche quelle non ancora finite (spoiler). Spento: solo missioni finite e checkpoint registrati."},
    {"Save Vault in Save / Load", "replace_save_load", "Save Vault in Save / Load",
     "On: Pause > Game > Save and Load open the Save Vault. Off: the game's own pages; Mission Replay stays. "
     "Applies from the next time you pause.",
     "Save Vault in Salva / Carica",
     "Acceso: Pausa > Partita > Salva e Carica aprono il Save Vault. Spento: le pagine del gioco; Replay Missioni resta. "
     "Vale dalla prossima pausa."},
    {"Replay Character", "replay_character", "Mission Replay: Character",
     "Who you play as when you start a checkpoint. Auto: the mission's own character.", "Replay Missioni: personaggio",
     "Con chi giochi quando avvii un checkpoint. Auto: il personaggio della missione."},
    {"Replay Loadout", "replay_loadout", "Mission Replay: Loadout", "Weapons you get when you start a checkpoint.",
     "Replay Missioni: equipaggiamento", "Le armi che ricevi quando avvii un checkpoint."},
    {"Replay Mode", "replay_mode", "Mission Replay: Mode",
     "Replay: plays the mission on its own. Story Resume: goes on with the story from there.", "Replay Missioni: modalit\xC3\xA0",
     "Replay: rigiochi la missione a s\xC3\xA9. Riprendi Storia: la storia continua da quel punto."},
    {"Restore Safety Backup", "restore_safety_backup", "Restore Safety Backup",
     "Restores the latest verified pre-resume backup of live saves and Player profile (press twice within 10s to confirm).",
     "Ripristina copia di sicurezza",
     "Ripristina l'ultima copia verificata di salvataggi e profilo prima della ripresa (premi due volte entro 10s)."},
    {"Reload Dear Diary", "reload", "Reload Dear Diary", "Reads the Vault again.", "Ricarica Dear Diary", "Rilegge il Vault."},
};
const Text* findText(const char* label) {
    for (const Text& t : kTexts)
        if (std::strcmp(t.key, label) == 0) return &t;
    return nullptr;
}

std::string localized(std::string s) { return english() ? dd_phrases::toEnglish(std::move(s)) : s; }

void toast(const std::string& s) { host()->toast(host()->ctx, view(s), 4000); }

// ---- the addon's API table ------------------------------------------------------------------------------------------
int32_t apiRegisterTick(void*, KeroTickFn fn, void* user) {
    g_tick = fn;
    g_tickUser = user;
    return KEROSENE_OK;
}
KeroMenu apiMenuCreate(void*, const char*) { return 1; }

KeroItem keep(Item item) {
    g_items.push_back(std::move(item));
    return KeroItem(g_items.size());
}
void onBool(uintptr_t user, pengvin_config_id_t, bool value) {
    const Item& i = *reinterpret_cast<const Item*>(user);
    if (i.onInt) i.onInt(i.user, value);
}
void onChoice(uintptr_t user, pengvin_config_id_t, uint32_t index) {
    const Item& i = *reinterpret_cast<const Item*>(user);
    if (i.label == "Native UI Language") g_language.store(int(index), std::memory_order_relaxed);
    if (i.onInt) i.onInt(i.user, int32_t(index));
}
void onButton(uintptr_t user, pengvin_config_id_t) {
    const Item& i = *reinterpret_cast<const Item*>(user);
    if (i.onAction) i.onAction(i.user);
}
void refused(const char* label) { hostLog(PENGVIN_LOG_WARN, std::string("setting refused by the host: ") + label); }

KeroItem apiAddToggle(void*, KeroMenu, const char* label, const char* help, int32_t initial, KeroToggleFn fn, void* user) {
    const Text* t = findText(label);
    if (t && !t->id) {  // not offered here: switched off
        if (fn) fn(user, 0);
        return 0;
    }
    const KeroItem handle = keep(Item{What::Toggle, label, fn, nullptr, nullptr, user});
    const bool en = systemLanguageIsEnglish();
    const std::string key = t ? t->id : label, name = t ? (en ? t->en : t->it) : label,
                      text = t ? (en ? t->enHelp : t->itHelp) : help;
    const auto& c = host()->config;
    const pengvin_config_id_t id = c.register_bool(c.ctx, view(key), view(name), view(text), initial != 0, onBool,
                                                   reinterpret_cast<uintptr_t>(&g_items.back()));
    if (!id) {
        refused(label);
    } else if (c.get_bool(c.ctx, id) != (initial != 0)) {  // the value kept from an earlier session
        onBool(reinterpret_cast<uintptr_t>(&g_items.back()), id, initial == 0);
    }
    return handle;
}
KeroItem apiAddList(void*, KeroMenu, const char* label, const char* help, const char* const* options, uint32_t count,
                    int32_t initial, KeroIntFn fn, void* user) {
    const Text* t = findText(label);
    const KeroItem handle = keep(Item{What::List, label, fn, nullptr, nullptr, user});
    const bool en = systemLanguageIsEnglish();
    const std::string key = t ? t->id : label, name = t ? (en ? t->en : t->it) : label,
                      text = t ? (en ? t->enHelp : t->itHelp) : help;
    std::vector<std::string> names(options, options + count);
    for (std::string& n : names) {
        if (n == "Auto (OS)") n = en ? "Auto (system)" : "Auto (sistema)";
        if (en) continue;
        static const char* const kIt[][2] = {{"Off", "Spento"}, {"Pistol", "Pistola"}, {"Assault", "Assalto"},
                                             {"Arsenal", "Arsenale"}, {"Story Resume", "Riprendi Storia"}};
        for (const auto& w : kIt)
            if (n == w[0]) n = w[1];
    }
    std::vector<pengvin_utf8_t> views;
    for (const std::string& n : names) views.push_back(view(n));
    const auto& c = host()->config;
    const pengvin_config_id_t id = c.register_choice(c.ctx, view(key), view(name), view(text), views.data(), views.size(),
                                                     uint32_t(initial), onChoice, reinterpret_cast<uintptr_t>(&g_items.back()));
    if (!id) {
        refused(label);
    } else if (const uint32_t kept = c.get_choice(c.ctx, id); kept != uint32_t(initial)) {
        onChoice(reinterpret_cast<uintptr_t>(&g_items.back()), id, kept);
    }
    return handle;
}
KeroItem apiAddAction(void*, KeroMenu, const char* label, const char* help, KeroActionFn fn, void* user) {
    const Text* t = findText(label);
    const KeroItem handle = keep(Item{What::Action, label, nullptr, fn, nullptr, user});
    const bool en = systemLanguageIsEnglish();
    const std::string key = t ? t->id : label, name = t ? (en ? t->en : t->it) : label,
                      text = t ? (en ? t->enHelp : t->itHelp) : help;
    const auto& c = host()->config;
    if (!c.register_button(c.ctx, view(key), view(name), view(text), onButton, reinterpret_cast<uintptr_t>(&g_items.back())))
        refused(label);
    return handle;
}
KeroItem apiAddInfo(void*, KeroMenu, const char* label, const char*, KeroTextFn fn, void* user) {
    return keep(Item{What::Info, label, nullptr, nullptr, fn, user});  // shown by the Status button
}
void apiNotify(void*, const char* utf8) {
    if (utf8) toast(localized(utf8));
}
void apiLog(void*, int32_t level, const char* utf8) {
    if (utf8)
        hostLog(level == KEROSENE_LOG_ERROR ? PENGVIN_LOG_ERROR : level == KEROSENE_LOG_WARNING ? PENGVIN_LOG_WARN : PENGVIN_LOG_INFO,
                utf8);
}
int32_t apiSubscribe(void*, uint32_t, KeroEventFn, void*) { return 0; }  // no clean recording mode to report
int32_t apiUnsubscribe(void*, int32_t) { return KEROSENE_OK; }
uint32_t apiGetState(void*) { return 0; }

// PengVIn cuts a toast at 240 characters and shows five at most: the lines are spread over a few.
void showStatus(uintptr_t, pengvin_config_id_t) {
    std::string part;
    for (const Item& i : g_items) {
        if (i.what != What::Info || !i.info) continue;
        char value[256] = {};
        i.info(i.user, value, sizeof(value));
        const std::string line = i.label + ": " + value;
        hostLog(PENGVIN_LOG_INFO, "status: " + line);
        if (!part.empty() && part.size() + 1 + line.size() > 230) {
            toast(part);
            part.clear();
        }
        if (!part.empty()) part += "\n";
        part += line;
    }
    if (!part.empty()) toast(part);
}

// Whether the title's pause page is up. A row can be claimed only then: the address is one of ours, never a row's.
bool pausePageUp() {
    static int notARow;
    return host()->pause_menu.claim_row(host()->pause_menu.ctx, reinterpret_cast<uintptr_t>(&notARow));
}

}  // namespace

bool startAddon() {
    g_api = KeroseneApiV1{};
    // Up to get_state: no custom data, no teleport places, no page headings, no saved values (the host keeps them).
    g_api.size = offsetof(KeroseneApiV1, add_data);
    g_api.abi_major = KEROSENE_ADDON_ABI_MAJOR;
    g_api.abi_minor = KEROSENE_ADDON_ABI_MINOR;
    g_api.init_reason = KEROSENE_INIT_FIRST_START;
    g_api.game_build = host()->title_timestamp;
    g_api.kerosene_version = "PengVIn";
    g_api.register_tick = apiRegisterTick;
    g_api.menu_create = apiMenuCreate;
    g_api.add_action = apiAddAction;
    g_api.add_toggle = apiAddToggle;
    g_api.add_list = apiAddList;
    g_api.add_info = apiAddInfo;
    g_api.notify = apiNotify;
    g_api.log = apiLog;
    g_api.subscribe = apiSubscribe;
    g_api.unsubscribe = apiUnsubscribe;
    g_api.get_state = apiGetState;
    if (kerosene_addon_init(&g_api) != KEROSENE_OK) return false;
    const bool en = systemLanguageIsEnglish();
    const std::string key = "status", name = en ? "Status" : "Stato",
                      help = en ? "Shows what is hooked, the saves in the Vault and the armed checkpoint (also in the log)."
                                : "Mostra gli agganci attivi, i salvataggi nel Vault e il checkpoint armato (anche nel log).";
    const auto& c = host()->config;
    c.register_button(c.ctx, view(key), view(name), view(help), showStatus, 0);
    return true;
}

// Dear Diary reads "the script fiber stopped while frames go on" as "the pause menu is up", which is what a ViceHook
// fiber does. PengVIn's tick may go on in the pause page (another script thread carries it), so it is held back here.
void tickAddon(double dt) {
    if (!g_tick || pausePageUp()) return;
    g_tick(g_tickUser, dt < 0.25 ? dt : 0.25);
}

void stopAddon() {
    g_tick = nullptr;
    kerosene_addon_shutdown();
}

}  // namespace ddp
