# Dear Diary

by **githmagl** · [Releases](https://github.com/githmagl/dear-diary/releases) · [Changelog](CHANGELOG.md) · GPLv3

**Save in the middle of a mission and pick it up again from its checkpoint. Replay finished missions from any of their
checkpoints.** Dear Diary adds both to the game's own Pause menu, next to a save list without a slot limit.

- **Savegame+**: *Save Game* during a mission records its checkpoint. Load it later, even after closing the game: the
  mission restarts from there in your story, and finishing it counts.
- **Mission Replay**: Rockstar's own mission replay, switched back on. Pick a mission and a checkpoint, with character and
  loadout. It runs in a sandbox: at the end you are back at your save.
- **Save Vault**: every save and autosave with picture, map and details. The game's slots are no longer a limit.

Two builds from the same sources: `DearDiary.asi` for **Kerosene** (Windows) and a native mod for **PengVIn** (Linux).

> Independent, non-commercial community mod. No game files or scripts are included: it works on your own copy of the game.

---

## Rockstar's hidden replay, reverse engineered

GTA VI still contains Rockstar's own mission replay system, but the retail game has no menu entry that opens it. Dear Diary
comes from reverse engineering that system: how the game receives a replay request, saves its state, reloads and starts the
mission. The mod calls the game's own code instead of imitating it, and adds what was missing:

- a menu for it, inside the Pause menu;
- the choice of the **checkpoint**, not only of the mission;
- the same launch used **in your story**, which is how a save made during a mission can resume.

---

## Screenshots

| Load Game | A mission resumed from checkpoint 20 |
| :---: | :---: |
| ![Load Game](shots/load-game.jpg) | ![Resumed mission](shots/resumed-mission.jpg) |

| Mission Replay | Pick a checkpoint |
| :---: | :---: |
| ![Mission Replay](shots/mission-replay.jpg) | ![Checkpoints](shots/checkpoints.jpg) |

---

## Features

**Load Game**
- List on the left; picture, map position, mission, place, completion and time of the selected save on the right.
- Tabs with `LB` / `RB`: *All*, *Favorites*, *Manual*, *Completion %*, *Locations*, *Missions*. `L3` flips the order.
- `A` asks before loading: checkpoint or base save for a Savegame+. `Y` opens favorite and delete; deleted saves stay in the
  trash for 72 hours.
- QuickSave key (`F2`) and autosave history.
- *Copy Autosaves While Playing* in the settings: off means no copies or screenshots of autosaves while you play. Only the latest is kept, copied when you pause or reach a mission checkpoint. The game still autosaves.
- *Save Vault in Save / Load* in the settings: off brings back the game's own pages, Mission Replay stays.

**Mission Replay**
- Chapters, story and side missions, with their playable checkpoints and your own pictures.
- No spoilers: only missions you have finished and checkpoints you have reached are listed. A setting shows them all.
- *Replay* (sandbox) or *Story Resume* (`Y`), character (*Auto / Lucia / Jason*) and loadout (*Vanilla / Pistol / Assault /
  Arsenal / Stealth*).

**Safety**
- Before a checkpoint is resumed in your story, the current save is backed up and the copy is checked.
- English and Italian, from the system language or the settings.

### Good to know

- After loading, **move the character**: the mission starts a few seconds after your first input.
- A mission restarts from the **beginning of the checkpoint**, not from the exact spot where you saved.
- Resuming in your story was tested in the game on five missions, not on every one. If one does not start, please
  [open an issue](https://github.com/githmagl/dear-diary/issues) with its name.
- Mission Replay lists 113 missions, story and side. Each one was started in the game before release. Not listed:
  the missions the game refused to start on their own in our tests, and random events and small tasks.
- On Kerosene the game sometimes froze in our tests when `B` was tapped on the mission failed screen. It also happened with
  Dear Diary idle. Press `A` to retry instead.
- Made for game version 1.0.2.1. After a game update the parts that no longer match switch themselves off.

---

## Installation

1. Make sure **Kerosene** (ASI loader) is installed in your game folder.
2. Copy the release files into your game directory:
   - `mods/DearDiary.asi`, **in the same folder as `Kerosene.asi`** and only there (not in `Kerosene/addons`)
   - `mods/Kerosene/addons/githmagl.dear-diary/missions_catalog.json`
3. Start the game: everything is in **Pause > Game**. The settings are in Kerosene (**`F4`** > *Addons* > *Dear Diary*).

On **PengVIn** (Linux) use the native mod instead: [`pengvin/README.md`](pengvin/README.md).

### Preview pictures

The previews are your own: Dear Diary takes a picture when you save and when you reach a checkpoint. No game images are included.

---

## Controls (Pause Menu)

| Input | Action |
| :--- | :--- |
| **`A` / Enter** | Load the selected save (asks: checkpoint, base save or cancel) / Open chapter / Launch checkpoint |
| **`Y`** | Save options (Favorite / Delete) · Story Resume on checkpoints |
| **`LB` / `RB`** | Previous / next Save Vault tab (*All, Favorites, Manual, %, Locations, Missions*) |
| **`L3` (Left Stick)** | Instant sort flip (*Standard ↔ Inverted*) |
| **`B` / Esc** | Back |
| **`F2`** (in-world) | Instant QuickSave (configurable in `F4`) |
| **`F4`** | Kerosene settings (UI Language, QuickSave hotkey, Autosave retention, etc.) |

---

## Building from Source

Dear Diary cross-compiles on Linux to Windows x64 (`DearDiary.asi`) using `clang-cl`, `lld-link`, and `xwin` CRT/SDK:

```bash
# Local build (requires clang-cl, lld-link, llvm-lib, xwin, ViceHook SDK)
bash tools/build.sh --local

# PengVIn (Linux) mod: see pengvin/README.md
bash pengvin/build.sh

# Linux unit tests (ASan + UBSan)
bash tools/tests/run_native_replay.sh
bash tools/tests/run_catalog_playable.sh
bash tools/tests/run_save_safety.sh
bash tools/tests/run_game_image.sh
bash tools/tests/run_gc_scan.sh
```

---

## License

Dear Diary is free software under the [GNU GPL v3](LICENSE), with the additional terms and third-party credits in
[NOTICE.md](NOTICE.md). You may share and change it. Keep the credit to githmagl and the link to this page, and mark changed
versions as changed.
