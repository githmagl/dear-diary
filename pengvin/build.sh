#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 githmagl - Dear Diary, https://github.com/githmagl/dear-diary (additional terms: NOTICE.md)
# Builds the PengVIn mod folder: pengvin/build/DearDiary/ (mod.toml, libdear_diary.so, data/). Linux x86-64, C++17.
#   PENGVIN_SRC   PengVIn's source (its GPL mod header is used from there, not kept in this repository)
#   KEROSENE_SRC  Kerosene's source (ViceHook SDK headers, data/locations.txt)
#   CXX           g++ (default) or clang++
set -euo pipefail
cd "$(dirname "$0")/.."
first() { for d in "$@"; do [ -e "$d" ] && { echo "$d"; return; }; done; echo "${1:-}"; }
PENGVIN_SRC="${PENGVIN_SRC:-$HOME/Games/PengVIn}"
KEROSENE_SRC="${KEROSENE_SRC:-$(first "$HOME/Games/kerosene-src" "$PWD/../kerosene-src")}"
CXX="${CXX:-g++}"
OUT="${OUT:-$PWD/pengvin/build}"
MOD_INC="$PENGVIN_SRC/crates/pengvin-mod/include"
SDK_INC="$KEROSENE_SRC/sdk/vicehook/inc"
[ -f "$MOD_INC/pengvin_mod.h" ] || { echo "pengvin_mod.h not found: set PENGVIN_SRC" >&2; exit 1; }
[ -f "$SDK_INC/natives.h" ] || { echo "ViceHook SDK not found: set KEROSENE_SRC" >&2; exit 1; }

# -fno-math-errno: sqrt inline, or a build on a new distro asks for GLIBC 2.43
FLAGS=(-std=c++17 -O2 -g -fPIC -fno-math-errno -fvisibility=hidden -fvisibility-inlines-hidden -DDEARDIARY_PENGVIN=1
       -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable -Wno-attributes -Wno-ignored-attributes -Wno-unknown-pragmas
       -Ipengvin/compat -Ipengvin/include -Iinclude -isystem "$MOD_INC" -isystem "$SDK_INC")
"$CXX" --version | grep -qi clang || FLAGS+=(-fno-gnu-unique)
SOURCES=(src/dear_diary.cpp src/dear_diary_capture.cpp src/dear_diary_checkpoint.cpp src/dear_diary_loadout.cpp
         src/dear_diary_rbf.cpp src/dear_diary_replay_ui.cpp src/dear_diary_storage.cpp src/dear_diary_txd.cpp
         pengvin/src/*.cpp)
mkdir -p "$OUT/obj"
objects=()
pids=()
for s in "${SOURCES[@]}"; do
    o="$OUT/obj/$(basename "${s%.cpp}").o"
    objects+=("$o")
    "$CXX" "${FLAGS[@]}" ${EXTRA_FLAGS:-} -c "$s" -o "$o" &
    pids+=($!)
done
fail=0
for p in "${pids[@]}"; do wait "$p" || fail=1; done
[ "$fail" = 0 ] || { echo "compilation failed" >&2; exit 1; }
MOD="$OUT/DearDiary"
mkdir -p "$MOD/data"
"$CXX" -shared ${EXTRA_FLAGS:-} -Wl,-z,defs,-z,now,-z,relro,-soname,libdear_diary.so,--version-script=pengvin/exports.map "${objects[@]}" -o "$OUT/libdear_diary.so" -lpthread -ldl
cp "$OUT/libdear_diary.so" "$MOD/libdear_diary.so"
command -v strip >/dev/null && strip --strip-unneeded "$MOD/libdear_diary.so"
cp pengvin/mod.toml pengvin/README.md LICENSE NOTICE.md "$MOD/"
cp data/missions_catalog.json "$MOD/data/"
[ -f "$KEROSENE_SRC/data/locations.txt" ] && cp "$KEROSENE_SRC/data/locations.txt" "$MOD/data/"  # CC BY 4.0, credited in its header
echo "built $MOD"

# The oldest GLIBC a player needs: 2.38 (Ubuntu 24.04, Fedora 39, Debian 13, Bazzite)
need=$(objdump -T "$OUT/DearDiary/libdear_diary.so" | grep -oE 'GLIBC_2\.[0-9]+' | sort -uV | tail -1)
[ "$(printf '%s\n' "$need" GLIBC_2.38 | sort -V | tail -1)" = GLIBC_2.38 ] || { echo "libdear_diary.so needs $need, newer than GLIBC_2.38" >&2; exit 1; }
