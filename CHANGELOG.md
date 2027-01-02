# Changelog

## v3.8.6 (2027-01-02)

- **Save Game and the QuickSave key did not save**: outside missions they asked the game for a save that was never
  written, and only the next autosave followed. They now start the game's own save, also with Autosave off in the
  game's settings, and *Game saved* appears only once the game has written it. If the game refuses or fails, it says so.
- **A slot made anew is copied again**: if a slot's folder is recreated and its versions restart from 1, the Vault no
  longer waits for them to pass the last number it had seen.
- **Saves without a picture**: a dark or close-up scene was taken for the blurred pause menu and its last frame thrown
  away. With no sharper one, a frame from before the pause is now kept, unless it is black.
- **New setting *Copy Autosaves While Playing***: off means no copies or screenshots of autosaves while you play. Only
  the latest one is kept, copied when you pause, reach a mission checkpoint or load. The game still autosaves.
- **Less work at each autosave**: the copy and the screenshot wait two seconds, so they no longer land on the game's own
  save, and files that did not change are not written again. The short stall of an autosave no longer counts as
  leaving the world.

## v3.8.5 (2026-12-31)

- **Periodic stutter about every two seconds**: in free roam Dear Diary kept searching the script memory for a mission
  in progress, and asked the system about a region of about 400 MB before every small read. The search now runs only at
  the start, after a load or when a mission ends, stops after about 30 seconds of play, and is spread over many frames.
  The stutter does not show up on Linux, so the fix is not confirmed on Windows yet.
- **A mission in progress is recognised by its checkpoint**, in about 0.2 seconds in the tests.
- The list of finished missions is refreshed when something can have changed, otherwise once a minute instead of every
  three seconds.

## v3.8.4 (2026-12-30)

- **Runners that convert the game exe (LMB 0.9, Tequila native)**: "Inactive (unsupported build)" came from a check on
  the size of the exe. An exe with sections added at the end is now accepted when the original ones are all in place.
  Any other build is still refused, and *Active Hooks* says which one it found.
- **Save Vault keeps every part of a save**: with a part added by another mod, titles and dates could be wrong (raw ids
  in the list) and the copies put back in the slots incomplete.
- **One autosave per burst**: autosaves less than 30 seconds apart no longer push the older ones out. The extra ones
  stay in the trash for 72 hours.
- **Load Game**: new *Manual* tab (menu saves and QuickSaves); 15 saves per page instead of 18; a save without a title
  shows its slot.
- **New setting *Save Vault in Save / Load***: off brings back the game's own pages and keeps Mission Replay.

## v3.8.3 (2026-12-28)

- PengVIn: the mod now starts on PengVIn 0.3.1 and 0.3.2 too. 3.8.2 asked for 0.3.3 by mistake and the launcher said
  "mod refused initialization". Nothing else changed.

## v3.8.2 (2026-12-27)
- **Kerosene: ready for the Workshop**: the mission list is now in `mods/Kerosene/addons/githmagl.dear-diary/`, where the Workshop installs an addon's files. The old copy in `save_diary/` is no longer needed. The addon also carries Kerosene's manifest (id, name, version).
- **PengVIn build**: only the version number and the archive type change (`.tar.gz`).

## v3.8.1 (2026-12-27)
- **PengVIn build: loads on distributions with GLIBC 2.38 or later**. The 3.8.0 file asked for GLIBC 2.43. The Kerosene build only changes its version number.

