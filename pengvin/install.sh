#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
# Installs pengvin/build/DearDiary into PengVIn's mods folder. PENGVIN_MODS overrides the folder.
# New mods start disabled: switch Dear Diary on in the launcher's Mods page.
set -euo pipefail
cd "$(dirname "$0")/.."
SRC="${OUT:-$PWD/pengvin/build}/DearDiary"
MODS="${PENGVIN_MODS:-${XDG_DATA_HOME:-$HOME/.local/share}/PengVIn/mods}"
[ -f "$SRC/libdear_diary.so" ] || { echo "not built: run pengvin/build.sh" >&2; exit 1; }
[ -d "$MODS" ] || { echo "no PengVIn mods folder at $MODS" >&2; exit 1; }
if pgrep -x pengvin >/dev/null; then echo "PengVIn is running: close it first" >&2; exit 1; fi
rsync -a "$SRC/" "$MODS/DearDiary/"
# Mission pictures fetched with tools/fetch-guide-shots.py, when there are any
if [ -d data/guide_shots ]; then
    mkdir -p "$MODS/.pengvin/data/DearDiary/save_diary"
    rsync -a data/guide_shots "$MODS/.pengvin/data/DearDiary/save_diary/"
fi
echo "installed $MODS/DearDiary"
