# Dear Diary for PengVIn

The Linux build of Dear Diary for PengVIn 0.3.1 or newer (mod interface 1.6), on the game's own pages:

- `Pause > Game > Load Game`: the Save Vault, with screenshot, map and details of every save. LB / RB change tab, L3 flips the
  order, A asks before loading (checkpoint or base save), Y opens the options
- `Pause > Game > Mission Replay`: missions and recorded checkpoints
- QuickSave key, Savegame+, autosave history

Settings: `Pause > PengVIn > Mods > Dear Diary` (or the launcher). Texts follow the system language, Italian or
English; the *Language* setting overrides it for the game pages. Character, loadout and mode of Mission Replay are here too,
not in pages of ours. The *Status* button shows what is hooked.

## Install

Copy this folder to `~/.local/share/PengVIn/mods/DearDiary` and switch it on in the launcher's Mods page.
The Vault is in `mods/.pengvin/data/DearDiary/save_diary/`, the log in `mods/.pengvin/logs/DearDiary.log`.

## Build

    pengvin/build.sh        # PENGVIN_SRC, KEROSENE_SRC: see the script
    pengvin/tests/run.sh    # SAVES=<saves>/7952987A runs the Vault check on a copy of your saves
    pengvin/install.sh

`src/` is shared with `DearDiary.asi`; this folder holds what replaces Windows and Kerosene.

## Differences from DearDiary.asi

- No card over the game's old Save/Load page, no search box or save labels typed there: the pages above replace it.
- Only PengVIn's main playthrough, page 1, is managed. While another playthrough or page is active the Vault only
  shows what it has and touches no save.
- Screenshots come from PengVIn's frame readback.
- A Replay or Savegame+ starts a few seconds after the player has taken control: until the first key press or stick
  movement the game shows the car or character with its own camera.
- The Vault starts empty: that of a LarpCity install is neither read nor changed.

## Credits

`data/locations.txt` comes from Kerosene: "GTA VI Landmarks Data" (CC BY 4.0) by gtadb.org and contributors,
https://map.gtadb.org. stb_image, stb_image_write and stb_truetype by Sean Barrett and contributors, public domain.