## v3.8.0 (2026-12-27)
- **License**: GPLv3 with credit terms ([`NOTICE.md`](NOTICE.md)).
- **PengVIn (Linux) build**: `pengvin/` builds the same sources as a native ABI v1.6 mod (`libdear_diary.so`): Save Vault, Mission Replay, QuickSave / Savegame+, IT/EN interface and screenshots, without Kerosene or D3D12 hooks. See [`pengvin/README.md`](pengvin/README.md).
- **Fixed, both builds: crash while scrolling fast through the list**: each preview now gets a texture of its own and swaps it in, instead of rebuilding the one the render thread may be reading.
- **Fixed, both builds: a Savegame+ loaded from the game stayed at the plain save**: the saved checkpoint was started before the load had begun, and the load wiped it; it now waits for the loaded game.
- **Fixed, both builds: black screen after dying in a resumed mission** (*Resume Story* and *Savegame+*): the mission now restarts from the checkpoint, as in the normal story.
- **Kerosene: Resume Story restarted the mission from its beginning on some PCs**: Dear Diary assumed a fixed thread-local slot for the game; it now finds the right one.
- **Mission Replay hides the missions the game has no working replay id for**, instead of failing after the choice.
- **After a load the mission waits for your first input** (the game keeps the character in a pose until then): a message now says so.
- **Kerosene: messages now follow the interface language**: some of them, and the save card, were in Italian only.
- **Load Game looks and works like the game's own screens, both builds**: vanilla rows (title, kind, date), title and tab strip; `LB`/`RB` move through the tabs both ways, `L3` flips the order, `Y` opens the options on every row. The game itself handles these buttons now, not our controller polling.
- **`A` asks before loading**: *Load the checkpoint*, *Load the base save* or *Cancel* for a Savegame+; *Load* or *Cancel* for the others. Delete asks too.
- **The picture follows the focused row exactly**, also while a direction is held.
- **PengVIn build**: Replay character, loadout and mode are in `Pause > PengVIn > Mods > Dear Diary`, no longer in pages of ours; the *Gamepad Shortcuts* setting is gone because it has nothing left to switch.

## v3.7 (2026-12-22)

### Native `fwui` Save Vault & Mission Replay Overhaul
- **Runtime TXD (`dd_diary_txd` / `dd_preview`)**: native RAGE 9 runtime TextureDictionary registration with in-place `grcTexture` updates (`CreateTextureFromPixels` arg #10), rendering 896×840 composite cards (D3D12 screenshot + Leonida minimap with live coordinate pin + high-DPI details card) directly inside `fwui` `UIImage` elements.
- **Help-style 2-Column Layout**: both *Load Game* and *Mission Replay* (chapters, side missions, per-mission checkpoints) use a clean split layout (left scrollable list + right live TXD preview card).
- **Instant `LB`/`RB` Tabs & `L3` Sort Flip (0 ms)**: nested `fwui` tab subscreens (*All, Favorites, Completion %, Locations, Missions*) and inverted-sort subscreens allow instant switching inside the Pause Menu without reopening Pause.
- **Mission & Checkpoint Guide Integration**: mission descriptions, contacts, locations, and per-checkpoint notes from `missions_catalog.json` displayed live on focus, with optional `tools/fetch-guide-shots.py` for user-fetched thumbnails.
- **Bilingual UI (EN / IT)**: automatic OS language detection, `DEARDIARY_LANG=en|it` override, and Kerosene `F4` language selector.
- **Clean Packaging & Sanitization**: MIT `LICENSE`, updated `.gitignore`, scrubbed local paths/hostnames, and clean public release archive.

## v3.4 – v3.6
- Native `fwui` *Mission Replay* injected directly into `SCRN_PauseMenu` via `UiEventMgr::Post` and RBF reader factory detours (zero external overlay windows or input hooks).
- Native *Save Game* (with mid-mission **Savegame+** checkpoint capture) and *Load Game* integration inside `Pause > Game`.
- Story Resume mode (`Y`), character selector (*Auto / Lucia / Jason*), and weapon loadout presets (*Vanilla / Pistol / Assault / Arsenal / Stealth*).

## v3.0 – v3.3
- 100% standalone `DearDiary.asi` (embedded C++ storage vault, D3D12 Present zero-flash screenshot capture, BitBlt fallback, rolling autosave retention, 72h trash, and automatic checkpoint recording).
